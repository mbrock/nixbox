# The shared T3 Code engine workload: `import ./probes/t3-bench/workload pkgs`
# is the bundled .js file itself. See README.md for the contract.
pkgs:
let
  # No clear overall license upstream: fetched at build time, never vendored.
  upstream = pkgs.fetchFromGitHub {
    owner = "ThallesP";
    repo = "t3code-360";
    rev = "30427063b9ba3a0222b451f2d164f659f5ea7202";
    hash = "sha256-lOZJSZ28C0CNDWzxiOukTDf2z2w6pWOmItatYpv+5Ig=";
  };
in
pkgs.runCommand "t3-bench-workload.js"
  {
    nativeBuildInputs = [
      pkgs.esbuild
      pkgs.quickjs
    ];
  }
  ''
    sed 's|"UPSTREAM/|"${upstream}/src/|' ${./workload.ts} > workload.ts
    esbuild workload.ts --bundle --format=iife --target=es2019 --platform=neutral \
      --define:EXPECTED="$(cat ${./expected.json})" --legal-comments=none --outfile=workload.js

    # Every build replays the workload once on QuickJS against expected.json.
    cat workload.js ${./check.js} > replay.js
    qjs --script replay.js

    cp workload.js $out
  ''
