// Xbox host: runs the benchmark on its own thread, as React Native runs
// JavaScript off the UI thread, and draws the report while it runs. The
// report and every sample go to LocalState/nixbox/<package>/.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "bench.h"
#include <mutex>
#include <string>
#include <vector>

namespace {
std::mutex mutex;
std::vector<std::string> lines;
std::string base, pref;

void say(const std::string &line)
{
    std::lock_guard lock{mutex};
    lines.push_back(line);
}

int SDLCALL bench(void *)
{
    FILE *report = std::fopen((pref + "report.txt").c_str(), "w");
    FILE *samples = std::fopen((pref + "samples.csv").c_str(), "w");
    if (!report) return say("cannot write report.txt"), 1;
    runBench(report, samples, base, BENCH_RUNS, say);
    std::fclose(report);
    if (samples) std::fclose(samples);
    return 0;
}
} // namespace

int main(int, char **)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("T3 engine benchmark", 1920, 1080, SDL_WINDOW_FULLSCREEN, &window, &renderer))
        return 1;
    SDL_SetRenderVSync(renderer, 1);
    char *prefPath = SDL_GetPrefPath("nixbox", BENCH_NAME);
    const char *basePath = SDL_GetBasePath();
    if (!prefPath || !basePath) return 1;
    pref = prefPath;
    base = basePath;
    SDL_free(prefPath);

    // QuickJS's stack limit is 768 KB, as in the React Native port; the
    // thread has room for that and for the other engines' native frames.
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)bench);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, "bench");
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 16 << 20);
    SDL_Thread *thread = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    if (!thread) say(std::string{"cannot start the bench thread: "} + SDL_GetError());

    for (bool running = true; running;) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT) running = false;
        SDL_SetRenderDrawColorFloat(renderer, 0.04f, 0.06f, 0.09f, 1);
        SDL_RenderClear(renderer);
        SDL_SetRenderScale(renderer, 2, 2);
        SDL_SetRenderDrawColorFloat(renderer, 0.4f, 0.8f, 1, 1);
        SDL_RenderDebugText(renderer, 24, 16, "T3 Code workload / Xbox engine benchmark");
        SDL_SetRenderScale(renderer, 1.25f, 1.25f);
        {
            std::lock_guard lock{mutex};
            int row = 0;
            for (const std::string &line : lines) {
                if (line.starts_with("PASS")) SDL_SetRenderDrawColorFloat(renderer, 0.45f, 0.9f, 0.65f, 1);
                else if (line.starts_with("FAIL")) SDL_SetRenderDrawColorFloat(renderer, 1, 0.4f, 0.35f, 1);
                else SDL_SetRenderDrawColorFloat(renderer, 0.9f, 0.93f, 0.96f, 1);
                SDL_RenderDebugText(renderer, 32, 56 + row++ * 13, line.c_str());
            }
        }
        SDL_SetRenderScale(renderer, 1, 1);
        SDL_RenderPresent(renderer);
    }
    SDL_WaitThread(thread, nullptr);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
