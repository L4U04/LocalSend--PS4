#include "localsend_proto.hpp"
#include "json_mini.hpp"
#include "ps4_platform.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <netinet/in.h>
#include <random>
#include <sstream>
#include <sys/socket.h>
#include <unistd.h>

namespace localsend {

static std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string url_decode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hexv = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hexv(s[i+1]), lo = hexv(s[i+2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

static std::map<std::string, std::string> parse_query(const std::string& q) {
    std::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos < q.size()) {
        size_t amp = q.find('&', pos);
        if (amp == std::string::npos) amp = q.size();
        size_t eq = q.find('=', pos);
        if (eq != std::string::npos && eq < amp) {
            std::string k = url_decode(q.substr(pos, eq - pos));
            std::string v = url_decode(q.substr(eq + 1, amp - eq - 1));
            out[k] = v;
        }
        pos = amp + 1;
    }
    return out;
}

static bool send_all(int fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd, data + sent, len - sent, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

LocalSendServer::LocalSendServer(const ServerConfig& cfg) : m_cfg(cfg) {
    m_local_ip = platform::get_local_ipv4();
    std::string seed = m_cfg.alias + "|" + m_local_ip + "|" + std::to_string(std::time(nullptr));
    m_fingerprint = Sha256::hash_string(seed, true);
}

LocalSendServer::~LocalSendServer() {
    stop();
}

void LocalSendServer::log(const std::string& msg) {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    std::time_t now = std::time(nullptr);
    struct tm tmv{};
    localtime_r(&now, &tmv);
    char tbuf[16];
    std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d ", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    std::string line = std::string(tbuf) + msg;
    m_logs.push_back(line);
    if (m_logs.size() > 14) m_logs.pop_front();
    std::printf("[LocalSend] %s\n", line.c_str());
    std::fflush(stdout);
}

std::string LocalSendServer::random_token(size_t bytes) {
    std::random_device rd;
    std::mt19937_64 gen(rd() ^ static_cast<uint64_t>(std::time(nullptr)));
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes * 2);
    for (size_t i = 0; i < bytes; ++i) {
        uint8_t b = static_cast<uint8_t>(gen() & 0xFF);
        out.push_back(hex[(b >> 4) & 0xF]);
        out.push_back(hex[b & 0xF]);
    }
    return out;
}

std::string LocalSendServer::sanitize_filename(const std::string& name) const {
    size_t slash = name.find_last_of("/\\");
    std::string base = (slash == std::string::npos) ? name : name.substr(slash + 1);
    std::string clean;
    clean.reserve(base.size());
    for (unsigned char c : base) {
        if (c < 32 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            clean.push_back('_');
        else
            clean.push_back(static_cast<char>(c));
    }
    if (clean.empty() || clean == "." || clean == "..") {
        clean = "received_" + std::to_string(std::time(nullptr)) + ".bin";
    }
    return clean;
}

std::string LocalSendServer::resolve_destination_dir(const std::string& filename) const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    std::string lower = to_lower(filename);
    bool is_pkg = lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".pkg") == 0;
    if (m_cfg.dest_mode == DestMode::ALL_PKG || (m_cfg.dest_mode == DestMode::AUTO_SPLIT && is_pkg)) {
        return platform::default_pkg_dir();
    }
    return platform::default_download_dir();
}

std::string LocalSendServer::build_info_json(bool include_announce, bool announce_val) const {
    std::ostringstream oss;
    oss << "{"
        << "\"alias\":\"" << json::escape_string(m_cfg.alias) << "\","
        << "\"version\":\"" << PROTOCOL_VERSION << "\","
        << "\"deviceModel\":\"" << json::escape_string(m_cfg.device_model) << "\","
        << "\"deviceType\":\"" << json::escape_string(m_cfg.device_type) << "\","
        << "\"fingerprint\":\"" << json::escape_string(m_fingerprint) << "\","
        << "\"port\":" << m_cfg.port << ","
        << "\"protocol\":\"http\","
        << "\"download\":false";
    if (include_announce) {
        oss << ",\"announce\":" << (announce_val ? "true" : "false");
    }
    oss << "}";
    return oss.str();
}

bool LocalSendServer::start() {
    if (m_running.load()) return true;

    m_local_ip = platform::get_local_ipv4();
    platform::ensure_dir(platform::default_download_dir());
    platform::ensure_dir(platform::default_pkg_dir());

    m_tcp_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (m_tcp_fd < 0) {
        log("ERRO: falha ao criar socket TCP");
        return false;
    }
    int opt = 1;
    ::setsockopt(m_tcp_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#ifdef SO_REUSEPORT
    ::setsockopt(m_tcp_fd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(m_cfg.port);
    if (::bind(m_tcp_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        log("ERRO: bind TCP falhou na porta " + std::to_string(m_cfg.port));
        ::close(m_tcp_fd);
        m_tcp_fd = -1;
        return false;
    }
    if (::listen(m_tcp_fd, 16) < 0) {
        log("ERRO: listen TCP falhou");
        ::close(m_tcp_fd);
        m_tcp_fd = -1;
        return false;
    }

    m_udp_fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (m_udp_fd >= 0) {
        ::setsockopt(m_udp_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#ifdef SO_REUSEPORT
        ::setsockopt(m_udp_fd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));
#endif
        sockaddr_in uaddr{};
        uaddr.sin_family = AF_INET;
        uaddr.sin_addr.s_addr = INADDR_ANY;
        uaddr.sin_port = htons(m_cfg.port);
        if (::bind(m_udp_fd, reinterpret_cast<sockaddr*>(&uaddr), sizeof(uaddr)) == 0) {
            ip_mreq mreq{};
            ::inet_pton(AF_INET, MULTICAST_GROUP, &mreq.imr_multiaddr);
            mreq.imr_interface.s_addr = INADDR_ANY;
            ::setsockopt(m_udp_fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
            unsigned char ttl = 4;
            ::setsockopt(m_udp_fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
            unsigned char loop = 0;
            ::setsockopt(m_udp_fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
        } else {
            log("AVISO: bind UDP multicast falhou (HTTP direto segue ativo)");
        }
    }

    m_running.store(true);
    m_tcp_thread = std::thread(&LocalSendServer::tcp_accept_loop, this);
    if (m_udp_fd >= 0) {
        m_udp_thread = std::thread(&LocalSendServer::udp_multicast_loop, this);
        m_announce_thread = std::thread(&LocalSendServer::periodic_announce_loop, this);
    }

    log("Servidor HTTP ativo em http://" + m_local_ip + ":" + std::to_string(m_cfg.port));
    platform::notify("LocalSend PS4 ativo em " + m_local_ip + ":" + std::to_string(m_cfg.port));
    return true;
}

void LocalSendServer::stop() {
    if (!m_running.exchange(false)) return;
    respond_pending(false);

    if (m_tcp_fd >= 0) {
        ::shutdown(m_tcp_fd, SHUT_RDWR);
        ::close(m_tcp_fd);
        m_tcp_fd = -1;
    }
    if (m_udp_fd >= 0) {
        ::shutdown(m_udp_fd, SHUT_RDWR);
        ::close(m_udp_fd);
        m_udp_fd = -1;
    }
    if (m_tcp_thread.joinable()) m_tcp_thread.join();
    if (m_udp_thread.joinable()) m_udp_thread.join();
    if (m_announce_thread.joinable()) m_announce_thread.join();
}

void LocalSendServer::send_multicast_packet(bool announce_flag) {
    if (m_udp_fd < 0) return;
    std::string payload = build_info_json(true, announce_flag);
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(m_cfg.port);
    ::inet_pton(AF_INET, MULTICAST_GROUP, &dst.sin_addr);
    ::sendto(m_udp_fd, payload.data(), payload.size(), 0,
             reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
}

void LocalSendServer::announce_now() {
    m_local_ip = platform::get_local_ipv4();
    send_multicast_packet(true);
    log("Anuncio multicast enviado (224.0.0.167:" + std::to_string(m_cfg.port) + ")");
}

void LocalSendServer::periodic_announce_loop() {
    for (int i = 0; i < 3 && m_running.load(); ++i) {
        send_multicast_packet(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
    }
    while (m_running.load()) {
        for (int s = 0; s < 15 && m_running.load(); ++s) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        if (m_running.load()) send_multicast_packet(true);
    }
}

void LocalSendServer::register_with_peer_http(const std::string& peer_ip, uint16_t peer_port, const std::string& proto) {
    if (proto != "http") {
        send_multicast_packet(false);
        return;
    }
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { send_multicast_packet(false); return; }

    timeval tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(peer_port);
    if (::inet_pton(AF_INET, peer_ip.c_str(), &dst.sin_addr) <= 0 ||
        ::connect(fd, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) < 0) {
        ::close(fd);
        send_multicast_packet(false);
        return;
    }

    std::string body = build_info_json(false, false);
    std::ostringstream req;
    req << "POST /api/localsend/v2/register HTTP/1.1\r\n"
        << "Host: " << peer_ip << ":" << peer_port << "\r\n"
        << "Content-Type: application/json\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    std::string req_str = req.str();
    bool ok = send_all(fd, req_str.data(), req_str.size());
    char resp[512];
    if (ok) ::recv(fd, resp, sizeof(resp), 0);
    ::close(fd);
    if (!ok) send_multicast_packet(false);
}

void LocalSendServer::udp_multicast_loop() {
    timeval tv{1, 0};
    ::setsockopt(m_udp_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    char buf[4096];

    while (m_running.load()) {
        sockaddr_in src{};
        socklen_t slen = sizeof(src);
        ssize_t n = ::recvfrom(m_udp_fd, buf, sizeof(buf) - 1, 0,
                               reinterpret_cast<sockaddr*>(&src), &slen);
        if (n <= 0) continue;
        buf[n] = '\0';

        char ip_buf[INET_ADDRSTRLEN]{};
        ::inet_ntop(AF_INET, &src.sin_addr, ip_buf, sizeof(ip_buf));
        std::string sender_ip(ip_buf);

        json::Value doc;
        if (!json::parse(std::string(buf, static_cast<size_t>(n)), doc) || !doc.is_object()) continue;

        std::string fp = doc.get("fingerprint").as_string();
        if (fp.empty() || fp == m_fingerprint) continue;

        PeerInfo p;
        p.ip = sender_ip;
        p.port = static_cast<uint16_t>(doc.get("port").as_int(DEFAULT_PORT));
        p.alias = doc.get("alias").as_string("Dispositivo");
        p.device_model = doc.get("deviceModel").as_string("");
        p.device_type = doc.get("deviceType").as_string("desktop");
        p.fingerprint = fp;
        p.protocol = doc.get("protocol").as_string("https");
        p.last_seen_epoch = static_cast<int64_t>(std::time(nullptr));

        bool is_new = false;
        {
            std::lock_guard<std::mutex> lk(m_state_mtx);
            is_new = (m_peers.find(fp) == m_peers.end());
            m_peers[fp] = p;
        }
        if (is_new) {
            log("Peer descoberto: " + p.alias + " (" + p.ip + ", " + p.protocol + ")");
        }

        bool announce = doc.get("announce").as_bool(false) || doc.get("announcement").as_bool(false);
        if (announce) {
            std::thread(&LocalSendServer::register_with_peer_http, this, p.ip, p.port, p.protocol).detach();
        }
    }
}

void LocalSendServer::tcp_accept_loop() {
    while (m_running.load()) {
        sockaddr_in cli{};
        socklen_t clen = sizeof(cli);
        int cfd = ::accept(m_tcp_fd, reinterpret_cast<sockaddr*>(&cli), &clen);
        if (cfd < 0) {
            if (!m_running.load()) break;
            if (errno == EINTR) continue;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        char ip_buf[INET_ADDRSTRLEN]{};
        ::inet_ntop(AF_INET, &cli.sin_addr, ip_buf, sizeof(ip_buf));
        std::thread(&LocalSendServer::handle_http_client, this, cfd, std::string(ip_buf)).detach();
    }
}

void LocalSendServer::send_http_response(int fd, int status, const char* reason,
                                         const std::string& content_type, const std::string& body) {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << status << " " << reason << "\r\n"
        << "Content-Type: " << content_type << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    std::string resp = oss.str();
    send_all(fd, resp.data(), resp.size());
}

void LocalSendServer::handle_http_client(int client_fd, const std::string& client_ip) {
    timeval tv{30, 0};
    ::setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    std::string header_buf;
    header_buf.reserve(4096);
    char tmp[4096];
    size_t hdr_end = std::string::npos;

    while (hdr_end == std::string::npos && header_buf.size() < 65536) {
        ssize_t n = ::recv(client_fd, tmp, sizeof(tmp), 0);
        if (n <= 0) { ::close(client_fd); return; }
        header_buf.append(tmp, static_cast<size_t>(n));
        hdr_end = header_buf.find("\r\n\r\n");
    }
    if (hdr_end == std::string::npos) {
        send_http_response(client_fd, 400, "Bad Request", "application/json", "{\"message\":\"Invalid headers\"}");
        ::close(client_fd);
        return;
    }

    std::string raw_headers = header_buf.substr(0, hdr_end);
    std::string initial_body = header_buf.substr(hdr_end + 4);

    size_t line_end = raw_headers.find("\r\n");
    std::string req_line = (line_end == std::string::npos) ? raw_headers : raw_headers.substr(0, line_end);
    std::istringstream rl(req_line);
    std::string method, target, http_ver;
    rl >> method >> target >> http_ver;

    std::string path = target;
    std::string query;
    size_t qpos = target.find('?');
    if (qpos != std::string::npos) {
        path = target.substr(0, qpos);
        query = target.substr(qpos + 1);
    }

    std::map<std::string, std::string> headers;
    size_t pos = (line_end == std::string::npos) ? raw_headers.size() : line_end + 2;
    while (pos < raw_headers.size()) {
        size_t next = raw_headers.find("\r\n", pos);
        if (next == std::string::npos) next = raw_headers.size();
        size_t colon = raw_headers.find(':', pos);
        if (colon != std::string::npos && colon < next) {
            std::string k = to_lower(raw_headers.substr(pos, colon - pos));
            std::string v = raw_headers.substr(colon + 1, next - colon - 1);
            size_t vs = 0;
            while (vs < v.size() && (v[vs] == ' ' || v[vs] == '\t')) ++vs;
            headers[k] = v.substr(vs);
        }
        pos = next + 2;
    }

    if (headers.count("expect") && to_lower(headers["expect"]).find("100-continue") != std::string::npos) {
        const char* cont = "HTTP/1.1 100 Continue\r\n\r\n";
        send_all(client_fd, cont, std::strlen(cont));
    }

    if (method == "POST" && path == "/api/localsend/v2/upload") {
        handle_upload(client_fd, client_ip, query, headers, initial_body);
        ::close(client_fd);
        return;
    }
    if (method == "POST" && path == "/web-upload") {
        handle_web_upload(client_fd, query, headers, initial_body);
        ::close(client_fd);
        return;
    }

    uint64_t content_len = 0;
    if (headers.count("content-length")) {
        content_len = std::strtoull(headers["content-length"].c_str(), nullptr, 10);
    }
    if (content_len > 2 * 1024 * 1024) {
        send_http_response(client_fd, 413, "Payload Too Large", "application/json", "{\"message\":\"Body too large\"}");
        ::close(client_fd);
        return;
    }
    std::string body = std::move(initial_body);
    while (body.size() < content_len) {
        ssize_t n = ::recv(client_fd, tmp, sizeof(tmp), 0);
        if (n <= 0) break;
        body.append(tmp, static_cast<size_t>(n));
    }
    if (content_len > 0 && body.size() > content_len) body.resize(static_cast<size_t>(content_len));

    if (method == "GET" && path == "/api/localsend/v2/info") {
        handle_info(client_fd);
    } else if (method == "POST" && path == "/api/localsend/v2/register") {
        handle_register(client_fd, client_ip, body);
    } else if (method == "POST" && path == "/api/localsend/v2/prepare-upload") {
        handle_prepare_upload(client_fd, client_ip, query, body);
    } else if (method == "POST" && path == "/api/localsend/v2/cancel") {
        handle_cancel(client_fd, client_ip, query);
    } else if (method == "GET" && (path == "/" || path == "/index.html")) {
        handle_web_index(client_fd);
    } else {
        send_http_response(client_fd, 404, "Not Found", "application/json", "{\"message\":\"Not found\"}");
    }

    ::close(client_fd);
}

void LocalSendServer::handle_info(int fd) {
    send_http_response(fd, 200, "OK", "application/json", build_info_json(false, false));
}

void LocalSendServer::handle_register(int fd, const std::string& client_ip, const std::string& body) {
    json::Value doc;
    if (json::parse(body, doc) && doc.is_object()) {
        std::string fp = doc.get("fingerprint").as_string();
        if (!fp.empty() && fp != m_fingerprint) {
            PeerInfo p;
            p.ip = client_ip;
            p.port = static_cast<uint16_t>(doc.get("port").as_int(DEFAULT_PORT));
            p.alias = doc.get("alias").as_string("Dispositivo");
            p.device_model = doc.get("deviceModel").as_string("");
            p.device_type = doc.get("deviceType").as_string("desktop");
            p.fingerprint = fp;
            p.protocol = doc.get("protocol").as_string("http");
            p.last_seen_epoch = static_cast<int64_t>(std::time(nullptr));
            {
                std::lock_guard<std::mutex> lk(m_state_mtx);
                m_peers[fp] = p;
            }
            log("Peer registrado: " + p.alias + " (" + p.ip + ")");
        }
    }
    send_http_response(fd, 200, "OK", "application/json", build_info_json(false, false));
}

void LocalSendServer::handle_prepare_upload(int fd, const std::string& client_ip,
                                            const std::string& query, const std::string& body) {
    auto qmap = parse_query(query);
    if (!m_cfg.pin.empty()) {
        auto it = qmap.find("pin");
        if (it == qmap.end() || it->second != m_cfg.pin) {
            send_http_response(fd, 401, "Unauthorized", "application/json", "{\"message\":\"Invalid PIN\"}");
            return;
        }
    }

    json::Value doc;
    if (!json::parse(body, doc) || !doc.is_object() || !doc.get("files").is_object()) {
        send_http_response(fd, 400, "Bad Request", "application/json", "{\"message\":\"Invalid request body\"}");
        return;
    }

    std::string sender_alias = doc.get("info").get("alias").as_string(client_ip);
    const auto& files_obj = doc.get("files").obj;
    if (files_obj.empty()) {
        send_http_response(fd, 204, "No Content", "application/json", "");
        return;
    }

    std::map<std::string, IncomingFile> parsed_files;
    uint64_t total_size = 0;
    std::string first_name;

    for (const auto& kv : files_obj) {
        const auto& fval = kv.second;
        if (!fval.is_object()) continue;
        IncomingFile f;
        f.id = kv.first;
        f.file_name = sanitize_filename(fval.get("fileName").as_string("arquivo.bin"));
        f.size = static_cast<uint64_t>(std::max<int64_t>(0, fval.get("size").as_int(0)));
        f.file_type = fval.get("fileType").as_string("application/octet-stream");
        f.expected_sha256 = to_lower(fval.get("sha256").as_string(""));
        f.token = random_token(16);
        if (first_name.empty()) first_name = f.file_name;
        total_size += f.size;
        parsed_files[f.id] = f;
    }

    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        if (m_session.active) {
            send_http_response(fd, 409, "Conflict", "application/json", "{\"message\":\"Blocked by another session\"}");
            return;
        }
    }

    std::string sid = random_token(12);
    bool accepted = auto_accept();

    if (!accepted) {
        log("Solicitacao de " + sender_alias + ": " + std::to_string(parsed_files.size()) + " arquivo(s). Aguardando [X]/[O]...");
        platform::notify("LocalSend: " + sender_alias + " quer enviar " + first_name);
        std::unique_lock<std::mutex> plk(m_prompt_mtx);
        m_prompt.active = true;
        m_prompt.session_id = sid;
        m_prompt.sender_alias = sender_alias;
        m_prompt.sender_ip = client_ip;
        m_prompt.file_count = parsed_files.size();
        m_prompt.total_bytes = total_size;
        m_prompt.first_file_name = first_name;
        m_prompt_decision = 0;

        m_prompt_cv.wait_for(plk, std::chrono::seconds(45), [this]() {
            return m_prompt_decision != 0 || !m_running.load();
        });
        accepted = (m_prompt_decision == 1);
        m_prompt.active = false;
    }

    if (!accepted) {
        log("Transferencia recusada/expirada de " + sender_alias);
        send_http_response(fd, 403, "Forbidden", "application/json", "{\"message\":\"Rejected by PS4 user\"}");
        return;
    }

    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        m_session.id = sid;
        m_session.sender_ip = client_ip;
        m_session.sender_alias = sender_alias;
        m_session.files = parsed_files;
        m_session.active = true;

        m_progress.active = true;
        m_progress.files_done = 0;
        m_progress.files_total = parsed_files.size();
        m_progress.bytes_received = 0;
        m_progress.total_bytes = total_size;
        m_progress.current_file = first_name;
        m_progress.speed_mbps = 0.0;
    }

    std::ostringstream oss;
    oss << "{\"sessionId\":\"" << sid << "\",\"files\":{";
    bool first = true;
    for (const auto& kv : parsed_files) {
        if (!first) oss << ",";
        first = false;
        oss << "\"" << json::escape_string(kv.first) << "\":\"" << kv.second.token << "\"";
    }
    oss << "}}";

    log("Sessao aceita (" + sender_alias + "): " + std::to_string(parsed_files.size()) + " arquivo(s)");
    send_http_response(fd, 200, "OK", "application/json", oss.str());
}

void LocalSendServer::handle_upload(int fd, const std::string& client_ip, const std::string& query,
                                    const std::map<std::string, std::string>& headers,
                                    const std::string& initial_body) {
    auto qmap = parse_query(query);
    std::string sid = qmap["sessionId"];
    std::string fid = qmap["fileId"];
    std::string tok = qmap["token"];

    if (sid.empty() || fid.empty() || tok.empty()) {
        send_http_response(fd, 400, "Bad Request", "application/json", "{\"message\":\"Missing parameters\"}");
        return;
    }

    IncomingFile file_meta;
    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        if (!m_session.active || m_session.id != sid || m_session.sender_ip != client_ip) {
            send_http_response(fd, 403, "Forbidden", "application/json", "{\"message\":\"Invalid session or IP\"}");
            return;
        }
        auto it = m_session.files.find(fid);
        if (it == m_session.files.end() || it->second.token != tok) {
            send_http_response(fd, 403, "Forbidden", "application/json", "{\"message\":\"Invalid token\"}");
            return;
        }
        file_meta = it->second;
    }

    std::string dest_dir = resolve_destination_dir(file_meta.file_name);
    platform::ensure_dir(dest_dir);
    std::string final_path = dest_dir + "/" + file_meta.file_name;
    std::string tmp_path = final_path + ".part";

    FILE* fp = std::fopen(tmp_path.c_str(), "wb");
    if (!fp) {
        log("ERRO ao criar arquivo: " + tmp_path);
        send_http_response(fd, 500, "Internal Server Error", "application/json", "{\"message\":\"Disk write error\"}");
        return;
    }

    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        m_progress.active = true;
        m_progress.current_file = file_meta.file_name;
        m_progress.dest_path = final_path;
        m_progress.bytes_received = 0;
        m_progress.total_bytes = file_meta.size;
    }

    bool chunked = false;
    if (headers.count("transfer-encoding") &&
        to_lower(headers.at("transfer-encoding")).find("chunked") != std::string::npos) {
        chunked = true;
    }
    uint64_t expected_len = file_meta.size;
    if (!chunked && headers.count("content-length")) {
        expected_len = std::strtoull(headers.at("content-length").c_str(), nullptr, 10);
    }

    Sha256 sha;
    uint64_t written = 0;
    auto t_start = std::chrono::steady_clock::now();
    bool io_error = false;

    auto write_chunk = [&](const char* data, size_t n) {
        if (n == 0) return;
        if (std::fwrite(data, 1, n, fp) != n) {
            io_error = true;
            return;
        }
        sha.update(reinterpret_cast<const uint8_t*>(data), n);
        written += n;
        auto now = std::chrono::steady_clock::now();
        double secs = std::chrono::duration<double>(now - t_start).count();
        double mbps = (secs > 0.05) ? (static_cast<double>(written) / (1024.0 * 1024.0) / secs) : 0.0;
        std::lock_guard<std::mutex> lk(m_state_mtx);
        m_progress.bytes_received = written;
        if (expected_len > 0) m_progress.total_bytes = expected_len;
        m_progress.speed_mbps = mbps;
    };

    if (!chunked) {
        if (!initial_body.empty()) {
            size_t take = initial_body.size();
            if (expected_len > 0 && take > expected_len) take = static_cast<size_t>(expected_len);
            write_chunk(initial_body.data(), take);
        }
        std::vector<char> buf(131072);
        while (!io_error && m_running.load() && written < expected_len) {
            size_t rem = static_cast<size_t>(std::min<uint64_t>(buf.size(), expected_len - written));
            ssize_t n = ::recv(fd, buf.data(), rem, 0);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                io_error = true;
                break;
            }
            write_chunk(buf.data(), static_cast<size_t>(n));
        }
    } else {
        std::string pending = initial_body;
        char rbuf[65536];
        auto refill = [&]() -> bool {
            ssize_t n = ::recv(fd, rbuf, sizeof(rbuf), 0);
            if (n <= 0) return false;
            pending.append(rbuf, static_cast<size_t>(n));
            return true;
        };
        while (!io_error && m_running.load()) {
            size_t crlf = pending.find("\r\n");
            while (crlf == std::string::npos) {
                if (!refill()) { io_error = true; break; }
                crlf = pending.find("\r\n");
            }
            if (io_error) break;
            std::string hex_sz = pending.substr(0, crlf);
            size_t semi = hex_sz.find(';');
            if (semi != std::string::npos) hex_sz = hex_sz.substr(0, semi);
            uint64_t csize = std::strtoull(hex_sz.c_str(), nullptr, 16);
            pending.erase(0, crlf + 2);
            if (csize == 0) break;

            uint64_t rem = csize;
            while (rem > 0 && !io_error) {
                if (pending.empty() && !refill()) { io_error = true; break; }
                size_t take = static_cast<size_t>(std::min<uint64_t>(rem, pending.size()));
                write_chunk(pending.data(), take);
                pending.erase(0, take);
                rem -= take;
            }
            while (pending.size() < 2 && !io_error) {
                if (!refill()) { io_error = true; break; }
            }
            if (!io_error && pending.size() >= 2) pending.erase(0, 2);
        }
    }

    std::fclose(fp);

    if (io_error) {
        std::remove(tmp_path.c_str());
        log("ERRO na transferencia de " + file_meta.file_name);
        send_http_response(fd, 500, "Internal Server Error", "application/json", "{\"message\":\"Transfer interrupted\"}");
        return;
    }

    std::string actual_sha = sha.final_hex(false);
    if (!file_meta.expected_sha256.empty() && actual_sha != file_meta.expected_sha256) {
        std::remove(tmp_path.c_str());
        log("ERRO SHA-256 divergente em " + file_meta.file_name);
        send_http_response(fd, 422, "Unprocessable Entity", "application/json", "{\"message\":\"Checksum mismatch\"}");
        return;
    }

    std::remove(final_path.c_str());
    std::rename(tmp_path.c_str(), final_path.c_str());

    bool all_done = true;
    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        if (m_session.active && m_session.id == sid) {
            m_session.files[fid].completed = true;
            size_t done = 0;
            for (const auto& kv : m_session.files) {
                if (kv.second.completed) ++done;
                else all_done = false;
            }
            m_progress.files_done = done;
            if (all_done) {
                m_session.active = false;
                m_progress.active = false;
            }
        }
    }

    log("Salvo: " + final_path + " (" + std::to_string(written / (1024 * 1024)) + " MB)");
    platform::notify("LocalSend PS4: recebido " + file_meta.file_name);
    send_http_response(fd, 200, "OK", "application/json", "");
}

void LocalSendServer::handle_cancel(int fd, const std::string& client_ip, const std::string& query) {
    auto qmap = parse_query(query);
    std::string sid = qmap["sessionId"];
    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        if (m_session.active && (sid.empty() || m_session.id == sid) && m_session.sender_ip == client_ip) {
            m_session.active = false;
            m_progress.active = false;
            log("Sessao cancelada por " + client_ip);
        }
    }
    send_http_response(fd, 200, "OK", "application/json", "");
}

void LocalSendServer::handle_web_index(int fd) {
    std::string html = R"HTML(<!DOCTYPE html>
<html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>LocalSend PS4</title>
<style>
body{background:#0f172a;color:#e2e8f0;font-family:system-ui,sans-serif;max-width:560px;margin:40px auto;padding:20px}
.card{background:#1e293b;border-radius:14px;padding:24px;border:1px solid #334155}
h1{color:#2dd4bf;margin-top:0}
input[type=file]{width:100%;margin:14px 0;padding:12px;background:#0f172a;border:1px dashed #2dd4bf;border-radius:8px;color:#fff}
button{background:#14b8a6;color:#042f2e;border:none;padding:12px 20px;border-radius:8px;font-weight:700;cursor:pointer;width:100%;font-size:16px}
progress{width:100%;height:20px;margin-top:14px}
#st{margin-top:12px;font-size:14px;color:#94a3b8}
</style></head><body><div class="card">
<h1>LocalSend PS4</h1>
<p>Envie arquivos ou <b>.pkg</b> direto para o PS4 pela rede local (arquivos .pkg vao automaticamente para <code>/data/pkg/</code>).</p>
<input id="f" type="file" multiple>
<button onclick="sendFiles()">Enviar para o PS4</button>
<progress id="p" value="0" max="100"></progress>
<div id="st">Pronto.</div></div>
<script>
async function sendFiles(){
  const files = document.getElementById('f').files;
  const st = document.getElementById('st'), p = document.getElementById('p');
  if(!files.length){ st.textContent='Selecione ao menos um arquivo.'; return; }
  for(const file of files){
    st.textContent='Enviando '+file.name+'...';
    await new Promise((res,rej)=>{
      const xhr=new XMLHttpRequest();
      xhr.open('POST','/web-upload?name='+encodeURIComponent(file.name));
      xhr.upload.onprogress=e=>{ if(e.lengthComputable){ p.value=(e.loaded/e.total)*100; st.textContent=file.name+' - '+p.value.toFixed(1)+'%'; } };
      xhr.onload=()=>{ st.textContent=xhr.status===200?('Concluido: '+file.name):('Erro HTTP '+xhr.status); res(); };
      xhr.onerror=()=>{ st.textContent='Falha de rede.'; rej(); };
      xhr.send(file);
    });
  }
}
</script></body></html>)HTML";
    send_http_response(fd, 200, "OK", "text/html; charset=utf-8", html);
}

void LocalSendServer::handle_web_upload(int fd, const std::string& query,
                                        const std::map<std::string, std::string>& headers,
                                        const std::string& initial_body) {
    auto qmap = parse_query(query);
    std::string fname = sanitize_filename(qmap["name"].empty() ? "upload.bin" : qmap["name"]);
    uint64_t total = headers.count("content-length") ? std::strtoull(headers.at("content-length").c_str(), nullptr, 10) : 0;

    std::string dest_dir = resolve_destination_dir(fname);
    platform::ensure_dir(dest_dir);
    std::string final_path = dest_dir + "/" + fname;
    std::string tmp_path = final_path + ".part";

    FILE* fp = std::fopen(tmp_path.c_str(), "wb");
    if (!fp) {
        send_http_response(fd, 500, "Internal Server Error", "application/json", "{\"message\":\"Disk error\"}");
        return;
    }

    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        m_progress.active = true;
        m_progress.current_file = fname;
        m_progress.dest_path = final_path;
        m_progress.bytes_received = 0;
        m_progress.total_bytes = total;
        m_progress.files_done = 0;
        m_progress.files_total = 1;
    }

    uint64_t written = 0;
    auto t0 = std::chrono::steady_clock::now();
    if (!initial_body.empty()) {
        size_t take = (total > 0 && initial_body.size() > total) ? static_cast<size_t>(total) : initial_body.size();
        std::fwrite(initial_body.data(), 1, take, fp);
        written += take;
    }
    std::vector<char> buf(131072);
    while (m_running.load() && (total == 0 || written < total)) {
        size_t rem = (total > 0) ? static_cast<size_t>(std::min<uint64_t>(buf.size(), total - written)) : buf.size();
        ssize_t n = ::recv(fd, buf.data(), rem, 0);
        if (n <= 0) break;
        std::fwrite(buf.data(), 1, static_cast<size_t>(n), fp);
        written += static_cast<uint64_t>(n);
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::lock_guard<std::mutex> lk(m_state_mtx);
        m_progress.bytes_received = written;
        m_progress.speed_mbps = (secs > 0.05) ? (static_cast<double>(written) / (1024.0 * 1024.0) / secs) : 0.0;
    }
    std::fclose(fp);
    std::remove(final_path.c_str());
    std::rename(tmp_path.c_str(), final_path.c_str());
    {
        std::lock_guard<std::mutex> lk(m_state_mtx);
        m_progress.active = false;
        m_progress.files_done = 1;
    }
    log("Web Upload concluido: " + final_path);
    platform::notify("LocalSend PS4: recebido " + fname);
    send_http_response(fd, 200, "OK", "application/json", "{\"status\":\"ok\"}");
}

void LocalSendServer::toggle_auto_accept() {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    m_cfg.auto_accept = !m_cfg.auto_accept;
    log(std::string("Auto-Aceitar: ") + (m_cfg.auto_accept ? "ATIVADO" : "DESATIVADO"));
}

void LocalSendServer::cycle_dest_mode() {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    int next = (static_cast<int>(m_cfg.dest_mode) + 1) % 3;
    m_cfg.dest_mode = static_cast<DestMode>(next);
    log("Destino alterado para: " + dest_mode_label());
}

void LocalSendServer::respond_pending(bool accept) {
    std::lock_guard<std::mutex> lk(m_prompt_mtx);
    if (m_prompt.active) {
        m_prompt_decision = accept ? 1 : -1;
        m_prompt_cv.notify_all();
    }
}

std::string LocalSendServer::ip() const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    return m_local_ip;
}

std::string LocalSendServer::alias() const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    return m_cfg.alias;
}

bool LocalSendServer::auto_accept() const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    return m_cfg.auto_accept;
}

DestMode LocalSendServer::dest_mode() const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    return m_cfg.dest_mode;
}

std::string LocalSendServer::dest_mode_label() const {
    switch (m_cfg.dest_mode) {
        case DestMode::AUTO_SPLIT: return "Auto (.pkg -> /data/pkg | outros -> /data/LocalSend)";
        case DestMode::ALL_LOCALSEND: return "Tudo em /data/LocalSend";
        case DestMode::ALL_PKG: return "Tudo em /data/pkg";
    }
    return "Auto";
}

std::vector<PeerInfo> LocalSendServer::peers() const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    std::vector<PeerInfo> out;
    for (const auto& kv : m_peers) out.push_back(kv.second);
    return out;
}

PendingPrompt LocalSendServer::pending_prompt() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(m_prompt_mtx));
    return m_prompt;
}

TransferProgress LocalSendServer::progress() const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    return m_progress;
}

std::vector<std::string> LocalSendServer::recent_logs() const {
    std::lock_guard<std::mutex> lk(m_state_mtx);
    return std::vector<std::string>(m_logs.begin(), m_logs.end());
}

} // namespace localsend
