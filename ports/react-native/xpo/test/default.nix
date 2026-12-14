# A standalone Xbox app that checks the Xpo modules through upstream's own
# xpo-* JavaScript packages (at the commit upstream.nix pins), in upstream's
# QuickJS runtime. `xbox` is nixbox.lib.<system>.
{ xbox }:
let
  upstream = import ../../upstream.nix xbox.pkgs;
  bundle = xbox.pkgs.runCommand "xpo-checks-bundle" { nativeBuildInputs = [ xbox.pkgs.bun ]; } ''
    export HOME=$TMPDIR
    mkdir -p work/node_modules && cd work
    for package in xpo-storage xpo-audio xpo-device xpo-haptics; do
      ln -s ${upstream.src}/packages/$package node_modules/$package
    done
    cp ${./checks.ts} checks.ts
    bun build checks.ts --format=iife --target=browser --outfile=$out/checks.bundle.js
  '';
in
xbox.mkXboxApp {
  pname = "xpo-test";
  version = "0.1.0.0";
  displayName = "Xpo modules";
  inherit (upstream) src;
  postPatch = ''
    mkdir nixbox
    cp -r ${../../compat} nixbox/compat
    cp -r ${./..} nixbox/xpo
    cp -r ${./.} nixbox/xpo-test
    cp ${../../js-prelude.c} nixbox/js-prelude.c
    cp ${./meson.build} meson.build
    chmod -R u+w nixbox meson.build
    substituteInPlace native/js/js-runtime.c \
      --replace-fail 'extern const char js_prelude_source_end[];' 'extern const size_t js_prelude_source_length;' \
      --replace-fail 'js_prelude_source_end - js_prelude_source' 'js_prelude_source_length'
    substituteInPlace native/vendor/quickjs/quickjs.h \
      --replace-fail '#if defined(__SIZEOF_INT128__) && (INTPTR_MAX >= INT64_MAX)' \
        '#if defined(__SIZEOF_INT128__) && (INTPTR_MAX >= INT64_MAX) && !defined(_WIN32)'
    substituteInPlace native/vendor/quickjs/quickjs.c \
      --replace-fail 'JSClosureTypeEnum closure_type : 3;' 'uint8_t closure_type : 3; /* JSClosureTypeEnum */'
  '';
  nativeBuildInputs = [
    xbox.pkgs.meson
    xbox.pkgs.ninja
    xbox.pkgsXbox.buildPackages.pkg-config
  ];
  buildInputs = [ xbox.pkgsXbox.SDL3 ];
  mesonFlags = [ "-Ddebug=true" ];
  dontStrip = true;
  # Gamertags would need the uap:userAccountInformation capability, which
  # mkXboxApp's generated manifest cannot declare yet (it writes every name as
  # a plain <Capability>); without it user names come back empty.
  postInstall = ''
    mkdir -p $out/share/$pname
    cp ${bundle}/checks.bundle.js $out/share/$pname/
  '';
}
