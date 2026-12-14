#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <fstream>
#include <string>

#include "probe.h"

static std::string report_path;
static std::wstring package_dir, output_dir;

static std::wstring widen(const char *utf8)
{
    std::wstring result(MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, result.data(), int(result.size()));
    result.pop_back();
    return result;
}

// Bun may take a minute per run; the UI thread keeps the view responsive.
static int run(void *)
{
    FILE *report = std::fopen(report_path.c_str(), "w");
    if (!report) return 1;
#if BUN_PROBE_T3
    const int failures = bun_t3(report, package_dir.c_str(), output_dir.c_str());
#elif BUN_PROBE_IPC
    const int failures = bun_ipc(report, package_dir.c_str(), output_dir.c_str());
#else
    const int failures = bun_probe(report, package_dir.c_str(), output_dir.c_str());
#endif
    std::fclose(report);
    return failures;
}

int main(int, char **)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("Bun on Xbox", 1920, 1080, SDL_WINDOW_FULLSCREEN, &window,
                                     &renderer))
        return 1;
    SDL_SetRenderVSync(renderer, 1);
    char *pref = SDL_GetPrefPath("nixbox", PROBE_NAME);
    if (!pref) return 1;
    report_path = std::string{pref} + "bun.txt";
    output_dir = widen(pref);
    SDL_free(pref);
    package_dir = widen(SDL_GetBasePath());
    std::remove(report_path.c_str());
    SDL_Thread *worker = SDL_CreateThread(run, PROBE_NAME, nullptr);

    for (bool running = true; running;) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT) running = false;
        SDL_SetRenderDrawColorFloat(renderer, 0.04f, 0.05f, 0.08f, 1);
        SDL_RenderClear(renderer);
        SDL_SetRenderScale(renderer, 2, 2);
        SDL_SetRenderDrawColorFloat(renderer, 0.98f, 0.85f, 0.6f, 1);
#if BUN_PROBE_T3
        SDL_RenderDebugText(renderer, 24, 20, "Bun 1.4.4 running the shared T3 Code workload");
#elif BUN_PROBE_IPC
        SDL_RenderDebugText(renderer, 24, 20, "Bun 1.4.4 child process driving this grid over pipes");
#else
        SDL_RenderDebugText(renderer, 24, 20, "Bun 1.4.4, built from source on Linux, inside an Xbox package");
#endif
        // Two 920-pixel columns of 10-pixel characters. Lines longer than a
        // column wrap onto indented rows, so no line runs into the next column;
        // bun.txt in LocalState keeps every line whole.
        constexpr float scale = 1.25f;
        constexpr int width = 91, rows_per_column = 49;
        SDL_SetRenderScale(renderer, scale, scale);
        SDL_SetRenderDrawColorFloat(renderer, 0.9f, 0.93f, 0.96f, 1);
        std::ifstream log{report_path};
        int row = 0;
        for (std::string line; std::getline(log, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            for (size_t at = 0, first = 1; first || at < line.size(); first = 0, ++row) {
                const std::string piece =
                    first ? line.substr(0, width) : "    " + line.substr(at, width - 4);
                at += first ? width : width - 4;
                SDL_RenderDebugText(renderer, (40 + (row / rows_per_column) * 920) / scale,
                                    (84 + (row % rows_per_column) * 20) / scale, piece.c_str());
            }
        }
        SDL_SetRenderScale(renderer, 1, 1);
#if BUN_PROBE_IPC
        // Drawn only from Bun's updates: lit tiles and the cursor.
        BunIpcGrid grid;
        bun_ipc_snapshot(&grid);
        for (int y = 0; y < BUN_IPC_H; ++y)
            for (int x = 0; x < BUN_IPC_W; ++x) {
                SDL_FRect tile{1020.0f + x * 52, 160.0f + y * 52, 46, 46};
                if (grid.tiles[y * BUN_IPC_W + x])
                    SDL_SetRenderDrawColorFloat(renderer, 0.98f, 0.75f, 0.35f, 1);
                else
                    SDL_SetRenderDrawColorFloat(renderer, 0.16f, 0.19f, 0.26f, 1);
                SDL_RenderFillRect(renderer, &tile);
            }
        SDL_FRect cursor{1016.0f + grid.cx * 52, 156.0f + grid.cy * 52, 54, 54};
        SDL_SetRenderDrawColorFloat(renderer, 0.4f, 0.85f, 1, 1);
        for (int i = 0; i < 3; ++i, cursor.x += 1, cursor.y += 1, cursor.w -= 2, cursor.h -= 2)
            SDL_RenderRect(renderer, &cursor);
#endif
        SDL_RenderPresent(renderer);
    }
    SDL_DetachThread(worker);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
