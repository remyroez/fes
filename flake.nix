{
  description = "FES (Fantasy Entertainment System): NES-inspired fantasy console powered by MOJO-8";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
    mojo-8 = {
      url = "github:remyroez/mojo-8/b9ebb7d089f1415db63aa667a1682beb6be5e78d";
      inputs.nixpkgs.follows = "nixpkgs";
    };
  };

  outputs = { self, nixpkgs, mojo-8 }:
    let
      supportedSystems = [
        "aarch64-darwin"
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = f:
        nixpkgs.lib.genAttrs supportedSystems (system:
          f {
            pkgs = import nixpkgs {
              inherit system;
              overlays = [ mojo-8.overlays.default ];
            };
          });
    in
    {
      devShells = forAllSystems ({ pkgs }: {
        default = pkgs.mkShell {
          name = "fes-dev";

          nativeBuildInputs = with pkgs; [
            cmake
            git
            ninja
            pkg-config
            python3
            clang-tools
            gitleaks
          ];

          # Cartridge (wasm32) toolchain. The unwrapped clang is passed by path instead of through
          # PATH so that it never shadows the wrapped host compiler. See cmake/FesCart.cmake.
          FES_WASM_CLANG = "${pkgs.llvmPackages.clang-unwrapped}/bin/clang";
          FES_WASM_LD = "${pkgs.llvmPackages.lld}/bin/wasm-ld";

          buildInputs = with pkgs; [
            mojo8
            sdl3
          ];

          shellHook = ''
            export FES_NIX_SHELL=1
          '';
        };
      });
    };
}
