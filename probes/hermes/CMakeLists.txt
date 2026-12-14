cmake_minimum_required(VERSION 3.20)
project(hermes_probe LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(SDL3 CONFIG REQUIRED)
# The Linux compiler writes the bytecode the console loads.
add_custom_command(OUTPUT probe.hbc
  COMMAND "${HERMESC}" -O -emit-binary -out probe.hbc "${CMAKE_CURRENT_SOURCE_DIR}/probe.js"
  DEPENDS probe.js VERBATIM)
add_custom_target(probe_bytecode ALL DEPENDS probe.hbc)
add_executable(hermes-probe WIN32 main.cpp)
target_include_directories(hermes-probe PRIVATE "${HERMES_ROOT}/include")
target_link_libraries(hermes-probe PRIVATE SDL3::SDL3
  "${HERMES_ROOT}/lib/hermesvm_a.lib" "${HERMES_ROOT}/lib/jsi.lib")
install(TARGETS hermes-probe RUNTIME DESTINATION bin)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/probe.hbc" DESTINATION share/hermes-probe)
install(FILES "${HERMES_ROOT}/LICENSE" DESTINATION share/hermes-probe RENAME HERMES-LICENSE)
