// SDL's UWP entry point must be compiled as C++; the test host is C.
#include <SDL3/SDL_main.h>

extern "C" int xpo_test_main(void);

int main(int, char **) { return xpo_test_main(); }
