#include "localsend_proto.hpp"
#include "ps4_platform.hpp"
#include "ps4_ui.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
    platform::init();

    localsend::ServerConfig cfg;
    cfg.alias = "PlayStation 4";
    cfg.device_model = "PlayStation 4 (Orbis)";
    cfg.device_type = "headless";
    cfg.port = localsend::DEFAULT_PORT;
    cfg.auto_accept = true;
    cfg.dest_mode = localsend::DestMode::AUTO_SPLIT;

    for (int i = 1; i + 1 < argc; i += 2) {
        std::string flag = argv[i];
        std::string val = argv[i + 1];
        if (flag == "--port") cfg.port = static_cast<uint16_t>(std::atoi(val.c_str()));
        else if (flag == "--pin") cfg.pin = val;
        else if (flag == "--alias") cfg.alias = val;
    }

    localsend::LocalSendServer server(cfg);
    if (!server.start()) {
        std::printf("Falha ao iniciar servidor LocalSend.\n");
        platform::shutdown();
        return 1;
    }

    int rc = ui::run_ui_loop(server);

    server.stop();
    platform::shutdown();
    return rc;
}
