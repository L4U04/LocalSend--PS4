#include "ps4_ui.hpp"
#include <chrono>
#include <cstdio>
#include <thread>

#ifdef USE_SDL2
#include "font8x8.hpp"
#include <SDL2/SDL.h>

namespace ui {

static void draw_rect(SDL_Renderer* ren, int x, int y, int w, int h,
                      uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    SDL_SetRenderDrawColor(ren, r, g, b, a);
    SDL_Rect rc{x, y, w, h};
    SDL_RenderFillRect(ren, &rc);
}

static void draw_border(SDL_Renderer* ren, int x, int y, int w, int h,
                        uint8_t r, uint8_t g, uint8_t b) {
    SDL_SetRenderDrawColor(ren, r, g, b, 255);
    SDL_Rect rc{x, y, w, h};
    SDL_RenderDrawRect(ren, &rc);
}

static void draw_text(SDL_Renderer* ren, int x, int y, const std::string& text,
                      int scale, uint8_t r, uint8_t g, uint8_t b) {
    SDL_SetRenderDrawColor(ren, r, g, b, 255);
    int cx = x;
    for (unsigned char ch : text) {
        if (ch < 32 || ch > 126) ch = '?';
        const uint8_t* glyph = FONT8X8[ch - 32];
        for (int row = 0; row < 8; ++row) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; ++col) {
                if (bits & (1 << col)) {
                    SDL_Rect px{cx + col * scale, y + row * scale, scale, scale};
                    SDL_RenderFillRect(ren, &px);
                }
            }
        }
        cx += 8 * scale;
    }
}

int run_ui_loop(localsend::LocalSendServer& server) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
        std::printf("SDL_Init falhou: %s\n", SDL_GetError());
        return -1;
    }

    const int W = 1920, H = 1080;
    SDL_Window* win = SDL_CreateWindow("LocalSend PS4", 0, 0, W, H, SDL_WINDOW_SHOWN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);

    SDL_GameController* pad = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            pad = SDL_GameControllerOpen(i);
            break;
        }
    }

    bool quit = false;
    while (!quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = true;
            if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_A: server.respond_pending(true); break;
                    case SDL_CONTROLLER_BUTTON_B: server.respond_pending(false); break;
                    case SDL_CONTROLLER_BUTTON_Y: server.cycle_dest_mode(); break;
                    case SDL_CONTROLLER_BUTTON_X: server.toggle_auto_accept(); break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: server.announce_now(); break;
                    case SDL_CONTROLLER_BUTTON_START: quit = true; break;
                    default: break;
                }
            } else if (ev.type == SDL_KEYDOWN) {
                if (ev.key.keysym.sym == SDLK_ESCAPE) quit = true;
                if (ev.key.keysym.sym == SDLK_r) server.announce_now();
                if (ev.key.keysym.sym == SDLK_a) server.toggle_auto_accept();
                if (ev.key.keysym.sym == SDLK_d) server.cycle_dest_mode();
                if (ev.key.keysym.sym == SDLK_RETURN) server.respond_pending(true);
                if (ev.key.keysym.sym == SDLK_BACKSPACE) server.respond_pending(false);
            }
        }

        draw_rect(ren, 0, 0, W, H, 15, 23, 42);
        draw_rect(ren, 0, 0, W, 110, 17, 94, 89);
        draw_text(ren, 60, 32, "LOCALSEND PS4  (PROTOCOLO v2.0)", 4, 240, 253, 250);
        draw_text(ren, 1340, 42, "PORTA TCP/UDP 53317", 3, 204, 251, 241);

        draw_rect(ren, 60, 150, 860, 360, 30, 41, 59);
        draw_border(ren, 60, 150, 860, 360, 45, 212, 191);
        draw_text(ren, 90, 180, "STATUS DO CONSOLE", 3, 45, 212, 191);
        draw_text(ren, 90, 235, "Nome na rede: " + server.alias(), 3, 241, 245, 249);
        draw_text(ren, 90, 280, "IP Local:     " + server.ip(), 3, 250, 204, 21);
        draw_text(ren, 90, 325, "Web Upload:   http://" + server.ip() + ":53317/", 2, 148, 163, 184);
        draw_text(ren, 90, 370, std::string("Auto-Aceitar: ") + (server.auto_accept() ? "ATIVADO" : "MANUAL [X/O]"), 3,
                  server.auto_accept() ? 74 : 251, server.auto_accept() ? 222 : 146, server.auto_accept() ? 128 : 60);
        draw_text(ren, 90, 420, "Destino: " + server.dest_mode_label(), 2, 226, 232, 240);
        draw_text(ren, 90, 460, "Dica: No LocalSend do PC/Celular, desative Criptografia (HTTP)", 2, 148, 163, 184);

        draw_rect(ren, 960, 150, 900, 360, 30, 41, 59);
        draw_border(ren, 960, 150, 900, 360, 51, 65, 85);
        auto peer_list = server.peers();
        draw_text(ren, 990, 180, "DISPOSITIVOS NA REDE (" + std::to_string(peer_list.size()) + ")", 3, 45, 212, 191);
        int py = 235;
        if (peer_list.empty()) {
            draw_text(ren, 990, py, "Aguardando anuncios multicast (224.0.0.167:53317)...", 2, 148, 163, 184);
            draw_text(ren, 990, py + 35, "Pressione [R1] para reenviar anuncio na rede.", 2, 148, 163, 184);
        } else {
            for (size_t i = 0; i < peer_list.size() && i < 6; ++i) {
                const auto& p = peer_list[i];
                draw_text(ren, 990, py, "- " + p.alias + "  [" + p.ip + ":" + std::to_string(p.port) + " " + p.protocol + "]", 2, 226, 232, 240);
                py += 40;
            }
        }

        auto prompt = server.pending_prompt();
        auto prog = server.progress();
        draw_rect(ren, 60, 540, 1800, 180, 30, 41, 59);
        if (prompt.active) {
            draw_border(ren, 60, 540, 1800, 180, 250, 204, 21);
            draw_text(ren, 90, 565, "SOLICITACAO DE RECEBIMENTO DE: " + prompt.sender_alias + " (" + prompt.sender_ip + ")", 3, 250, 204, 21);
            char szbuf[128];
            std::snprintf(szbuf, sizeof(szbuf), "%zu arquivo(s) - %.2f MB - Primeiro: %s",
                          prompt.file_count, prompt.total_bytes / (1024.0 * 1024.0), prompt.first_file_name.c_str());
            draw_text(ren, 90, 615, szbuf, 2, 241, 245, 249);
            draw_text(ren, 90, 665, "[X] ACEITAR TRANSFERENCIA        [O] RECUSAR", 3, 74, 222, 128);
        } else if (prog.active) {
            draw_border(ren, 60, 540, 1800, 180, 20, 184, 166);
            draw_text(ren, 90, 565, "RECEBENDO: " + prog.current_file, 3, 45, 212, 191);
            double pct = (prog.total_bytes > 0) ? (100.0 * prog.bytes_received / prog.total_bytes) : 0.0;
            if (pct > 100.0) pct = 100.0;
            draw_rect(ren, 90, 615, 1740, 36, 15, 23, 42);
            draw_rect(ren, 90, 615, static_cast<int>(1740.0 * pct / 100.0), 36, 20, 184, 166);
            char pbuf[160];
            std::snprintf(pbuf, sizeof(pbuf), "%.1f%%  |  %.2f / %.2f MB  |  %.2f MB/s  |  Arquivo %zu/%zu",
                          pct, prog.bytes_received / (1024.0 * 1024.0),
                          prog.total_bytes / (1024.0 * 1024.0), prog.speed_mbps,
                          prog.files_done + 1, prog.files_total);
            draw_text(ren, 90, 668, pbuf, 2, 226, 232, 240);
        } else {
            draw_border(ren, 60, 540, 1800, 180, 51, 65, 85);
            draw_text(ren, 90, 575, "AGUARDANDO ARQUIVOS...", 3, 148, 163, 184);
            draw_text(ren, 90, 630, "Abra o LocalSend no PC ou Celular (mesmo Wi-Fi/LAN) e selecione 'PlayStation 4'.", 2, 203, 213, 225);
            draw_text(ren, 90, 665, "Ou acesse http://" + server.ip() + ":53317/ pelo navegador para enviar .pkg direto.", 2, 148, 163, 184);
        }

        draw_rect(ren, 60, 750, 1800, 230, 15, 23, 42);
        draw_border(ren, 60, 750, 1800, 230, 51, 65, 85);
        draw_text(ren, 85, 765, "LOG DE EVENTOS", 2, 45, 212, 191);
        auto logs = server.recent_logs();
        int ly = 795;
        size_t start_idx = logs.size() > 7 ? logs.size() - 7 : 0;
        for (size_t i = start_idx; i < logs.size(); ++i) {
            draw_text(ren, 85, ly, logs[i], 2, 203, 213, 225);
            ly += 25;
        }

        draw_rect(ren, 0, 1005, W, 75, 2, 6, 23);
        draw_text(ren, 60, 1030, "[X] Aceitar   [O] Recusar   [Triangulo] Destino   [Quadrado] Auto-Aceitar   [R1] Anunciar   [OPTIONS] Sair", 2, 226, 232, 240);

        SDL_RenderPresent(ren);
        SDL_Delay(33);
    }

    if (pad) SDL_GameControllerClose(pad);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

} // namespace ui

#else

#include <csignal>
static volatile std::sig_atomic_t g_stop_cli = 0;
static void on_sigint(int) { g_stop_cli = 1; }

namespace ui {

int run_ui_loop(localsend::LocalSendServer& server) {
    std::signal(SIGINT, on_sigint);
    std::signal(SIGTERM, on_sigint);
    std::printf("==================================================\n");
    std::printf(" LocalSend PS4 (Modo Teste Linux Headless)\n");
    std::printf(" IP: %s | Porta: %u | Auto-Aceitar: ON\n", server.ip().c_str(), server.port());
    std::printf(" Web Upload: http://%s:%u/\n", server.ip().c_str(), server.port());
    std::printf(" Pressione Ctrl+C para encerrar.\n");
    std::printf("==================================================\n");
    std::fflush(stdout);
    while (!g_stop_cli) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    return 0;
}

} // namespace ui

#endif
