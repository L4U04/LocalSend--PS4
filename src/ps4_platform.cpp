#include "ps4_platform.hpp"
#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __PS4__
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>
#endif

namespace platform {

static std::string probe_local_ipv4_udp() {
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return "127.0.0.1";
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    ::inet_pton(AF_INET, "192.168.1.1", &dst.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) == 0) {
        sockaddr_in local{};
        socklen_t len = sizeof(local);
        if (::getsockname(fd, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
            char buf[INET_ADDRSTRLEN]{};
            if (::inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf))) {
                ::close(fd);
                return std::string(buf);
            }
        }
    }
    ::close(fd);
    return "0.0.0.0";
}

bool init() {
#ifdef __PS4__
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_PAD);
    sceNetInit();
    sceNetCtlInit();
#endif
    ensure_dir(default_download_dir());
    ensure_dir(default_pkg_dir());
    return true;
}

void shutdown() {
#ifdef __PS4__
    sceNetCtlTerm();
    sceNetTerm();
#endif
}

std::string get_local_ipv4() {
#ifdef __PS4__
    OrbisNetCtlInfo info{};
    if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) == 0 && info.ip_address[0] != '\0') {
        return std::string(info.ip_address);
    }
#endif
    return probe_local_ipv4_udp();
}

void notify(const std::string& message) {
#ifdef __PS4__
    OrbisNotificationRequest req{};
    std::memset(&req, 0, sizeof(req));
    req.type = OrbisNotificationRequestType::NotificationRequest;
    req.targetId = -1;
    req.useIconImageUri = 1;
    std::snprintf(req.uri, sizeof(req.uri), "cxml://psnotification/tex_icon_system");
    std::snprintf(req.message, sizeof(req.message), "%s", message.c_str());
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
#else
    std::printf("[NOTIFY] %s\n", message.c_str());
    std::fflush(stdout);
#endif
}

bool ensure_dir(const std::string& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) == 0) return S_ISDIR(st.st_mode);
    return ::mkdir(path.c_str(), 0777) == 0;
}

std::string default_download_dir() {
#ifdef __PS4__
    return "/data/LocalSend";
#else
    return "./downloads";
#endif
}

std::string default_pkg_dir() {
#ifdef __PS4__
    return "/data/pkg";
#else
    return "./downloads_pkg";
#endif
}

} // namespace platform
