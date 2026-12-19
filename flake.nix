{
  description = "nix-tree.cpp — a C++20 dependency browser for Nix";

  inputs.nixpkgs.url = "github:nixos/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      forSystems = nixpkgs.lib.genAttrs [
        "x86_64-linux"
        "aarch64-linux"
        "x86_64-darwin"
        "aarch64-darwin"
      ];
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
