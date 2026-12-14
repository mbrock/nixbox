// SDL's UWP entry point must be compiled as C++20; the host itself is C.
#include <SDL3/SDL_main.h>

extern "C" int rnx_main(void);

int main(int, char **) { return rnx_main(); }
