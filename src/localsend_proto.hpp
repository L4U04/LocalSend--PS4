#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace localsend {

static constexpr uint16_t DEFAULT_PORT = 53317;
static constexpr const char* MULTICAST_GROUP = "224.0.0.167";
static constexpr const char* PROTOCOL_VERSION = "2.0";

enum class DestMode {
    AUTO_SPLIT = 0, // .pkg -> /data/pkg, others -> /data/LocalSend
    ALL_LOCALSEND,  // everything -> /data/LocalSend
    ALL_PKG         // everything -> /data/pkg
};

struct PeerInfo {
    std::string ip;
    uint16_t port = DEFAULT_PORT;
    std::string alias;
    std::string device_model;
    std::string device_type;
    std::string fingerprint;
    std::string protocol;
    int64_t last_seen_epoch = 0;
};

struct IncomingFile {
    std::string id;
    std::string file_name;
    uint64_t size = 0;
    std::string file_type;
    std::string expected_sha256;
    std::string token;
    bool completed = false;
};

struct PendingPrompt {
    bool active = false;
    std::string session_id;
    std::string sender_alias;
    std::string sender_ip;
    size_t file_count = 0;
    uint64_t total_bytes = 0;
    std::string first_file_name;
};

struct TransferProgress {
    bool active = false;
    std::string current_file;
    std::string dest_path;
    uint64_t bytes_received = 0;
    uint64_t total_bytes = 0;
    double speed_mbps = 0.0;
    size_t files_done = 0;
    size_t files_total = 0;
};

struct ServerConfig {
    std::string alias = "PlayStation 4";
    std::string device_model = "PlayStation 4 (Orbis)";
    std::string device_type = "headless";
    std::string pin;
    uint16_t port = DEFAULT_PORT;
    bool auto_accept = true;
    DestMode dest_mode = DestMode::AUTO_SPLIT;
};

class LocalSendServer {
public:
    explicit LocalSendServer(const ServerConfig& cfg);
    ~LocalSendServer();

    bool start();
    void stop();

    void announce_now();
    void toggle_auto_accept();
    void cycle_dest_mode();
    void respond_pending(bool accept);

    std::string ip() const;
    uint16_t port() const { return m_cfg.port; }
    std::string alias() const;
    std::string fingerprint() const { return m_fingerprint; }
    bool auto_accept() const;
    DestMode dest_mode() const;
    std::string dest_mode_label() const;
    std::vector<PeerInfo> peers() const;
    PendingPrompt pending_prompt() const;
    TransferProgress progress() const;
    std::vector<std::string> recent_logs() const;

private:
    struct Session {
        std::string id;
        std::string sender_ip;
        std::string sender_alias;
        std::map<std::string, IncomingFile> files;
        bool active = false;
    };

    ServerConfig m_cfg;
    std::string m_local_ip;
    std::string m_fingerprint;

    std::atomic<bool> m_running{false};
    int m_tcp_fd = -1;
    int m_udp_fd = -1;

    std::thread m_tcp_thread;
    std::thread m_udp_thread;
    std::thread m_announce_thread;

    mutable std::mutex m_state_mtx;
    std::map<std::string, PeerInfo> m_peers;
    Session m_session;
    TransferProgress m_progress;
    std::deque<std::string> m_logs;

    std::mutex m_prompt_mtx;
    std::condition_variable m_prompt_cv;
    PendingPrompt m_prompt;
    int m_prompt_decision = 0;

    void log(const std::string& msg);
    std::string build_info_json(bool include_announce, bool announce_val) const;
    std::string random_token(size_t bytes = 16);
    std::string sanitize_filename(const std::string& name) const;
    std::string resolve_destination_dir(const std::string& filename) const;

    void tcp_accept_loop();
    void udp_multicast_loop();
    void periodic_announce_loop();
    void handle_http_client(int client_fd, const std::string& client_ip);

    void send_http_response(int fd, int status, const char* reason,
                            const std::string& content_type, const std::string& body);
    void send_multicast_packet(bool announce_flag);
    void register_with_peer_http(const std::string& peer_ip, uint16_t peer_port, const std::string& proto);

    void handle_info(int fd);
    void handle_register(int fd, const std::string& client_ip, const std::string& body);
    void handle_prepare_upload(int fd, const std::string& client_ip,
                               const std::string& query, const std::string& body);
    void handle_upload(int fd, const std::string& client_ip, const std::string& query,
                       const std::map<std::string, std::string>& headers,
                       const std::string& initial_body);
    void handle_cancel(int fd, const std::string& client_ip, const std::string& query);
    void handle_web_index(int fd);
    void handle_web_upload(int fd, const std::string& query,
                           const std::map<std::string, std::string>& headers,
                           const std::string& initial_body);
};

} // namespace localsend
