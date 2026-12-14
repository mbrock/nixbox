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
    const int failures = bun_probe(report, package_dir.c_str(), output_dir.c_str());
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
    char *pref = SDL_GetPrefPath("nixbox", "bun-probe");
    if (!pref) return 1;
    report_path = std::string{pref} + "bun.txt";
    output_dir = widen(pref);
    SDL_free(pref);
    package_dir = widen(SDL_GetBasePath());
    std::remove(report_path.c_str());
    SDL_Thread *worker = SDL_CreateThread(run, "bun-probe", nullptr);

    for (bool running = true; running;) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT) running = false;
        SDL_SetRenderDrawColorFloat(renderer, 0.04f, 0.05f, 0.08f, 1);
        SDL_RenderClear(renderer);
        SDL_SetRenderScale(renderer, 2, 2);
        SDL_SetRenderDrawColorFloat(renderer, 0.98f, 0.85f, 0.6f, 1);
        SDL_RenderDebugText(renderer, 24, 20, "Bun 1.4.4, built from source on Linux, inside an Xbox package");
        SDL_SetRenderScale(renderer, 1.5f, 1.5f);
        SDL_SetRenderDrawColorFloat(renderer, 0.9f, 0.93f, 0.96f, 1);
        std::ifstream log{report_path};
        int row = 0;
        for (std::string line; std::getline(log, line); ++row)
            SDL_RenderDebugText(renderer, 32 + (row / 36) * 640, 64 + (row % 36) * 18, line.c_str());
        SDL_SetRenderScale(renderer, 1, 1);
        SDL_RenderPresent(renderer);
    }
    SDL_DetachThread(worker);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
