# Xbox packages that run the shared T3 Code workload (./workload) on each
# engine, plus a Linux check of the runner. `xbox` is nixbox.lib.<system>.
#   nix build --impure --expr '(import ./probes/t3-bench {
#     xbox = (builtins.getFlake "git+file://'$PWD'").lib.x86_64-linux; }).quickjs'
# See README.md for the attributes and what each measures.
{
  xbox,
  hermes ? import ../hermes/hermes.nix { inherit (xbox) pkgs pkgsXbox; },
}:
let
  inherit (xbox) pkgs;
  lib = pkgs.lib;
  workload = import ./workload pkgs;
  upstream = import ../../ports/react-native/upstream.nix pkgs;

  # QuickJS as the React Native port builds it (ports/react-native/app.nix),
  # with 32-bit BigInt limbs on every platform so the Linux compiler and the
  # console VM agree on the bytecode.
  quickjsSrc = pkgs.runCommand "quickjs-rnx-${builtins.substring 0 8 upstream.version}" { } ''
    cp -r ${upstream.src}/native/vendor/quickjs $out
    chmod -R u+w $out
    substituteInPlace $out/quickjs.h \
      --replace-fail '#if defined(__SIZEOF_INT128__) && (INTPTR_MAX >= INT64_MAX)' '#if 0 /* 32-bit limbs */'
    substituteInPlace $out/quickjs.c \
      --replace-fail 'JSClosureTypeEnum closure_type : 3;' 'uint8_t closure_type : 3; /* JSClosureTypeEnum */'
  '';

  # Linux: writes QuickJS bytecode for the console from the same source.
  qjsCompile = pkgs.stdenv.mkDerivation {
    name = "t3-bench-qjs-compile";
    dontUnpack = true;
    buildPhase = ''
      v=$(tr -d '\n' < ${quickjsSrc}/VERSION)
      $CC -O2 -w -D_GNU_SOURCE "-DCONFIG_VERSION=\"$v\"" -I${quickjsSrc} -o qjs-compile ${./qjs-compile.c} \
        ${quickjsSrc}/{quickjs,libregexp,libunicode,cutils,dtoa}.c -lm -lpthread
    '';
    installPhase = "install -Dm755 qjs-compile $out/bin/qjs-compile";
  };
  workloadQbc = pkgs.runCommand "t3-bench-workload.qbc" { } "${qjsCompile}/bin/qjs-compile ${workload} $out";
  workloadHbc = pkgs.runCommand "t3-bench-workload.hbc" { } ''
    ${hermes.host}/bin/hermesc -O -emit-binary -out $out ${workload}
  '';

  # The pinned archive the JSC probe and library use.
  bunWebKit = import ../jsc/webkit.nix pkgs;
  # Only the files the bench compiles, so other changes there don't rebuild it.
  jscShims = lib.fileset.toSource {
    root = ../jsc;
    fileset = lib.fileset.unions [
      ../jsc/shims.cpp
      ../jsc/aot-tables.cpp
      ../jsc/icu.cpp
      ../jsc/probe.def
      ../jsc/kernelbase.def
    ];
  };

  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./CMakeLists.txt
      ./bench.h
      ./bench.cpp
      ./app.cpp
      ./cli.cpp
      ./engine-quickjs.cpp
      ./engine-hermes.cpp
      ./engine-jsc.cpp
    ];
  };

  engineFlags = {
    quickjs = [
      "-DQUICKJS_DIR=${quickjsSrc}"
      "-DQUICKJS_COMPAT=${../../ports/react-native/compat}"
    ];
    hermes = [ "-DHERMES_ROOT=${hermes.vm}" ];
    jsc = [
      "-DBUN_WEBKIT=${bunWebKit}"
      "-DZSTD_SOURCE=${pkgs.zstd.src}"
      "-DJSC_PROBE=${jscShims}"
    ];
  };

  bench =
    {
      name,
      engine,
      displayName,
      files,
      bytecode ? false,
      jit ? true,
    }:
    xbox.mkXboxApp {
      pname = "t3-bench-${name}";
      version = "0.1.0";
      inherit displayName src;
      description = "T3 Code reducer and view-model workload, timed on one JavaScript engine";
      nativeBuildInputs = [
        pkgs.cmake
        pkgs.ninja
      ]
      ++ lib.optional (engine == "jsc") pkgs.llvmPackages.llvm;
      buildInputs = [ xbox.pkgsXbox.SDL3 ];
      cmakeFlags = [
        "-DENGINE=${engine}"
        "-DBENCH_NAME=t3-bench-${name}"
        "-DBENCH_BYTECODE=${if bytecode then "1" else "0"}"
        "-DBENCH_JIT=${if jit then "1" else "0"}"
      ]
      ++ engineFlags.${engine};
      postInstall = ''
        mkdir -p $out/share/t3-bench-${name}
        ${lib.concatStrings (lib.mapAttrsToList (to: from: "cp ${from} $out/share/t3-bench-${name}/${to}\n") files)}
      '';
      capabilities = lib.optional (engine == "jsc") "codeGeneration";
      passthru = { inherit workload; };
    };
in
{
  inherit workload workloadQbc workloadHbc quickjsSrc qjsCompile bunWebKit;
  hermes-compilers = hermes.host;

  quickjs = bench {
    name = "quickjs";
    engine = "quickjs";
    displayName = "T3 bench: QuickJS";
    files."workload.js" = workload;
  };
  quickjs-bytecode = bench {
    name = "quickjs-bytecode";
    engine = "quickjs";
    displayName = "T3 bench: QuickJS bytecode";
    bytecode = true;
    files."workload.qbc" = workloadQbc;
  };
  hermes = bench {
    name = "hermes";
    engine = "hermes";
    displayName = "T3 bench: Hermes source";
    files."workload.js" = workload;
  };
  hermes-bytecode = bench {
    name = "hermes-bytecode";
    engine = "hermes";
    displayName = "T3 bench: Hermes bytecode";
    bytecode = true;
    files."workload.hbc" = workloadHbc;
  };
  jsc = bench {
    name = "jsc";
    engine = "jsc";
    displayName = "T3 bench: JavaScriptCore JIT";
    files."workload.js" = workload;
  };
  jsc-nojit = bench {
    name = "jsc-nojit";
    engine = "jsc";
    displayName = "T3 bench: JavaScriptCore no JIT";
    jit = false;
    files."workload.js" = workload;
  };

  # The runner and the console's QuickJS configuration on Linux, against the
  # real workload as source and as bytecode. Builds fail on a wrong checksum.
  linux-check = pkgs.stdenv.mkDerivation {
    name = "t3-bench-linux-check";
    inherit src;
    nativeBuildInputs = [
      pkgs.cmake
      pkgs.ninja
    ];
    cmakeFlags = [
      "-DENGINE=quickjs"
      "-DBENCH_APP=OFF"
      "-DQUICKJS_DIR=${quickjsSrc}"
    ];
    doCheck = true;
    checkPhase = ''
      set -o pipefail
      mkdir src-run qbc-run
      cp ${workload} src-run/workload.js
      cp ${workloadQbc} qbc-run/workload.qbc
      ./t3-bench-cli src-run 2 | tee source.txt
      cmake -DBENCH_BYTECODE=1 . >/dev/null
      ninja t3-bench-cli >/dev/null
      ./t3-bench-cli qbc-run 2 | tee bytecode.txt
    '';
    installPhase = "mkdir $out; cp source.txt bytecode.txt $out/";
  };
}
