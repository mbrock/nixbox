{ xbox, jit ? true }:
let
  inherit (xbox) pkgs;
  # The WebKit commit Bun pins (scripts/build/deps/webkit.ts) and the sha256
  # from its webkit.sha256. Only the static libraries and headers are kept.
  webkitVersion = "a0970ba02af34aa7d1e89ccc7ec1ffa95b700d79";
  bunWebKit = pkgs.runCommand "bun-webkit-windows-amd64-${builtins.substring 0 8 webkitVersion}"
    {
      src = pkgs.fetchurl {
        url = "https://github.com/oven-sh/WebKit/releases/download/autobuild-${webkitVersion}/bun-webkit-windows-amd64.tar.gz";
        sha256 = "b57b51be5b7eac931b6608ff6dafb1fdd6b5fc0a8a5bfe53376d8382099b4386";
      };
    }
    ''
      mkdir -p "$out/lib"
      tar -xzf "$src" -C "$out" --strip-components=1 bun-webkit/include
      tar -xzf "$src" -C "$out/lib" --strip-components=2 \
        bun-webkit/lib/JavaScriptCore.lib bun-webkit/lib/WTF.lib bun-webkit/lib/bmalloc.lib \
        bun-webkit/lib/sicudt.lib bun-webkit/lib/sicuin.lib bun-webkit/lib/sicuuc.lib
    '';
in
xbox.mkXboxApp {
  pname = "jsc-probe";
  version = "0.1.0";
  identity = if jit then "Nixbox.jsc-probe" else "Nixbox.jsc-probe-nojit";
  displayName = if jit then "JavaScriptCore probe" else "JavaScriptCore probe (no JIT)";
  description = "Bun's prebuilt JavaScriptCore: evaluation, native callbacks, GC and JIT";
  src = pkgs.lib.fileset.toSource {
    root = ./.;
    fileset = pkgs.lib.fileset.unions [
      ./CMakeLists.txt
      ./main.cpp
      ./probe.cpp
      ./shims.cpp
      ./aot-tables.cpp
      ./icu.cpp
      ./probe.def
      ./kernelbase.def
    ];
  };
  nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.llvmPackages.llvm ];
  buildInputs = [ xbox.pkgsXbox.SDL3 ];
  cmakeFlags = [
    "-DBUN_WEBKIT=${bunWebKit}"
    "-DZSTD_SOURCE=${pkgs.zstd.src}"
    "-DPROBE_JIT=${if jit then "1" else "0"}"
  ];
  # Both variants may generate code; only JSC's useJIT option differs.
  capabilities = [ "codeGeneration" ];
}
