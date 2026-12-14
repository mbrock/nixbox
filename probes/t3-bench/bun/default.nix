# The shared T3 Code workload in Bun on Xbox; see probes/bun/README.md.
# Bun is built outside Nix (probes/bun/build-bun.sh), so its exe comes in as a path:
#   nix build --impure -o build-output/bun-t3 --expr "import ./probes/t3-bench/bun {
#     xbox = (builtins.getFlake \"git+file://$PWD\").lib.x86_64-linux; bun = $bun_exe; }"
{ xbox, bun }:
import ../../bun/probe.nix {
  inherit xbox bun;
  t3Workload = import ../workload xbox.pkgs;
}
