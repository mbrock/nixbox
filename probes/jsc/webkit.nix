# Bun's prebuilt Windows x64 WebKit, at the commit Bun pins
# (scripts/build/deps/webkit.ts) with the sha256 from its webkit.sha256. Only
# the headers and the six static libraries are kept. Shared by the probe, the
# library (library.nix) and probes/t3-bench, so all three link the same build.
pkgs:
let
  webkitVersion = "a0970ba02af34aa7d1e89ccc7ec1ffa95b700d79";
in
pkgs.runCommand "bun-webkit-windows-amd64-${builtins.substring 0 8 webkitVersion}"
  {
    src = pkgs.fetchurl {
      url = "https://github.com/oven-sh/WebKit/releases/download/autobuild-${webkitVersion}/bun-webkit-windows-amd64.tar.gz";
      sha256 = "b57b51be5b7eac931b6608ff6dafb1fdd6b5fc0a8a5bfe53376d8382099b4386";
    };
    passthru.version = webkitVersion;
  }
  ''
    mkdir -p "$out/lib"
    tar -xzf "$src" -C "$out" --strip-components=1 bun-webkit/include
    tar -xzf "$src" -C "$out/lib" --strip-components=2 \
      bun-webkit/lib/JavaScriptCore.lib bun-webkit/lib/WTF.lib bun-webkit/lib/bmalloc.lib \
      bun-webkit/lib/sicudt.lib bun-webkit/lib/sicuin.lib bun-webkit/lib/sicuuc.lib
  ''
