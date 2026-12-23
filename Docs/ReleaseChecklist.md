# Before you release a game

File > Build Game makes a folder that runs on other PCs. These things it does not do for you. The list is not legal advice.

## Must be done

- [ ] **Replace the default font.** It is Arial (`Assets/Fonts/arial.ttf`), and its license does not allow giving it away with a game. Build Game copies it into every game.
  - Choose a font that may be given away, for example one with the SIL Open Font License, and keep its license text.
  - Put it in `Assets/Fonts`, set `FontCache::DefaultFont` in `Projects/Engine/Src/Render/FontCache.h` to its file name, and delete `arial.ttf`. `GameBuildTests.cpp` names the old file too.
  - Look through the game's UI afterwards: letters of another font have other widths.
- [ ] **Add the license texts of the libraries** (see below), for example as `Licenses.txt` next to the game's `.exe` or on a credits screen. Build Game does not copy them, and it replaces the game's folder, so add the file after the last build.
- [ ] **Check where every asset comes from:** music, sounds, textures, models and fonts. Each must be yours or have a license that allows it in a game, also in one that is sold. Name the authors if the license asks for it. Build Game copies all assets of the project, also those that nothing uses: remove what should not be in the game.
- [ ] **Run the game on another PC,** without Visual Studio and this repository, and best with a graphics card of another brand. So far built games were only tested on the PC that built them.

## Should be done

- [ ] **Sign the `.exe`** with a code signing certificate. Without one, Windows may warn players about an unknown publisher.
- [ ] **Set the name, company and icon** in File > Project Settings. The name and the company are also the player's folder, `%LOCALAPPDATA%/<Company>/<Name>`: changing them after the release loses the players' settings.
- [ ] **Play the built game from start to end,** not only in the editor. Its log is in the `Logs` folder of the player's folder, and must have no errors.

## Libraries in a built game

| Library | License | Text |
|---|---|---|
| Dear ImGui | MIT | `Externals/imgui/LICENSE.txt` |
| {fmt} (in spdlog) | MIT | `Externals/spdlog/include/spdlog/fmt/bundled/fmt.license.rst` |
| FreeType | FreeType License or GPLv2 | Not in the repository: take `FTL.TXT` from freetype.org. It asks to be named in the documentation. |
| GLFW | zlib | `Externals/glfw/LICENSE.md` |
| GLM | MIT or Happy Bunny | `Externals/glm/copying.txt` |
| Jolt Physics | MIT | `Externals/JoltPhysics/LICENSE` |
| JSON for Modern C++ | MIT | `Externals/json/LICENSE.MIT` |
| libdeflate (in OpenFBX) | MIT | At the top of `Projects/Engine/Src/Loaders/openfbx/libdeflate.cpp` |
| miniaudio | Public domain or MIT No Attribution | At the end of `Externals/miniaudio/miniaudio.h` |
| OpenFBX | MIT | `Externals/openfbx/OpenFBX-master/LICENSE` |
| spdlog | MIT | `Externals/spdlog/LICENSE` |
| stb | MIT or public domain | `Externals/stb/LICENSE` |
| Font Awesome Free (font files) | SIL Open Font License | Not in the repository: take it from fontawesome.com. |

Update the table when a library is added. ImGuizmo, RenderDoc and the DirectX shader compiler are only used by the editor or while developing.
