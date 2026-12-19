{
  pkgs ? import <nixpkgs> { },
}:

pkgs.stdenv.mkDerivation {
  pname = "nix-tree.cpp";
  version = pkgs.lib.removeSuffix "\n" (builtins.readFile ./VERSION);
  src = pkgs.lib.fileset.toSource {
    root = ./.;
    fileset = pkgs.lib.fileset.unions [
      ./CMakeLists.txt
      ./LICENSE
      ./VERSION
      ./include
      ./src
      ./test
      ./web
    ];
  };

  nativeBuildInputs = [ pkgs.cmake ];
  buildInputs = with pkgs; [
    ncurses
    nlohmann_json
    libmicrohttpd
  ];
  checkInputs = [ pkgs.catch2_3 ];
  nativeCheckInputs = [ pkgs.python3 ];
  doCheck = true;

  meta = {
    description = "Explore Nix dependency graphs in a terminal or web browser";
    license = pkgs.lib.licenses.bsd3;
    mainProgram = "nix-tree";
    platforms = pkgs.lib.platforms.unix;
  };
}
