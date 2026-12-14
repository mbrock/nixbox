{ xbox }:
let
  inherit (xbox) pkgs;
  signal = (import ../../../../templates/react-native/app.nix xbox).app;
  t3 = (import ../../../../apps/t3code/app.nix { inherit xbox; runtime = "jsc"; }).app;
in
pkgs.stdenv.mkDerivation {
  name = "react-native-jsc-linux-check";
  inherit (signal.upstream) src;
  nativeBuildInputs = [ pkgs.pkg-config pkgs.python3 ];
  buildInputs = [ pkgs.webkitgtk_4_1 ];
  postPatch = ''
    bash ${../prepare-runtime.sh}
  '';
  dontConfigure = true;
  # Upstream tests/host/build-app-host.sh, with the adapter instead of QuickJS.
  buildPhase = ''
    jsc=${../.}
    $CC -O1 -D_GNU_SOURCE -I"$jsc" -Inative/js \
      -Inative/gpu -Inative/ui -Inative/text -Inative/vendor/yoga -Inative/vendor/stb \
      -c native/js/js-runtime.c native/js/js-prelude.S \
      native/vendor/yoga/{Yoga,YGEnums,YGNodeList}.c \
      native/text/{text,text-atlas,text-font,stb-truetype}.c \
      native/ui/{view,layout,render,shapes,events,images,focus,ui,keyboard-host}.c \
      native/ui/{ui-binding,ui-commands,ui-lock-host}.c native/gpu/gpu-host.c tests/host/app-host.c
    $CXX -std=c++17 -O1 $(pkg-config --cflags javascriptcoregtk-4.1) -c "$jsc/adapter.cpp"
    libs="$(pkg-config --libs javascriptcoregtk-4.1) -lm -pthread -Wl,-z,noexecstack"
    $CXX *.o $libs -o app-host
    $CC -O1 -I"$jsc" -Inative/js -c "$jsc/test/bindings.c"
    $CXX bindings.o adapter.o js-runtime.o js-prelude.o $libs -o bindings
  '';
  doCheck = true;
  checkPhase = ''
    ./bindings
    python3 ${./check.py} ${signal.bundle}/index.bundle.js ${t3.bundle}/index.bundle.js
  '';
  installPhase = ''
    mkdir $out
    cp *.ppm $out/
  '';
}
