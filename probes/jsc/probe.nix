{ xbox, jit ? true }:
let
  inherit (xbox) pkgs;
  bunWebKit = import ./webkit.nix pkgs;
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
