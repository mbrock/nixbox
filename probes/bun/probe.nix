# Bun is built outside Nix (see README.md), so the exe comes in as a path:
#   nix build --impure --expr '(import ./probes/bun/probe.nix {
#     xbox = (builtins.getFlake "git+file://'$PWD'").lib.x86_64-linux;
#     bun = /abs/path/to/bun.exe; })'
{ xbox, bun }:
xbox.mkXboxApp {
  pname = "bun-probe";
  version = "0.1.0";
  displayName = "Bun on Xbox";
  description = "Bun built from source, run as a child of an SDL host";
  src = xbox.pkgs.lib.fileset.toSource {
    root = ./.;
    fileset = xbox.pkgs.lib.fileset.unions [
      ./CMakeLists.txt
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
  postInstall = ''
    mkdir -p "$out/share/bun-probe"
    python3 ${./xboxify.py} ${bun} "$out/share/bun-probe/bun.exe" \
      "$out/share/bun-probe/bun-imports.txt"
  '';
  capabilities = [ "codeGeneration" ];
}
