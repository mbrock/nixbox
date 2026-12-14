# A react-native-xbox-360 app on Xbox UWP, with QuickJS or embedded JSC.
# `xbox` is nixbox.lib.<system>. `renderer` is "d3d12"
# (./d3d12, on the GPU) or "software" (upstream's rasterizer). `autoplay` is
# an optional "frame:button,..." script pressed on start.
{
  xbox,
  pname ? "react-native-kitchen-sink",
  src ? "examples/kitchen-sink",
  displayName ? "Kitchen Sink",
  version ? "0.1.0.0",
  assets ? ../../nix/app/assets,
  capabilities ? [ "internetClient" ],
  renderer ? "d3d12",
  runtime ? "quickjs",
  autoplay ? null,
}:
let
  inherit (xbox.pkgs) lib;
  jsc = runtime == "jsc";
  upstream = import ./upstream.nix xbox.pkgs;
  bundle = import ./bundle.nix {
    inherit (xbox) pkgs;
    inherit upstream pname autoplay;
    appSrc = src;
  };
  d3d12 = import ./d3d12 {
    inherit xbox;
    upstream = upstream.src;
  };
in
xbox.mkXboxApp {
  inherit pname displayName assets version;
  capabilities = lib.unique (capabilities ++ lib.optional jsc "codeGeneration");
  packageData = bundle;
  executable = "react-native-xbox.exe";
  inherit (upstream) src;
  postPatch = ''
    mkdir nixbox
    cp -r ${./compat} nixbox/compat
    cp -r ${./host} nixbox/host
    cp -r ${./keyboard} nixbox/keyboard
    cp -r ${./network} nixbox/network
    cp -r ${./xpo} nixbox/xpo
    cp -r ${d3d12.src} nixbox/d3d12
    cp ${./js-prelude.c} nixbox/js-prelude.c
    cp ${./meson.build} meson.build
    cp ${./meson_options.txt} meson_options.txt
    chmod -R u+w nixbox meson.build meson_options.txt
    substituteInPlace native/js/js-runtime.c \
      --replace-fail 'extern const char js_prelude_source_end[];' 'extern const size_t js_prelude_source_length;' \
      --replace-fail 'js_prelude_source_end - js_prelude_source' 'js_prelude_source_length'
  '' + (if jsc then ''
    mkdir nixbox/jsc
    cp ${./jsc/quickjs.h} nixbox/jsc/quickjs.h
    cp ${./jsc/adapter.cpp} nixbox/jsc/adapter.cpp
    bash ${./jsc/prepare-runtime.sh}
  '' else ''
    # 64-bit BigInt limbs divide __int128s through compiler-rt's __udivti3,
    # which the MSVC target does not link; QuickJS's 32-bit limbs need none.
    substituteInPlace native/vendor/quickjs/quickjs.h \
      --replace-fail '#if defined(__SIZEOF_INT128__) && (INTPTR_MAX >= INT64_MAX)' \
        '#if defined(__SIZEOF_INT128__) && (INTPTR_MAX >= INT64_MAX) && !defined(_WIN32)'
    # The MSVC ABI makes an enum bitfield signed, so this 3-bit field read
    # JS_CLOSURE_GLOBAL_DECL (4) and up back as negative values, and the
    # first global eval hit closure_type's `default: abort();`.
    substituteInPlace native/vendor/quickjs/quickjs.c \
      --replace-fail 'JSClosureTypeEnum closure_type : 3;' 'uint8_t closure_type : 3; /* JSClosureTypeEnum */'
  '') + ''
    # Show each finished frame instead of writing $RNX_HOST_FRAME (and so
    # without getenv, which the UWP CRT leaves out).
    substituteInPlace native/gpu/gpu-host.c \
      --replace-fail 'const char* path = getenv("RNX_HOST_FRAME");' \
        'void rnx_host_present(const float*); rnx_host_present(&framebuffer[0][0][0]); const char* path = 0;'
  '';
  nativeBuildInputs = [
    xbox.pkgs.meson
    xbox.pkgs.ninja
    xbox.pkgsXbox.buildPackages.pkg-config
  ];
  buildInputs = [
    xbox.pkgsXbox.SDL3
    d3d12.shaders
  ] ++ lib.optional jsc (import ../../probes/jsc/library.nix { inherit xbox; });
  # Release code with a PDB in result/symbols/, to read console crash dumps.
  mesonFlags = [
    "-Drenderer=${renderer}"
    "-Djs_engine=${runtime}"
    "-Ddebug=true"
  ];
  dontStrip = true;
  passthru = { inherit bundle upstream; };
}
