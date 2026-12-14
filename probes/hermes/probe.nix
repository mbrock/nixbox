{ xbox, hermes }:
xbox.mkXboxApp {
  pname = "hermes-probe";
  version = "0.1.0";
  displayName = "Hermes on Xbox";
  description = "Hermes VM running bytecode compiled on Linux";
  src = xbox.pkgs.lib.fileset.toSource {
    root = ./.;
    fileset = xbox.pkgs.lib.fileset.unions [ ./CMakeLists.txt ./main.cpp ./probe.js ];
  };
  nativeBuildInputs = [ xbox.pkgs.cmake xbox.pkgs.ninja ];
  buildInputs = [ xbox.pkgsXbox.SDL3 ];
  cmakeFlags = [
    "-DHERMES_ROOT=${hermes.vm}"
    "-DHERMESC=${hermes.host}/bin/hermesc"
  ];
}
