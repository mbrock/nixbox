# library.nix as an app consumes it: a Meson project that knows only
# dependency('javascriptcore'), packaged by mkXboxApp (which audits its
# imports). `wine` runs it on Linux with and without the JIT, against the
# shared T3 workload, and fails on any failed check.
#   nix build --impure --expr '(import ./probes/jsc/library-check.nix {
#     xbox = (builtins.getFlake "git+file://'$PWD'").lib.x86_64-linux; }).wine'
{ xbox }:
let
  inherit (xbox) pkgs;
  library = import ./library.nix { inherit xbox; };
  workload = import ../t3-bench/workload pkgs;
  package = xbox.mkXboxApp {
    pname = "jsc-library-check";
    version = "0.1.0";
    src = ./library-check;
    nativeBuildInputs = [
      pkgs.meson
      pkgs.ninja
      xbox.pkgsXbox.buildPackages.pkg-config
    ];
    buildInputs = [ library ];
    capabilities = [ "codeGeneration" ];
  };
in
package
// {
  inherit library;
  wine =
    pkgs.runCommand "jsc-library-check-wine" { nativeBuildInputs = [ pkgs.wineWow64Packages.stable ]; }
      ''
        export WINEPREFIX=$TMPDIR/wine WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=" HOME=$TMPDIR
        mkdir -p $out $WINEPREFIX
        exe=${package.app}/bin/jsc-library-check.exe
        wine $exe "" 'Z:${workload}' | tee $out/jit.txt
        wine $exe "useJIT=false" 'Z:${workload}' | tee $out/nojit.txt
        grep -q '^COMPLETE: 0 failed' $out/jit.txt
        grep -q '^COMPLETE: 0 failed' $out/nojit.txt
      '';
}
