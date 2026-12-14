// Console driver for the same runner and engine: on Linux for QuickJS, and
// under Wine for the Xbox engine builds.  t3-bench-cli DIR [RUNS]
#include "bench.h"
#include <cstdlib>

int main(int argc, char **argv)
{
    if (argc < 2) return std::fprintf(stderr, "usage: %s DIR [RUNS]\n", argv[0]), 2;
    std::string dir = argv[1];
    if (dir.back() != '/' && dir.back() != '\\') dir += '/';
    return runBench(stdout, nullptr, dir, argc > 2 ? std::atoi(argv[2]) : 1) ? 1 : 0;
}
