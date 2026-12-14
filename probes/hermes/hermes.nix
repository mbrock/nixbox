# Hermes, the JavaScript engine React Native ships, built twice from one
# pinned source: Linux compilers that write bytecode ahead of time, and a
# static Xbox VM that runs it. Both come from the same commit, so the
# bytecode version matches by construction.
{ pkgs, pkgsXbox }:
let
  version = "260318099.0.9";
  src = pkgs.fetchFromGitHub {
    owner = "facebook";
    repo = "hermes";
    # Tag hermes-v260318099.0.9, the hermes-compiler that react-native 0.89 uses.
    rev = "68272abc6b3079246c1972be443f595be07dde08";
    hash = "sha256-PbKWQ6P6WQKAyq0Ofe6Qi5VGGMM9ePNTWoE7KTdlDAs=";
  };
  commonFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DHERMES_ENABLE_TEST_SUITE=OFF"
    "-DHERMES_UNICODE_LITE=ON"
    "-DHERMES_ALLOW_BOOST_CONTEXT=0"
    "-DHERMES_ENABLE_DEBUGGER=OFF"
  ];

  # hermesc writes .hbc for the console; shermes compiles the VM's internal
  # JavaScript to C during the cross build.
  host = pkgs.stdenv.mkDerivation {
    pname = "hermes-compilers";
    inherit version src;
    nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.python3 ];
    cmakeFlags = commonFlags;
    buildPhase = ''
      runHook preBuild
      cmake --build . -j "$NIX_BUILD_CORES" --target hermesc shermes hermes
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      mkdir -p "$out/bin" "$out/lib/cmake"
      cp bin/hermesc bin/shermes bin/hermes "$out/bin/"
      cat > "$out/lib/cmake/ImportHostCompilers.cmake" <<EOF
      foreach(tool hermesc shermes)
        if(NOT TARGET imported-\''${tool})
          add_executable(imported-\''${tool} IMPORTED)
          set_property(TARGET imported-\''${tool} PROPERTY IMPORTED_LOCATION $out/bin/\''${tool})
        endif()
      endforeach()
      EOF
      runHook postInstall
    '';
  };
  # The VM and JSI as static libraries for the app container, on the static
  # CRT. The full VM keeps the source compiler, so the console can evaluate
  # JavaScript text as well as load bytecode.
  vm = pkgsXbox.stdenv.mkDerivation {
    pname = "hermes-xbox";
    inherit version src;
    nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.python3 ];
    # Hermes adds -Werror=undef for GCC-compatible compilers; LLVM's headers
    # test __GNUC__, which Clang does not define for the MSVC target.
    # Like Microsoft's UWP hermes.dll, compile against the desktop API
    # partition: LLVM support and the VM call a few desktop-only Win32
    # functions. MSVC's CMake defaults supply _WINDOWS; Clang's do not.
    env.NIX_CFLAGS_COMPILE = "-UWINAPI_FAMILY -DWINAPI_FAMILY=WINAPI_FAMILY_DESKTOP_APP -D_WINDOWS -D_CRT_RAND_S";
    # The wrapper's SDK -isystem directories precede Clang's resource
    # headers, so <emmintrin.h> would be MSVC's, whose SSE intrinsics are
    # extern functions Clang does not provide. -I searches before -isystem,
    # but Clang ignores -I for a known system directory, so use a copy.
    preConfigure = ''
      cp -r "$($CXX -print-resource-dir)/include" "$TMPDIR/clang-include"
      export NIX_CFLAGS_COMPILE="-I$TMPDIR/clang-include $NIX_CFLAGS_COMPILE"
    '';
    postPatch = ''
      substituteInPlace cmake/modules/Hermes.cmake --replace-fail ' -Werror=undef' ""
      # GCC's x86intrin.h clashes with the MSVC intrin.h already included;
      # only the disabled opcode profiler needs it.
      substituteInPlace include/hermes/VM/Profiler.h \
        --replace-fail '#if defined(__i386__) || defined(__x86_64__)' \
                       '#if (defined(__i386__) || defined(__x86_64__)) && !defined(_MSC_VER)'
    '';
    cmakeFlags = commonFlags ++ [
      "-DHERMES_ENABLE_TOOLS=OFF"
      "-DIMPORT_HOST_COMPILERS=${host}/lib/cmake/ImportHostCompilers.cmake"
    ];
    buildPhase = ''
      runHook preBuild
      cmake --build . -j "$NIX_BUILD_CORES" --target hermesvm_a jsi
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      mkdir -p "$out/lib" "$out/include"
      find . -name 'hermesvm_a.lib' -exec cp {} "$out/lib/" \;
      find . -name 'jsi.lib' -exec cp {} "$out/lib/" \;
      cp -r ../API/hermes "$out/include/hermes"
      cp -r ../API/jsi/jsi "$out/include/jsi"
      cp -r ../public/hermes/Public "$out/include/hermes/Public"
      cp ../LICENSE "$out/LICENSE"
      runHook postInstall
    '';
    doCheck = false;
  };
in
{
  inherit host vm;
}
