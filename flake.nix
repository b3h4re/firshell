{
  description = "FirShell Wayland web search launcher";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }: let
    forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
  in {
    packages = forLinux (system: let
      firshell = nixpkgs.legacyPackages.${system}.callPackage ./package.nix {};
    in {
      inherit firshell;
      default = firshell;
    });

    devShells = forLinux (system: let
      pkgs = nixpkgs.legacyPackages.${system};
    in {
      default = pkgs.mkShell {
        inputsFrom = [ self.packages.${system}.firshell ];
        packages = [ pkgs.gcc pkgs.clang-tools pkgs.gdb ];
      };
    });
  };
}
