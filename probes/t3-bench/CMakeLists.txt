cmake_minimum_required(VERSION 3.20)
project(t3_bench LANGUAGES C CXX)
# probes/jsc builds its shims as C++23.
set(CMAKE_CXX_STANDARD 23)
set(ENGINE "" CACHE STRING "quickjs, hermes or jsc")
set(BENCH_NAME "t3-bench" CACHE STRING "Package name, for the LocalState directory")
set(BENCH_RUNS 3 CACHE STRING "Fresh-engine runs per launch")
set(BENCH_BYTECODE 0 CACHE STRING "1 loads precompiled bytecode (QuickJS, Hermes)")
set(BENCH_JIT 1 CACHE STRING "0 sets JSC_useJIT=false")
set(BENCH_APP ON CACHE BOOL "Build the SDL app; OFF builds only the console driver")
set(WORKLOAD "" CACHE FILEPATH "Workload file to install beside the executable")
set(QUICKJS_DIR "" CACHE PATH "Patched QuickJS source directory")
set(QUICKJS_COMPAT "" CACHE PATH "ports/react-native/compat")
set(HERMES_ROOT "" CACHE PATH "Hermes VM and JSI")
set(BUN_WEBKIT "" CACHE PATH "Unpacked bun-webkit-windows-amd64 archive")
set(ZSTD_SOURCE "" CACHE PATH "zstd source tree")
set(JSC_PROBE "" CACHE PATH "probes/jsc, for its shims")

# The runner and one engine, shared by the app and the console driver.
# Objects, not an archive: the JSC shims are only referenced from JSC.lib.
add_library(bench OBJECT bench.cpp engine-${ENGINE}.cpp)
target_include_directories(bench PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(bench PRIVATE BENCH_BYTECODE=${BENCH_BYTECODE} BENCH_JIT=${BENCH_JIT})

if(ENGINE STREQUAL "quickjs")
  # Compiled as ports/react-native/meson.build compiles it.
  file(READ "${QUICKJS_DIR}/VERSION" quickjs_version)
  string(STRIP "${quickjs_version}" quickjs_version)
  set(quickjs_sources quickjs.c libregexp.c libunicode.c cutils.c dtoa.c)
  list(TRANSFORM quickjs_sources PREPEND "${QUICKJS_DIR}/")
  if(WIN32)
    list(APPEND quickjs_sources "${QUICKJS_COMPAT}/uwp-compat.c")
  endif()
  add_library(quickjs STATIC ${quickjs_sources})
  set_target_properties(quickjs PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
  target_include_directories(quickjs PUBLIC "${QUICKJS_DIR}")
  target_compile_definitions(quickjs PUBLIC "CONFIG_VERSION=\"${quickjs_version}\"")
  target_compile_options(quickjs PRIVATE -w)
  if(WIN32)
    target_include_directories(quickjs PRIVATE "${QUICKJS_COMPAT}")
    target_compile_options(quickjs PRIVATE -include "${QUICKJS_COMPAT}/uwp-compat.h")
  else()
    target_link_libraries(quickjs PUBLIC m pthread)
  endif()
  target_link_libraries(bench PUBLIC quickjs)
elseif(ENGINE STREQUAL "hermes")
  target_include_directories(bench PRIVATE "${HERMES_ROOT}/include")
  target_link_libraries(bench PUBLIC "${HERMES_ROOT}/lib/hermesvm_a.lib" "${HERMES_ROOT}/lib/jsi.lib")
elseif(ENGINE STREQUAL "jsc")
  # As probes/jsc/CMakeLists.txt: zstd's decoder for Bun's ICU data, and
  # import libraries that resolve some JSC imports from ntdll/KERNELBASE.
  add_library(zstd-decoder STATIC
    ${ZSTD_SOURCE}/lib/common/entropy_common.c ${ZSTD_SOURCE}/lib/common/error_private.c
    ${ZSTD_SOURCE}/lib/common/fse_decompress.c ${ZSTD_SOURCE}/lib/common/xxhash.c
    ${ZSTD_SOURCE}/lib/common/zstd_common.c ${ZSTD_SOURCE}/lib/decompress/huf_decompress.c
    ${ZSTD_SOURCE}/lib/decompress/zstd_ddict.c ${ZSTD_SOURCE}/lib/decompress/zstd_decompress.c
    ${ZSTD_SOURCE}/lib/decompress/zstd_decompress_block.c)
  target_compile_definitions(zstd-decoder PRIVATE ZSTD_DISABLE_ASM ZSTD_NO_INTRINSICS XXH_NAMESPACE=ZSTD_)
  target_include_directories(zstd-decoder PUBLIC ${ZSTD_SOURCE}/lib)
  find_program(LLVM_DLLTOOL llvm-dlltool REQUIRED)
  set(import_libs)
  foreach(def probe kernelbase)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${def}-api.lib"
      COMMAND "${LLVM_DLLTOOL}" -m i386:x86-64 -d "${JSC_PROBE}/${def}.def"
        -l "${CMAKE_CURRENT_BINARY_DIR}/${def}-api.lib"
      DEPENDS "${JSC_PROBE}/${def}.def" VERBATIM)
    list(APPEND import_libs "${CMAKE_CURRENT_BINARY_DIR}/${def}-api.lib")
  endforeach()
  add_custom_target(jsc-import-libs DEPENDS ${import_libs})
  target_sources(bench PRIVATE "${JSC_PROBE}/shims.cpp" "${JSC_PROBE}/aot-tables.cpp" "${JSC_PROBE}/icu.cpp")
  add_dependencies(bench jsc-import-libs)
  target_include_directories(bench PRIVATE "${BUN_WEBKIT}/include")
  target_compile_definitions(bench PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_link_directories(bench PUBLIC "${BUN_WEBKIT}/lib")
  target_link_libraries(bench PUBLIC zstd-decoder ${import_libs}
    JavaScriptCore WTF bmalloc sicuin sicuuc sicudt)
else()
  message(FATAL_ERROR "ENGINE must be quickjs, hermes or jsc")
endif()

add_executable(t3-bench-cli cli.cpp)
target_link_libraries(t3-bench-cli PRIVATE bench)
install(TARGETS t3-bench-cli RUNTIME DESTINATION libexec)

if(BENCH_APP)
  find_package(SDL3 CONFIG REQUIRED)
  add_executable(${BENCH_NAME} WIN32 app.cpp)
  target_compile_definitions(${BENCH_NAME} PRIVATE BENCH_NAME="${BENCH_NAME}" BENCH_RUNS=${BENCH_RUNS})
  target_link_libraries(${BENCH_NAME} PRIVATE bench SDL3::SDL3)
  install(TARGETS ${BENCH_NAME} RUNTIME DESTINATION bin)
endif()
if(WORKLOAD)
  install(FILES "${WORKLOAD}" DESTINATION share/${BENCH_NAME})
endif()
