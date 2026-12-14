cmake_minimum_required(VERSION 3.20)
project(bun_probe LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(SDL3 CONFIG REQUIRED)
# Deliberate desktop imports (probe.def), kept out of the shared toolchain.
find_program(LLVM_DLLTOOL llvm-dlltool REQUIRED)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/probe-api.lib"
  COMMAND "${LLVM_DLLTOOL}" -m i386:x86-64 -d "${CMAKE_CURRENT_SOURCE_DIR}/probe.def"
    -l "${CMAKE_CURRENT_BINARY_DIR}/probe-api.lib"
  DEPENDS probe.def VERBATIM)
add_executable(bun-probe WIN32 main.cpp probe.c "${CMAKE_CURRENT_BINARY_DIR}/probe-api.lib")
target_compile_definitions(bun-probe PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(bun-probe PRIVATE SDL3::SDL3 "${CMAKE_CURRENT_BINARY_DIR}/probe-api.lib")
install(TARGETS bun-probe RUNTIME DESTINATION bin)
