# Bun is built outside Nix (see README.md), so the exe comes in as a path:
#   nix build --impure --expr '(import ./probes/bun/probe.nix {
#     xbox = (builtins.getFlake "git+file://'$PWD'").lib.x86_64-linux;
#     bun = /abs/path/to/bun.exe; })'
# ipc = true builds the separate IPC probe (ipc.c, ipc.js) under its own identity;
# t3Workload = the shared T3 Code bundle builds the T3 benchmark (t3.c, t3-driver.js).
{ xbox, bun, ipc ? false, t3Workload ? null }:
let
  t3 = t3Workload != null;
  pname = if t3 then "bun-t3" else if ipc then "bun-ipc" else "bun-probe";
in
xbox.mkXboxApp {
  inherit pname;
  version = "0.1.0";
  displayName = if t3 then "Bun T3 benchmark" else if ipc then "Bun IPC on Xbox" else "Bun on Xbox";
  description =
    if t3 then "The shared T3 Code workload in a Bun child process"
    else if ipc then "A persistent Bun child driving an SDL view over pipes"
    else "Bun built from source, run as a child of an SDL host";
  src = xbox.pkgs.lib.fileset.toSource {
    root = ./.;
    fileset = xbox.pkgs.lib.fileset.unions [
      ./CMakeLists.txt
      ./child.h
      ./ipc.c
      ./main.cpp
      ./probe.c
      ./probe.def
      ./probe.h
      ./t3.c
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
    "-DPROBE_T3=${if t3 then "1" else "0"}"
  ];
  postInstall = ''
    mkdir -p "$out/share/${pname}"
    python3 ${./xboxify.py} ${bun} "$out/share/${pname}/bun.exe" \
      "$out/share/${pname}/bun-imports.txt"
    cp ${./ipc.js} "$out/share/${pname}/ipc.js"
  '' + xbox.pkgs.lib.optionalString t3 ''
    cp ${./t3-driver.js} "$out/share/${pname}/t3-driver.js"
    cp ${t3Workload} "$out/share/${pname}/t3-workload.js"
  '';
  capabilities = [ "codeGeneration" ];
}
