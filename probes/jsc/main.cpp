#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <fstream>
#include <string>

extern "C" int jsc_probe(FILE *report, const char *compileLog);

int main(int, char **)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("JavaScriptCore probe", 1920, 1080,
            SDL_WINDOW_FULLSCREEN, &window, &renderer)) return 1;
    SDL_SetRenderVSync(renderer, 1);
    char *pref = SDL_GetPrefPath("nixbox", "jsc-probe");
    if (!pref) return 1;
    const std::string path = std::string{pref} + "jsc.txt";
    const std::string compileLog = std::string{pref} + "compile.txt";
    SDL_free(pref);
    FILE *report = std::fopen(path.c_str(), "w");
    if (!report) return 1;
    const int failures = jsc_probe(report, compileLog.c_str());
    std::fclose(report);

    // The compile log can be long: show how many functions each tier compiled.
    int tiers[3] = {};
    std::ifstream compiled{compileLog};
    for (std::string line; std::getline(compiled, line);) {
        if (line.find("Baseline") != std::string::npos) ++tiers[0];
        else if (line.find("FTL") != std::string::npos) ++tiers[2];
        else if (line.find("DFG") != std::string::npos) ++tiers[1];
    }
    if (FILE *append = std::fopen(path.c_str(), "a")) {
        std::fprintf(append, "compile log: %d Baseline, %d DFG, %d FTL lines\n", tiers[0], tiers[1], tiers[2]);
        std::fclose(append);
    }

    for (bool running = true; running;) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT) running = false;
        SDL_SetRenderDrawColorFloat(renderer, 0.04f, 0.06f, 0.09f, 1);
        SDL_RenderClear(renderer);
        SDL_SetRenderScale(renderer, 2, 2);
        SDL_SetRenderDrawColorFloat(renderer, 0.4f, 0.8f, 1, 1);
        SDL_RenderDebugText(renderer, 24, 20, "JavaScriptCore / Xbox (Bun prebuilt, C API)");
        SDL_SetRenderDrawColorFloat(renderer, 0.9f, 0.93f, 0.96f, 1);
        SDL_SetRenderScale(renderer, 1.5f, 1.5f);
        std::ifstream log{path};
        int row = 0;
        for (std::string line; std::getline(log, line); ++row)
            SDL_RenderDebugText(renderer, 32, 64 + row * 18, line.c_str());
        SDL_SetRenderScale(renderer, 1, 1);
        SDL_RenderPresent(renderer);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return failures ? 1 : 0;
}
