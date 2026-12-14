{
  description = "Linux tools for building and deploying Xbox UWP examples";
  nixConfig = {
    extra-substituters = [ "https://nix.swa.sh/xbox-cache" ];
    extra-trusted-public-keys = [ "xbox-uwp-1:YMEqS8rfsKIOyXplusBbWtNUuKTNikZqw7X/BtW3ijQ=" ];
  };
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
  inputs.uwp-crossbuild = {
    url = "github:gianlucamazza/uwp-crossbuild/d40e8de6b16d1edc78276c14157bf735d2744d5b";
    flake = false;
  };
  inputs.openappx = {
    url = "github:gianlucamazza/openappx/da05f7f66e2ac9071253aea954088d3159b734fd";
    flake = false;
  };
  inputs.cppwinrt = {
    url = "github:microsoft/cppwinrt/2.0.250303.1";
    flake = false;
  };
  inputs.winmd = {
    url = "github:microsoft/winmd/0f1eae3bfa63fa2ba3c2912cbfe72a01db94cc5a";
    flake = false;
  };
  inputs.nxtui = {
    url = "github:mbrock/nxtui/965e6fc01852ade13fa4c4b520f05cc4e508eff1";
    flake = false;
  };
  outputs =
    inputs:
    let
      lib = inputs.nixpkgs.lib;
      # Linux is the reference host. macOS builds the same packages natively;
      # only the steps that run Windows tools under Wine need Linux.
      systems = [
        "x86_64-linux"
        "aarch64-darwin"
      ];
      forSystem =
        system:
        let
          pkgs = import inputs.nixpkgs {
            inherit system;
            config.allowUnfreePredicate =
              package:
              builtins.elem (inputs.nixpkgs.lib.getName package) [
                "uwp-xwin"
                "uwp-sdk"
                "uwp-msxml6"
              ];
          };
          llvmPackageSet = "llvmPackages_23";
          llvmPackages = pkgs.${llvmPackageSet};
          toolchain = import ./nix/toolchain.nix {
            inherit
              pkgs
              inputs
              pkgsXbox
              llvmPackages
              ;
          };
          xbox = import ./nix/xbox-pkgs.nix {
            inherit
              pkgs
              inputs
              toolchain
              llvmPackageSet
              llvmPackages
              ;
          };
          pkgsXbox = xbox.pkgsXbox;
          app = import ./nix/app {
            inherit
              pkgs
              pkgsXbox
              llvmPackages
              inputs
              ;
            inherit (xbox) xboxCC;
            inherit (toolchain) python tools;
          };
          # The interface a game's flake uses: see templates/game.
          xboxLib = app // {
            inherit pkgs pkgsXbox;
            inherit (xbox) mkPkgsXbox;
            mkReactNativeApp = args: import ./ports/react-native/app.nix (args // { xbox = xboxLib; });
          };
          game = import ./templates/game/game.nix xboxLib;
          hello = import ./example/hello.nix xboxLib;
          sdlgame = import ./templates/sdl/game.nix xboxLib;
          ricochet = import ./games/ricochet/game.nix xboxLib;
          ricochet-native = import ./games/ricochet/native.nix pkgs;
          supertux = import ./ports/supertux/game.nix xboxLib;
          react-native-kitchen-sink = xboxLib.mkReactNativeApp { };
          react-native = import ./templates/react-native/app.nix xboxLib;
          t3code = import ./apps/t3code/app.nix { xbox = xboxLib; };
          t3code-jsc = import ./apps/t3code/app.nix { xbox = xboxLib; runtime = "jsc"; };
          t3Bench = import ./probes/t3-bench { xbox = xboxLib; inherit hermes; };
          t3-bench-workload = t3Bench.workload;
          t3Packages = lib.mapAttrs' (name: package: lib.nameValuePair "t3-bench-${name}" package) {
            inherit (t3Bench) quickjs quickjs-bytecode hermes hermes-bytecode jsc jsc-nojit;
          };
          d3d12caps = import ./probes/d3d12-caps/probe.nix xboxLib;
          swapchain = import ./probes/swapchain/probe.nix xboxLib;
          nxt-network = import ./probes/nxt-network/probe.nix {
            xbox = xboxLib;
            nxtuiSource = inputs.nxtui;
          };
          nxt-websocket = import ./probes/nxt-network/probe.nix {
            xbox = xboxLib;
            nxtuiSource = inputs.nxtui;
            websocket = true;
          };
          nxt-chat = import ./apps/nxt-chat/app.nix {
            xbox = xboxLib;
            nxtuiSource = inputs.nxtui;
          };
          ssh-probe = import ./probes/ssh/probe.nix { xbox = xboxLib; };
          ghostty-vt-probe = import ./probes/ghostty-vt/probe.nix { xbox = xboxLib; };
          sbcl-platform-probe = import ./probes/sbcl-platform/probe.nix { xbox = xboxLib; };
          sbcl-platform-control = import ./probes/sbcl-platform/probe.nix {
            xbox = xboxLib;
            codeGeneration = false;
          };
          hermes = import ./probes/hermes/hermes.nix { inherit pkgs pkgsXbox; };
          hermes-probe = import ./probes/hermes/probe.nix {
            xbox = xboxLib;
            inherit hermes;
          };
          jsc-probe = import ./probes/jsc/probe.nix { xbox = xboxLib; };
          jsc-probe-nojit = import ./probes/jsc/probe.nix {
            xbox = xboxLib;
            jit = false;
          };
          sbcl-runtime = import ./nix/experiments/sbcl-cross.nix { inherit pkgs pkgsXbox; };
          sbcl-probe = import ./probes/sbcl/probe.nix {
            xbox = xboxLib;
            sbcl = sbcl-runtime;
          };
          # Wine runs midlrt for the XAML sample and MSBuild for the .vcxproj
          # route. Nixpkgs has no Wine for Apple silicon.
          hasWine = pkgs.stdenv.hostPlatform.isLinux;
          withWine = lib.optionalAttrs hasWine;
          wineTools = [
            "toolchain"
            "uwp-crossbuild"
            "cache-roots"
          ];
        in
        {
          packages =
            (if hasWine then toolchain.packages else removeAttrs toolchain.packages wineTools)
            // t3Packages
            // withWine {
              inherit hello sbcl-runtime sbcl-probe;
              hello-vcxproj = toolchain.hello;
            }
            // {
              default = if hasWine then hello else game;
              inherit
                game
                sdlgame
                ricochet
                ricochet-native
                supertux
                react-native
                react-native-kitchen-sink
                t3code
                t3code-jsc
                t3-bench-workload
                d3d12caps
                swapchain
                nxt-network
                nxt-websocket
                nxt-chat
                ssh-probe
                ghostty-vt-probe
                sbcl-platform-probe
                sbcl-platform-control
                hermes-probe
                jsc-probe
                jsc-probe-nojit
                ;
              hermes-compilers = hermes.host;
              hermes-xbox = hermes.vm;
              zlib-xbox = pkgsXbox.zlib;
              hello-xbox = pkgsXbox.hello;
              luau-xbox = pkgsXbox.luau;
              sdl3-xbox = pkgsXbox.SDL3;
              box2d-xbox = pkgsXbox.box2d;
              imgui-xbox = pkgsXbox.imgui;
              sdl3-image-xbox = pkgsXbox.SDL3_image;
              sdl3-ttf-xbox = pkgsXbox.SDL3_ttf;
              harfbuzz-xbox = pkgsXbox.harfbuzz;
              nxtrt-iocp-xbox = pkgsXbox.nxtrt-iocp;
              nxtui-sdl-xbox = pkgsXbox.nxtui-sdl;
              libssh2-xbox = pkgsXbox.libssh2;
              ghostty-vt-xbox = pkgsXbox.ghostty-vt;
              xbox-cxx-headers = xbox.cxxHeaders;
              xbox-cc = xbox.xboxCC;
            };
          legacyPackages = { inherit pkgsXbox; };
          lib = xboxLib;
          apps = {
            deploy = {
              type = "app";
              program = pkgs.lib.getExe app.deployTool;
            };
            # xbox-lease status|acquire|release|run: share the console.
            xbox-lease = {
              type = "app";
              program = pkgs.lib.getExe app.leaseTool;
            };
            deploy-game = app.mkDeploy game;
            deploy-sdlgame = app.mkDeploy sdlgame;
            deploy-ricochet = app.mkDeploy ricochet;
            deploy-supertux = app.mkDeploy supertux;
            deploy-react-native = app.mkDeploy react-native;
            deploy-react-native-kitchen-sink = app.mkDeploy react-native-kitchen-sink;
            deploy-t3code = app.mkDeploy t3code;
            deploy-t3code-jsc = app.mkDeploy t3code-jsc;
            deploy-d3d12caps = app.mkDeploy d3d12caps;
            deploy-swapchain = app.mkDeploy swapchain;
            deploy-nxt-network = app.mkDeploy nxt-network;
            deploy-nxt-websocket = app.mkDeploy nxt-websocket;
            deploy-nxt-chat = app.mkDeploy nxt-chat;
            deploy-ssh-probe = app.mkDeploy ssh-probe;
            deploy-ghostty-vt-probe = app.mkDeploy ghostty-vt-probe;
            deploy-sbcl-platform-probe = app.mkDeploy sbcl-platform-probe;
            deploy-sbcl-platform-control = app.mkDeploy sbcl-platform-control;
            deploy-hermes-probe = app.mkDeploy hermes-probe;
            deploy-jsc-probe = app.mkDeploy jsc-probe;
            deploy-jsc-probe-nojit = app.mkDeploy jsc-probe-nojit;
          }
          // lib.mapAttrs' (name: package: lib.nameValuePair "deploy-${name}" (app.mkDeploy package)) t3Packages
          // withWine {
            deploy-hello = app.mkDeploy hello;
            deploy-sbcl-probe = app.mkDeploy sbcl-probe;
          };
          checks = {
            xbox-compiler = import ./nix/check-compiler.nix {
              inherit pkgs llvmPackages;
              compiler = xbox.xboxCC;
            };
            inherit
              game
              sdlgame
              ricochet
              ricochet-native
              supertux
              react-native
              react-native-kitchen-sink
              t3code
              t3code-jsc
              t3-bench-workload
              nxt-network
              nxt-websocket
              nxt-chat
              ssh-probe
              ghostty-vt-probe
              sbcl-platform-probe
              sbcl-platform-control
              ;
            zlib-xbox = pkgsXbox.zlib;
            hello-xbox = pkgsXbox.hello;
            luau-xbox = pkgsXbox.luau;
            nxtrt-iocp-xbox = pkgsXbox.nxtrt-iocp;
            nxtui-sdl-consumer = import ./nix/check-nxtui-sdl.nix { xbox = xboxLib; };
            libssh2-consumer = import ./nix/check-libssh2.nix { xbox = xboxLib; };
            ghostty-vt-consumer = pkgsXbox.callPackage ./nix/check-ghostty-vt.nix {
              inherit llvmPackages;
              wine = if hasWine then pkgs.wineWow64Packages.stable else null;
            };
          }
          // withWine {
            inherit hello sbcl-runtime sbcl-probe;
            hello-vcxproj = toolchain.hello;
            t3-bench-linux = t3Bench.linux-check;
            react-native-jsc-linux = import ./ports/react-native/jsc/test { xbox = xboxLib; };
            ghostty-vt-native = pkgs.callPackage ./nix/check-ghostty-vt.nix {
              ghostty-vt = pkgs.callPackage ./nix/ghostty-vt.nix { };
              inherit llvmPackages;
            };
          };
          devShells = {
            game = game.devShell;
            sdlgame = sdlgame.devShell;
            ricochet = ricochet.devShell;
            supertux = supertux.devShell;
            d3d12caps = d3d12caps.devShell;
            swapchain = swapchain.devShell;
            nxt-network = nxt-network.devShell;
            nxt-websocket = nxt-websocket.devShell;
            nxt-chat = nxt-chat.devShell;
            ssh-probe = ssh-probe.devShell;
            ghostty-vt-probe = ghostty-vt-probe.devShell;
            sbcl-platform-probe = sbcl-platform-probe.devShell;
            hermes-probe = hermes-probe.devShell;
          }
          // withWine {
            hello = hello.devShell;
            sbcl-probe = sbcl-probe.devShell;
            default = pkgs.mkShell {
              packages = [
                toolchain.tools
                pkgs.git
                pkgs.openssl
              ];
              inherit (toolchain) UWP_XWIN_ROOT UWP_SDK_ROOT UWP_CPPWINRT_EXE;
              WINEARCH = "wow64";
              WINEDEBUG = "-all";
              WINEDLLOVERRIDES = "mscoree,mshtml=;msxml6=n,b";
              shellHook = ''
                export WINEPREFIX="''${WINEPREFIX:-''${XDG_CACHE_HOME:-$HOME/.cache}/xbox-uwp/wine}"
              '';
            };
          };
        };
      outputs = lib.genAttrs systems forSystem;
      # The flake's output names, each keyed by system.
      perSystem = name: lib.mapAttrs (_: outputs: outputs.${name}) outputs;
    in
    {
      packages = perSystem "packages";
      legacyPackages = perSystem "legacyPackages";
      lib = perSystem "lib";
      apps = perSystem "apps";
      checks = perSystem "checks";
      devShells = perSystem "devShells";
      templates.game = {
        path = ./templates/game;
        description = "A Direct3D 12 game for Xbox, built with Meson";
      };
      templates.sdl = {
        path = ./templates/sdl;
        description = "An SDL3 game for Xbox, built with Meson";
      };
      templates.react-native = {
        path = ./templates/react-native;
        description = "A controller-driven React Native app for Xbox, with TypeScript and QuickJS";
      };
    };
}
