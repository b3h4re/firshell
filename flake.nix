{
  description = "Native Wayland web search launcher";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }: let
    system = "x86_64-linux";
    pkgs = import nixpkgs { inherit system; };
  in {
    devShells.${system}.default = pkgs.mkShell {
      nativeBuildInputs = with pkgs; [
        gcc
        cmake
        ninja
        pkg-config
        clang-tools
        gdb
      ];

      buildInputs = with pkgs; [
        gtk3
        gtkmm3
        gtk-layer-shell
        curl
        nlohmann_json
        tomlplusplus
      ];
    };
  };
}
