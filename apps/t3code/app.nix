{ xbox, runtime ? "quickjs" }:
let
  src = import ./upstream.nix xbox.pkgs;
in
xbox.mkReactNativeApp {
  inherit runtime;
  pname = if runtime == "jsc" then "t3code-jsc" else "t3code";
  displayName = if runtime == "jsc" then "T3 Code (JSC)" else "T3 Code";
  capabilities = [
    "internetClient"
    "privateNetworkClientServer"
  ];
  assets = xbox.pkgs.runCommand "t3code-assets" { nativeBuildInputs = [ xbox.pkgs.imagemagick ]; } ''
    mkdir -p $out
    icon=${src}/assets/icon.png
    magick "$icon" -resize 44x44 PNG32:$out/Square44x44Logo.png
    magick "$icon" -resize 150x150 PNG32:$out/Square150x150Logo.png
    magick "$icon" -resize 50x50 PNG32:$out/StoreLogo.png
    magick "$icon" -resize 150x150 -background black -gravity center -extent 620x300 PNG32:$out/SplashScreen.png
  '';
  src = xbox.pkgs.runCommand "t3code-series" { } ''
    cp -r ${src} $out
    chmod -R u+w $out
    cd $out
    substituteInPlace src/app.tsx src/connection/connect-screen.tsx src/t3/session.ts \
      --replace-fail 'Xbox 360' 'Xbox Series'
    substituteInPlace src/settings/screen-size-modal.tsx \
      --replace-fail 'Every app on this console uses the result.' 'This setting applies to T3 Code only.'
    cp ${./pairing-input.tsx} src/connection/pairing-input.tsx
    # Save only the server origin, even when the user entered a pairing link.
    substituteInPlace src/connection/connect-screen.tsx \
      --replace-fail 'onConnected(session, address.trim())' 'onConnected(session, session.httpBaseUrl)' \
      --replace-fail 'TextInput, View' 'View' \
      --replace-fail 'export type ConnectScreenProps' 'import { TextInput } from "./pairing-input";
    export type ConnectScreenProps'
  '';
}
