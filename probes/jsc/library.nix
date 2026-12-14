# Bun's prebuilt JavaScriptCore as a static library for Xbox apps, with
# everything the probe found the embedder must supply. `xbox` is
# nixbox.lib.<system>. Put it in an app's buildInputs and use
# dependency('javascriptcore') in Meson, or `pkg-config --cflags --libs
# javascriptcore`. The app must call nixbox_jsc_initialize and
# nixbox_jsc_release_context (nixbox-jsc.h); see README.md.
{ xbox }:
let
  inherit (xbox) pkgs pkgsXbox;
  webkit = import ./webkit.nix pkgs;
  zstd = pkgs.zstd.src;
in
pkgsXbox.stdenv.mkDerivation {
  pname = "javascriptcore-xbox";
  version = "0-${builtins.substring 0 8 webkit.version}";
  src = pkgs.lib.fileset.toSource {
    root = ./.;
    fileset = pkgs.lib.fileset.unions [
      ./shims.cpp
      ./aot-tables.cpp
      ./icu.cpp
      ./hooks.cpp
      ./nixbox-jsc.h
      ./probe.def
      ./kernelbase.def
    ];
  };
  nativeBuildInputs = [ pkgs.llvmPackages.llvm ];
  dontConfigure = true;
  buildPhase = ''
    runHook preBuild
    # The embedder's side of JavaScriptCore: allocator and Bun hooks, AOT
    # tables, the ICU item hook, and the start-up and teardown calls.
    for f in shims aot-tables icu hooks; do
      $CXX -std=c++23 -O2 -DJS_NO_EXPORT=1 -D_CRT_SECURE_NO_WARNINGS \
        -I. -I${webkit}/include -I${zstd}/lib -c $f.cpp -o $f.obj
    done
    $AR rcs nixbox-jsc-shims.lib shims.obj aot-tables.obj icu.obj hooks.obj

    # zstd's portable decoder for Bun's compressed ICU items. A plain archive,
    # so an app that links its own zstd keeps it.
    for f in common/entropy_common common/error_private common/fse_decompress common/xxhash \
             common/zstd_common decompress/huf_decompress decompress/zstd_ddict \
             decompress/zstd_decompress decompress/zstd_decompress_block; do
      $CC -O2 -DZSTD_DISABLE_ASM -DZSTD_NO_INTRINSICS -DXXH_NAMESPACE=ZSTD_ \
        -I${zstd}/lib -c ${zstd}/lib/$f.c -o zstd-$(basename $f).obj
    done
    $AR rcs nixbox-jsc-zstd.lib zstd-*.obj

    # Imports JSC needs from ntdll and KERNELBASE; the .def files say why.
    llvm-dlltool -m i386:x86-64 -d probe.def -l nixbox-jsc-ntdll.lib
    llvm-dlltool -m i386:x86-64 -d kernelbase.def -l nixbox-jsc-kernelbase.lib
    runHook postBuild
  '';
  installPhase = ''
    runHook preInstall
    mkdir -p $out/include $out/lib/pkgconfig
    # The archive's headers and libraries are 1.6 GB: link them, don't copy.
    for d in ${webkit}/include/*; do ln -s "$d" $out/include/; done
    for l in ${webkit}/lib/*.lib; do ln -s "$l" $out/lib/; done
    cp nixbox-jsc.h $out/include/
    cp nixbox-jsc-*.lib $out/lib/

    # The order is the link order. The shim archive is linked whole: its AOT
    # tables exist only as /alternatename directives, which take effect only
    # if their object is loaded, and nothing refers to it. The import
    # libraries come before WindowsApp.lib, which the compiler appends last.
    cat > $out/lib/pkgconfig/javascriptcore.pc <<EOF
    prefix=$out
    includedir=\''${prefix}/include
    libdir=\''${prefix}/lib

    Name: javascriptcore
    Description: Bun's prebuilt JavaScriptCore (oven-sh/WebKit ${webkit.version}) for Xbox UWP
    Version: ${webkit.version}
    Cflags: -I\''${includedir} -DJS_NO_EXPORT=1
    Libs: -Wl,/WHOLEARCHIVE:\''${libdir}/nixbox-jsc-shims.lib \''${libdir}/nixbox-jsc-ntdll.lib \''${libdir}/nixbox-jsc-kernelbase.lib \''${libdir}/JavaScriptCore.lib \''${libdir}/WTF.lib \''${libdir}/bmalloc.lib \''${libdir}/sicuin.lib \''${libdir}/sicuuc.lib \''${libdir}/sicudt.lib \''${libdir}/nixbox-jsc-zstd.lib
    EOF
    runHook postInstall
  '';
  passthru = { inherit webkit; };
}
