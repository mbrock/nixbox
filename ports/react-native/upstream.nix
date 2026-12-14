# react-native-xbox-360, pinned, and the npm packages its bundle imports.
# Upstream has no overall license, so nothing of it is committed here: the
# build fetches it, and its code and generated assets stay in the Nix store.
pkgs:
let
  # The three runtime packages from upstream's bun.lock, with its hashes.
  # Fetching them directly skips `bun install`, whose lockfile is missing the
  # xpo-display workspace package and so fails with --frozen-lockfile.
  npm =
    name: version: hash:
    pkgs.fetchurl {
      url = "https://registry.npmjs.org/${name}/-/${name}-${version}.tgz";
      inherit hash;
    };
  packages = {
    react = npm "react" "19.3.1" "sha512-QNhWdt7nrgVWWQG58QuGsAR3jv3Hbe4mb4vz7w2csnHavciZJgda1CPNaldF6eVxv90ud3jUXpKlHL69gO38yw==";
    react-reconciler = npm "react-reconciler" "0.34.0" "sha512-eVibvB1fc9j5Qf1KRkiM3GzRPBdjg2P6G6QV2f3P6Eb3OGMxRBhdg2rrUwjbV5JrQaJj8nOa8uajmmJA5tJWjQ==";
    scheduler = npm "scheduler" "0.28.0" "sha512-juorfCmIkIw8tT+p5BXSm6PJjQF/ycEYmKyzURCIt/RaZIhL+PulbQ9Yu2z1HdOJDdqDTlxA1+xKBmHXJsczAw==";
  };
in
{
  version = "e8a81d1c99a56f73d69c41aea3801d10c0083f29";
  src = pkgs.fetchFromGitHub {
    owner = "ThallesP";
    repo = "react-native-xbox-360";
    rev = "e8a81d1c99a56f73d69c41aea3801d10c0083f29";
    hash = "sha256-f6X1JUA1kfCR3NF95siEuDRDOtsszpn4PEdtFY2gKUI=";
  };
  nodeModules = pkgs.runCommand "react-native-xbox-360-node-modules" { } (
    pkgs.lib.concatStrings (
      pkgs.lib.mapAttrsToList (name: tarball: ''
        mkdir -p $out/${name}
        tar xzf ${tarball} -C $out/${name} --strip-components=1
      '') packages
    )
  );
}
