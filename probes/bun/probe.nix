# Bun is built outside Nix (see README.md), so the exe comes in as a path:
#   nix build --impure --expr '(import ./probes/bun/probe.nix {
#     xbox = (builtins.getFlake "git+file://'$PWD'").lib.x86_64-linux;
#     bun = /abs/path/to/bun.exe; })'
# ipc = true builds the separate IPC probe (ipc.c, ipc.js) under its own identity.
{ xbox, bun, ipc ? false }:
let
  pname = if ipc then "bun-ipc" else "bun-probe";
in
xbox.mkXboxApp {
  inherit pname;
  version = "0.1.0";
  displayName = if ipc then "Bun IPC on Xbox" else "Bun on Xbox";
  description =
    if ipc then "A persistent Bun child driving an SDL view over pipes"
    else "Bun built from source, run as a child of an SDL host";
  src = xbox.pkgs.lib.fileset.toSource {
    root = ./.;
    fileset = xbox.pkgs.lib.fileset.unions [
      ./CMakeLists.txt
      ./ipc.c
      ./main.cpp
      ./probe.c
      ./probe.def
      ./probe.h
    ];
  };
  nativeBuildInputs = [
    xbox.pkgs.cmake
    xbox.pkgs.ninja
    xbox.pkgs.llvmPackages.llvm
    xbox.pkgs.python3
  ];
  buildInputs = [ xbox.pkgsXbox.SDL3 ];
  cmakeFlags = [
    "-DPROBE_NAME=${pname}"
    "-DPROBE_IPC=${if ipc then "1" else "0"}"
  ];
  postInstall = ''
    mkdir -p "$out/share/${pname}"
    python3 ${./xboxify.py} ${bun} "$out/share/${pname}/bun.exe" \
      "$out/share/${pname}/bun-imports.txt"
    cp ${./ipc.js} "$out/share/${pname}/ipc.js"
  '';
  capabilities = [ "codeGeneration" ];
}
