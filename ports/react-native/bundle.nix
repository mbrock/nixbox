# The JavaScript bundle and assets of one upstream example app, laid out as the
# package's data directory: index.bundle.js, images.txt with an "id width
# height file" line per decoded RGBA image, and fonts/.
{
  pkgs,
  upstream,
  example,
}:
pkgs.stdenvNoCC.mkDerivation {
  pname = "react-native-${example}-bundle";
  version = upstream.version;
  inherit (upstream) src;
  nativeBuildInputs = [
    pkgs.bun
    pkgs.imagemagick
  ];
  dontConfigure = true;
  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    # A real directory, so modules under it resolve their peers (react) by
    # walking up to it, as they would after `bun install`.
    cp -r ${upstream.nodeModules} node_modules
    chmod -R u+w node_modules
    bun ${./bundle.ts} . examples/${example} out
    while IFS=$'\t' read -r id path; do
      size=$(magick identify -format '%w %h' "$path")
      magick "$path" -depth 8 "rgba:out/image-$id.rgba"
      echo "$id $size image-$id.rgba" >> out/images.txt
    done < out/images.tsv
    touch out/images.txt
    rm out/images.tsv
    mkdir out/fonts
    cp native/assets/fonts/*.ttf native/assets/fonts/*.txt out/fonts/
    runHook postBuild
  '';
  installPhase = ''
    runHook preInstall
    cp -r out $out
    runHook postInstall
  '';
}
