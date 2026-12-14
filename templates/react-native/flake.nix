{
  inputs.nixbox.url = "github:mbrock/nixbox";
  outputs =
    { self, nixbox }:
    let
      forEachSystem = f: builtins.mapAttrs f nixbox.lib;
    in
    {
      packages = forEachSystem (_: xbox: {
        default = import ./app.nix xbox;
        bundle = (import ./app.nix xbox).app.bundle;
      });
      apps = forEachSystem (system: xbox: { deploy = xbox.mkDeploy self.packages.${system}.default; });
    };
}
