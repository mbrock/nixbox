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
set(PROBE_NAME bun-probe CACHE STRING "executable and LocalState name")
set(PROBE_IPC 0 CACHE STRING "1 for the IPC probe")
set(PROBE_T3 0 CACHE STRING "1 for the T3 workload benchmark")
add_executable(${PROBE_NAME} WIN32 main.cpp probe.c ipc.c t3.c "${CMAKE_CURRENT_BINARY_DIR}/probe-api.lib")
target_compile_definitions(${PROBE_NAME} PRIVATE _CRT_SECURE_NO_WARNINGS
  PROBE_NAME="${PROBE_NAME}" BUN_PROBE_IPC=${PROBE_IPC} BUN_PROBE_T3=${PROBE_T3})
target_link_libraries(${PROBE_NAME} PRIVATE SDL3::SDL3 "${CMAKE_CURRENT_BINARY_DIR}/probe-api.lib")
install(TARGETS ${PROBE_NAME} RUNTIME DESTINATION bin)
