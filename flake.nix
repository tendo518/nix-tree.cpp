{
  description = "nix-tree.cpp — a C++20 dependency browser for Nix";

  inputs.nixpkgs.url = "github:nixos/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      forSystems = nixpkgs.lib.genAttrs nixpkgs.lib.systems.flakeExposed;
    in
    {
      packages = forSystems (system: {
        default = import ./default.nix { pkgs = nixpkgs.legacyPackages.${system}; };
      });

      checks = forSystems (system: {
        default = self.packages.${system}.default;
      });

      devShells = forSystems (system: {
        default = import ./shell.nix { pkgs = nixpkgs.legacyPackages.${system}; };
      });
    };
}
