{
  lib, stdenv, cmake, ninja, pkg-config, wrapGAppsHook3,
  gtk3, gtkmm3, gtk-layer-shell, curl, nlohmann_json, tomlplusplus,
}:

stdenv.mkDerivation {
  pname = "firshell";
  version = "unstable";

  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./CMakeLists.txt ./src ./include ./default.toml ./style.css
    ];
  };

  nativeBuildInputs = [ cmake ninja pkg-config wrapGAppsHook3 ];
  buildInputs = [ gtk3 gtkmm3 gtk-layer-shell curl nlohmann_json tomlplusplus ];

  meta = {
    description = "Wayland web search launcher";
    mainProgram = "fir";
    platforms = lib.platforms.linux;
  };
}
