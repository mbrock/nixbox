cmake_minimum_required(VERSION 3.20)
project(jsc_probe LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
find_package(SDL3 CONFIG REQUIRED)
set(BUN_WEBKIT "" CACHE PATH "Unpacked bun-webkit-windows-amd64 archive")
set(ZSTD_SOURCE "" CACHE PATH "zstd source tree, for the ICU data hook")
set(PROBE_JIT 1 CACHE STRING "0 sets JSC_useJIT=false")
# Decoder only, portable C: Bun's ICU items are zstd frames.
add_library(zstd-decoder STATIC
  ${ZSTD_SOURCE}/lib/common/entropy_common.c ${ZSTD_SOURCE}/lib/common/error_private.c
  ${ZSTD_SOURCE}/lib/common/fse_decompress.c ${ZSTD_SOURCE}/lib/common/xxhash.c
  ${ZSTD_SOURCE}/lib/common/zstd_common.c ${ZSTD_SOURCE}/lib/decompress/huf_decompress.c
  ${ZSTD_SOURCE}/lib/decompress/zstd_ddict.c ${ZSTD_SOURCE}/lib/decompress/zstd_decompress.c
  ${ZSTD_SOURCE}/lib/decompress/zstd_decompress_block.c)
target_compile_definitions(zstd-decoder PRIVATE ZSTD_DISABLE_ASM ZSTD_NO_INTRINSICS XXH_NAMESPACE=ZSTD_)
target_include_directories(zstd-decoder PUBLIC ${ZSTD_SOURCE}/lib)
# Import libraries that resolve selected JSC imports from ntdll/KERNELBASE
# ahead of WindowsApp.lib; the .def files say why.
find_program(LLVM_DLLTOOL llvm-dlltool REQUIRED)
set(import_libs)
foreach(def probe kernelbase)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${def}-api.lib"
    COMMAND "${LLVM_DLLTOOL}" -m i386:x86-64 -d "${CMAKE_CURRENT_SOURCE_DIR}/${def}.def"
      -l "${CMAKE_CURRENT_BINARY_DIR}/${def}-api.lib"
    DEPENDS ${def}.def VERBATIM)
  list(APPEND import_libs "${CMAKE_CURRENT_BINARY_DIR}/${def}-api.lib")
endforeach()
add_executable(jsc-probe WIN32 main.cpp probe.cpp shims.cpp aot-tables.cpp icu.cpp ${import_libs})
target_include_directories(jsc-probe PRIVATE "${BUN_WEBKIT}/include")
target_compile_definitions(jsc-probe PRIVATE PROBE_JIT=${PROBE_JIT} _CRT_SECURE_NO_WARNINGS)
target_link_directories(jsc-probe PRIVATE "${BUN_WEBKIT}/lib")
target_link_libraries(jsc-probe PRIVATE SDL3::SDL3 zstd-decoder ${import_libs}
  JavaScriptCore WTF bmalloc sicuin sicuuc sicudt)
install(TARGETS jsc-probe RUNTIME DESTINATION bin)
