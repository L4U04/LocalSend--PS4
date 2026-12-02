#pragma once
#include <string>

namespace platform {

bool init();
void shutdown();
std::string get_local_ipv4();
void notify(const std::string& message);
bool ensure_dir(const std::string& path);
std::string default_download_dir();
std::string default_pkg_dir();

} // namespace platform
