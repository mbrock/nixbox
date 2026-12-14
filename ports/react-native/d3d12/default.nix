# Direct3D 12 backend for upstream's native/gpu/gpu.h. `xbox` is the
# nixbox.lib.<system> interface; pass the app's `upstream` fetch to share it.
{
  xbox,
  upstream ? xbox.pkgs.fetchFromGitHub {
    # No clear overall license upstream: fetched at build time, never vendored.
    owner = "ThallesP";
    repo = "react-native-xbox-360";
    rev = "e8a81d1c99a56f73d69c41aea3801d10c0083f29";
    hash = "sha256-f6X1JUA1kfCR3NF95siEuDRDOtsszpn4PEdtFY2gKUI=";
  },
}:
let
  inherit (xbox) pkgs pkgsXbox;
  inherit (pkgs) lib;
in
rec {
  inherit upstream;

  # Sources the app compiles: gpu-d3d12.cpp, with -I to this directory and
  # to upstream's native/gpu, links -ld3d12 -ldxgi, and puts `shaders` in
  # buildInputs. Upstream's gpu.c, gpu-setup.c, gpu-display.c and
  # xenos-shader.c are Xbox 360 only and stay out of the build.
  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./gpu-d3d12.cpp
      ./gpu-d3d12.h
      ./gpu-d3d12.hlsl
    ];
  };

  shaders = xbox.compileShaders {
    name = "rnx-d3d12-shaders";
    src = ./gpu-d3d12.hlsl;
    entries = [
      { name = "rnxD3d12VertexShader"; entry = "vertexMain"; profile = "vs_6_0"; }
      { name = "rnxD3d12AlphaPixelShader"; entry = "alphaPixelMain"; profile = "ps_6_0"; }
      { name = "rnxD3d12RgbaPixelShader"; entry = "rgbaPixelMain"; profile = "ps_6_0"; }
    ];
  };

  # The same scenes, animated in a CoreWindow on the console:
  # nix run .#deploy-rnx-d3d12-demo with the flake wiring in README.md.
  demo = xbox.mkXboxApp {
    pname = "rnx-d3d12-demo";
    version = "0.1.0";
    displayName = "React Native D3D12 backend test";
    capabilities = [ ];
    src = lib.fileset.toSource {
      root = ./.;
      fileset = lib.fileset.unions [
        ./gpu-d3d12.cpp
        ./gpu-d3d12.h
        ./test/scenes.c
        ./test/console.cpp
      ];
    };
    buildInputs = [ shaders ];
    dontConfigure = true;
    buildPhase = ''
      gpu=${upstream}/native/gpu
      $CXX -O2 -std=c++20 -Wall -Werror -I$gpu -I. -c gpu-d3d12.cpp test/console.cpp
      $CC -O2 -std=c11 -DRNX_TEST_CONSOLE -I$gpu -I. -c test/scenes.c
      $CXX gpu-d3d12.o console.o scenes.o -ld3d12 -ldxgi -Wl,/subsystem:windows -o rnx-d3d12-demo.exe
    '';
    installPhase = ''
      install -Dm755 rnx-d3d12-demo.exe $out/bin/rnx-d3d12-demo.exe
    '';
  };

  # `check` renders test/scenes.c with upstream's software reference,
  # gpu-host.c, and with this backend under Wine's Direct3D 12 on Mesa's
  # software Vulkan driver, then compares the frames pixel by pixel.
  testPrograms = pkgsXbox.stdenv.mkDerivation {
    name = "rnx-d3d12-test-programs";
    src = lib.fileset.toSource {
      root = ./.;
      fileset = lib.fileset.unions [
        ./gpu-d3d12.cpp
        ./gpu-d3d12.h
        ./test/scenes.c
      ];
    };
    depsBuildBuild = [ pkgsXbox.buildPackages.stdenv.cc ];
    buildInputs = [ shaders ];
    strictDeps = true;
    dontConfigure = true;
    buildPhase = ''
      gpu=${upstream}/native/gpu
      $CC_FOR_BUILD -O2 -std=c11 -D_GNU_SOURCE -I$gpu test/scenes.c $gpu/gpu-host.c -lm -o scenes-host
      $CXX -O2 -std=c++20 -Wall -Werror -I$gpu -I. -c gpu-d3d12.cpp -o gpu-d3d12.o
      $CC -O2 -std=c11 -DRNX_TEST_D3D12 -I$gpu -I. -c test/scenes.c -o scenes.o
      $CXX scenes.o gpu-d3d12.o -ld3d12 -ldxgi -o scenes-d3d12.exe
    '';
    installPhase = ''
      mkdir -p $out/bin
      cp scenes-host scenes-d3d12.exe $out/bin/
    '';
  };

  check =
    pkgs.runCommand "rnx-d3d12-check"
      {
        nativeBuildInputs = [
          pkgs.wineWow64Packages.stable
          pkgs.python3
        ];
      }
      ''
        mkdir -p $out/host $out/d3d12
        (cd $out/host && ${testPrograms}/bin/scenes-host)
        export HOME=$TMPDIR WINEPREFIX=$TMPDIR/wine WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
        export VK_ICD_FILENAMES=${pkgs.mesa}/share/vulkan/icd.d/lvp_icd.x86_64.json
        export LD_LIBRARY_PATH=${pkgs.vulkan-loader}/lib
        # DXGI's factory needs wined3d; its Vulkan renderer runs without a display.
        export WINE_D3D_CONFIG=renderer=vulkan
        (cd $out/d3d12 && wine ${testPrograms}/bin/scenes-d3d12.exe) | tee $out/d3d12/output.txt
        grep -q 'cpu framebuffer present: exact' $out/d3d12/output.txt
        python3 ${./test/compare.py} $out/host $out/d3d12 1 2 3 | tee $out/comparison.txt
      '';
}
