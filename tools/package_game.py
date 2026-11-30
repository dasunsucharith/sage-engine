"""Packages a SAGE game into a folder (and zip) that players can run by double-clicking.

    python tools/package_game.py shardfall            # -> dist/Shardfall/ and dist/Shardfall-<version>-windows-x64.zip
    python tools/package_game.py shardfall --no-zip

What goes in (see docs/packaging.md):
  * the game executable built by CMake (e.g. build/Shardfall.exe, Release build),
  * engine/shaders, the game's scene JSON and its resources/<game>/ folder,
  * the asset files listed in resources/<game>/package.json ("include"),
  * the Microsoft Visual C++ runtime DLLs (so players don't need to install them),
  * README.txt (from package.json), LICENSE and THIRD_PARTY_NOTICES.txt.

Nothing else from the repository is copied, so the package stays small.
"""

import argparse
import glob
import json
import os
import re
import shutil
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

THIRD_PARTY = """Third-party software in this game (all permit free redistribution):

  SDL 3 ............... zlib License ............ https://libsdl.org
  Lua 5.4 ............. MIT License ............. https://www.lua.org
  sol2 ................ MIT License ............. https://github.com/ThePhD/sol2
  nlohmann/json ....... MIT License ............. https://github.com/nlohmann/json
  GLM ................. MIT License ............. https://github.com/g-truc/glm
  cgltf ............... MIT License ............. https://github.com/jkuhlmann/cgltf
  stb ................. Public domain / MIT ..... https://github.com/nothings/stb
  Jolt Physics ........ MIT License ............. https://github.com/jrouwe/JoltPhysics
  Dear ImGui .......... MIT License ............. https://github.com/ocornut/imgui
  miniaudio ........... Public domain / MIT-0 ... https://miniaud.io
  RmlUi ............... MIT License ............. https://github.com/mikke89/RmlUi
  FreeType ............ FreeType License ........ https://freetype.org
      Portions of this software are copyright (c) The FreeType Project (www.freetype.org).
      All rights reserved.
  zstd ................ BSD License ............. https://github.com/facebook/zstd
  Lato font ........... SIL Open Font License ... assets/fonts/LICENSE.txt
  Ambient recordings .. MIT / CC0 ............... assets/audio/survival/CREDITS_AND_LICENSES.txt
  Microsoft Visual C++ runtime (redistributable DLLs) .. Microsoft Visual Studio license terms
"""


def fail(msg):
    print("ERROR: " + msg)
    sys.exit(1)


def engine_version():
    text = open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8").read()
    m = re.search(r"project\(\s*SAGEEngine\s+VERSION\s+([0-9.]+)", text)
    return m.group(1) if m else "0.0.0"


def build_type(build_dir):
    cache = os.path.join(build_dir, "CMakeCache.txt")
    if not os.path.exists(cache):
        return ""
    m = re.search(r"CMAKE_BUILD_TYPE:STRING=(\w*)", open(cache, encoding="utf-8").read())
    return m.group(1) if m else ""


def copy_any(rel, dest_root):
    src = os.path.join(ROOT, rel)
    dst = os.path.join(dest_root, rel)
    if os.path.isdir(src):
        shutil.copytree(src, dst, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns("__pycache__", "*.pyc", ".DS_Store", "package.json"))
    elif os.path.isfile(src):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)
    else:
        fail(f"'{rel}' (listed in package.json) does not exist")


def find_vc_runtime():
    """The VC++ runtime DLLs from a Visual Studio install, for app-local deployment."""
    patterns = [
        r"C:\Program Files*\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT",
    ]
    for pattern in patterns:
        folders = sorted(glob.glob(pattern), reverse=True)
        if folders:
            return sorted(glob.glob(os.path.join(folders[0], "*.dll")))
    return []


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", help="resource folder name, e.g. shardfall")
    ap.add_argument("--build-dir", default=os.path.join(ROOT, "build"))
    ap.add_argument("--out", default=os.path.join(ROOT, "dist"))
    ap.add_argument("--no-zip", action="store_true")
    args = ap.parse_args()

    spec_path = os.path.join(ROOT, "resources", args.game, "package.json")
    if not os.path.exists(spec_path):
        fail(f"{spec_path} not found: each packaged game needs a package.json (see docs/packaging.md)")
    spec = json.load(open(spec_path, encoding="utf-8"))
    title = spec["title"]
    exe_name = spec["executable"] + (".exe" if os.name == "nt" else "")
    exe = os.path.join(args.build_dir, exe_name)
    if not os.path.exists(exe):
        fail(f"{exe} not found. Build it first:  cmake --build build --target {args.game}")
    bt = build_type(args.build_dir)
    if bt and bt != "Release":
        print(f"WARNING: the build is '{bt}', not Release: the game will run much slower.")

    out = os.path.join(args.out, title)
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)
    shutil.copy2(exe, os.path.join(out, exe_name))
    copy_any("engine/shaders", out)
    copy_any(spec["scene"], out)
    copy_any(os.path.join("resources", args.game), out)
    for rel in spec.get("include", []):
        copy_any(rel, out)

    dlls = find_vc_runtime() if os.name == "nt" else []
    for dll in dlls:
        shutil.copy2(dll, out)
    if os.name == "nt" and not dlls:
        print("WARNING: Visual C++ runtime DLLs not found; players may need the 'VC++ Redistributable (x64)'.")

    with open(os.path.join(out, "README.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(spec.get("readme", [title])) + "\n")
    shutil.copy2(os.path.join(ROOT, "LICENSE"), os.path.join(out, "LICENSE.txt"))
    with open(os.path.join(out, "THIRD_PARTY_NOTICES.txt"), "w", encoding="utf-8") as f:
        f.write(THIRD_PARTY)

    files = sum(len(fs) for _, _, fs in os.walk(out))
    size = sum(os.path.getsize(os.path.join(d, x)) for d, _, fs in os.walk(out) for x in fs)
    print(f"Packaged {title}: {files} files, {size / 1e6:.1f} MB -> {out}")
    if not args.no_zip:
        platform = "windows-x64" if os.name == "nt" else sys.platform
        manifest = json.load(open(os.path.join(ROOT, "resources", args.game, "manifest.json"), encoding="utf-8"))
        version = spec.get("version") or manifest.get("version") or engine_version()
        base = os.path.join(args.out, f"{title}-{version}-{platform}")
        archive = shutil.make_archive(base, "zip", args.out, title)
        print(f"Zip: {archive} ({os.path.getsize(archive) / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
