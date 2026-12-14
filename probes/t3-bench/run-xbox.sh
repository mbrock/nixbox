#!/usr/bin/env bash
# Builds, deploys and runs the T3 engine benchmarks on the Xbox one at a time,
# and collects each report. Run it under one console lease, from the repo root:
#   export UWP_DEVICE_URL=https://xbox.whale-justice.ts.net
#   nix run .#xbox-lease -- run --ttl 2400 -- probes/t3-bench/run-xbox.sh [VARIANT...]
# VARIANTs (default: all): quickjs quickjs-bytecode hermes hermes-bytecode jsc jsc-nojit
# Output: build-output/t3-bench/<variant>/{report.txt,samples.csv,screen.png,deploy.png}
set -euo pipefail
: "${UWP_DEVICE_URL:?set UWP_DEVICE_URL}"
: "${XBOX_LEASE:?run this inside: nix run .#xbox-lease -- run --ttl 2400 -- $0}"
root=$(git rev-parse --show-toplevel)
cd "$root"
variants=("$@")
[[ $# -gt 0 ]] || variants=(quickjs quickjs-bytecode hermes hermes-bytecode jsc jsc-nojit)
auth=()
[[ -n "${UWP_DEVICE_USER:-}" ]] && auth=(-u "$UWP_DEVICE_USER:${OPENAPPX_DEVICE_PASSWORD:-}")
# The Device Portal wants non-GET requests to echo its CSRF-Token cookie.
jar=$(mktemp)
trap 'rm -f "$jar"' EXIT
portal() { curl -fsS -b "$jar" -c "$jar" "${auth[@]}" -H "X-Xbox-Lease: $XBOX_LEASE" "$@"; }

for v in "${variants[@]}"; do
  out=build-output/t3-bench/$v
  mkdir -p "$out"
  rm -f "$out"/report.txt "$out"/samples.csv
  nix build --accept-flake-config -o "$out/result" ".#t3-bench-$v"
  nix run --accept-flake-config .#deploy -- "$out/result" --screenshot "$out/deploy.png" --crash-dumps

  name=$(portal "$UWP_DEVICE_URL/api/app/packagemanager/packages" | python3 -c '
import json, sys
print(next(p["PackageFullName"] for p in json.load(sys.stdin)["InstalledPackages"]
           if p["PackageFullName"].startswith(sys.argv[1] + "_")))' "Nixbox.t3-bench-$v")
  file() {
    portal "$UWP_DEVICE_URL/api/filesystem/apps/file?knownfolderid=LocalAppData&packagefullname=$name&path=%5C%5CLocalState%5Cnixbox%5Ct3-bench-$v&filename=$1"
  }
  # Three fresh-engine runs; the report ends with COMPLETE.
  for _ in $(seq 120); do
    sleep 5
    if file report.txt >"$out/report.txt" 2>/dev/null && grep -q '^COMPLETE' "$out/report.txt"; then break; fi
  done
  file samples.csv >"$out/samples.csv" || true
  portal "$UWP_DEVICE_URL/ext/screenshot?hdr=false" >"$out/screen.png" || true
  # Stop it, so it does not keep drawing while the next engine is measured.
  portal -X DELETE -H "X-CSRF-Token: $(awk '$6 == "CSRF-Token" { print $7 }' "$jar")" "$UWP_DEVICE_URL/api/taskmanager/app?package=$(printf %s "$name" | base64 -w0)" || true
  echo "== $v ($name)"
  cat "$out/report.txt"
  grep -q '^COMPLETE: 0 failed' "$out/report.txt" || echo "!! $v did not complete cleanly"
done
