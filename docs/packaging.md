# Packaging a Game (Playable .exe and Zip)

SAGE builds each game as its own executable (for example **`Shardfall.exe`**) and packs it into a folder and zip that anyone can unzip and double-click. Players don't need a compiler, Python or the source code.

## Quick start (Shardfall)

```powershell
# 1. Build the game executable (Release)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target shardfall

# 2. Package it
python tools/package_game.py shardfall
```

Result:

| Output | What it is |
| :--- | :--- |
| `dist/Shardfall/` | The playable folder: double-click `Shardfall.exe` |
| `dist/Shardfall-<version>-windows-x64.zip` | The same folder zipped, ready to share (about 14 MB) |

`dist/` is ignored by Git. To share a build, upload the zip, for example as a GitHub Release asset.

## What makes a game executable different from `sage.exe`

Both are built from the same [`engine/src/main.cpp`](../engine/src/main.cpp). The game target defines `SAGE_GAME_ID`, which:

* **starts the game directly.** No `--scene` or `--resource` flags are needed.
* **has no console window** (`/SUBSYSTEM:WINDOWS`) and **shows the game's icon** in Explorer, the taskbar and shortcuts.
* **works from any folder.** It switches to its own folder on start, so shortcuts and other drives work.
* **writes its log** to the player's data folder, e.g. `%APPDATA%\SAGE\shardfall\log.txt`, next to `settings.json`. If the game can't start, a message box tells the player where the log is.
* **still accepts developer flags**, e.g. `Shardfall.exe --console --resolution 1920x1080` (`--console` keeps the log in a console instead of the file).

## What goes into the package

`tools/package_game.py` copies only what the game needs:

* the executable from `build/`. It warns if the build isn't Release, because Debug builds run far slower.
* `engine/shaders/`, the game's scene and its `resources/<game>/` folder;
* every path listed under `"include"` in [`resources/<game>/package.json`](../resources/shardfall/package.json) (textures, models, sounds, fonts...);
* the **Microsoft Visual C++ runtime DLLs**, copied from the installed Visual Studio (Microsoft allows app-local redistribution), so players don't need the "VC++ Redistributable";
* `README.txt` (written from `package.json`), `LICENSE.txt` and `THIRD_PARTY_NOTICES.txt`, which lists every bundled library and its licence (SDL, Lua, Jolt, RmlUi, FreeType...).

## Packaging your own game

1. Add an executable in [`CMakeLists.txt`](../CMakeLists.txt):

```cmake
sage_add_game(my_game my_game "My Game" scenes/my_game.json
    resources/my_game/icon/my_game.ico resources/my_game/icon/my_game.png)
```

   The arguments are: target, game id (the resource folder and save-folder name), title (the `.exe` name and window title), scene, `.ico` (embedded) and `.png` (window icon). [`tools/make_game_icon.py`](../tools/make_game_icon.py) shows how to make both from one drawing.

2. Add `resources/my_game/package.json`:

```json
{
  "title": "My Game",
  "executable": "My Game",
  "scene": "scenes/my_game.json",
  "include": ["assets/models/my_game", "assets/audio/my_game", "assets/fonts"],
  "readme": ["My Game", "", "Double-click My Game.exe to play."]
}
```

3. Run `cmake --build build --target my_game`, then `python tools/package_game.py my_game`.

**Check it like a player would:** unzip the package somewhere outside the repository and start it from another folder. If something is missing from `"include"`, the log says which file couldn't be loaded. A quick automated check is `"My Game.exe" --smoke-test --screenshot-ui shot.png`: it should exit with code 0 and save a picture of the menu.

## Notes

* **Windows only for now.** The engine builds on Linux and macOS, but packaging there (AppImage, `.app` bundles) isn't automated yet.
* **Unsigned executables:** Windows SmartScreen may warn about an unknown publisher the first time. Code signing is a later step.
* **Telemetry** (`logs/last_session_telemetry.json`) is written next to the executable when that folder is writable. Players can ignore it.
