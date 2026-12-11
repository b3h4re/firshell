{
  lib, stdenv, cmake, ninja, pkg-config, wrapGAppsHook3,
  gtk3, gtkmm3, gtk-layer-shell, curl, nlohmann_json, tomlplusplus, sentencepiece, abseil-cpp,
}:

stdenv.mkDerivation {
  pname = "firshell";
  version = "unstable";

  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./tokenizer/fir-token-1.model ./tokenizer/fir-token-1.vocab
      ./CMakeLists.txt ./src ./include ./default.toml ./style.css
    ];
  };

  nativeBuildInputs = [ cmake ninja pkg-config wrapGAppsHook3 ];
  buildInputs = [ gtk3 gtkmm3 gtk-layer-shell curl nlohmann_json tomlplusplus sentencepiece abseil-cpp ];

  meta = {
    description = "Wayland web search launcher";
    mainProgram = "fir";
    platforms = lib.platforms.linux;
  };
}
