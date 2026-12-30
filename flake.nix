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

        # The browser host: nix develop .#web. It has neither mojo8 nor sdl3, which are built for this
        # computer: CMake fetches their pinned sources and compiles them to WebAssembly.
        web = pkgs.mkShellNoCC {
          name = "fes-web-dev";

          nativeBuildInputs = with pkgs; [
            cmake
            emscripten
            git
            ninja
            nodejs
            python3
          ];

          FES_WASM_CLANG = "${pkgs.llvmPackages.clang-unwrapped}/bin/clang";
          FES_WASM_LD = "${pkgs.llvmPackages.lld}/bin/wasm-ld";

          # Nixpkgs pairs Emscripten with a newer Binaryen than it expects. Without this, each link warns.
          EMCC_CFLAGS = "-Wno-version-check";
          # For the "web" preset of CMakePresets.json.
          FES_EMSCRIPTEN_TOOLCHAIN =
            "${pkgs.emscripten}/share/emscripten/cmake/Modules/Platform/Emscripten.cmake";

          # Emscripten adds libraries to its cache, which is read-only in the Nix store. Work on a copy
          # in the build directory, or wherever EM_CACHE already points to.
          shellHook = ''
            export FES_NIX_SHELL=1
            if [ -z "''${EM_CACHE:-}" ]; then
              fes_root=$(git rev-parse --show-toplevel 2>/dev/null || pwd)
              export EM_CACHE="$fes_root/build/emscripten-cache-${pkgs.emscripten.version}"
              unset fes_root
            fi
            if [ ! -d "$EM_CACHE" ]; then
              mkdir -p "$(dirname "$EM_CACHE")"
              cp -R "${pkgs.emscripten}/share/emscripten/cache" "$EM_CACHE.$$"
              chmod -R u+w "$EM_CACHE.$$"
              mv "$EM_CACHE.$$" "$EM_CACHE"
            fi
          '';
        };
      });
    };
}
