{
  description = "S3Dash's development tools";

  # nixpkgs comes from nixpkgs-esp-dev, which is what its ESP-IDF packages are tested with.
  inputs.esp-dev.url = "github:mirrexagon/nixpkgs-esp-dev";

  outputs = { esp-dev, ... }:
    let
      system = "aarch64-darwin";
      pkgs = import esp-dev.inputs.nixpkgs {
        inherit system;
        overlays = [ esp-dev.overlays.default ];
        # esptool needs ecdsa, which nixpkgs marks insecure (nixpkgs-esp-dev allows it too).
        config.permittedInsecurePackages = [ "python3.13-ecdsa-0.19.1" ];
      };

      # The head of ESP-IDF's release/v5.3 branch on 2026-12-31. CI (.github/workflows/build.yml)
      # builds with that branch, so move this forward when the two drift apart.
      esp-idf = pkgs.esp-idf-full.override {
        rev = "f41716a56dde5387877791b2d313bf6495e657be";
        sha256 = "sha256-qnulTPrec+fW8iyORPPIePcOAX+YGS6eILVTNWm3XFw=";
        toolsToInclude = [ "xtensa-esp-elf" "xtensa-esp-elf-gdb" "esp-rom-elfs" "openocd-esp32" ];
        # For tools/gen_fonts.py.
        extraPythonPackages = p: [ p.pillow p.numpy ];
      };
    in
    {
      # `nix develop`, then idf.py as in the README.
      devShells.${system}.default = pkgs.mkShell {
        packages = [ esp-idf ];
      };
    };
}
