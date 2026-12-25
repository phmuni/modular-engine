#!/usr/bin/env python3
"""Packages the engine prebuilt, for people who only write Lua (no compiler, no CMake, no engine sources).

    python3 tools/package_engine.py
    python3 tools/package_engine.py --cmake-arg=-DCPM_SDL_SOURCE=/path/to/sdl   # extra arguments for the configure step

Builds the launcher and the Lua runner in Release (in build-release/, so the development build and bin/ stay as they
are) and gathers dist/keep-<platform>/:

    bin/launcher/   the launcher and SDL's library
    bin/runner/     the Lua runner, SDL's library and engine-assets (copied into each Lua project)
    bin/runner-player/  the same without the developer's tools, which Export ships to players
    templates/      the project templates
    examples/assets/  what the example games are made of (of Dodge, whose files are in templates/, only the sounds)
    docs/           the guide and the API reference
    README.md, LICENSE, THIRD_PARTY_LICENSES.txt

The launcher finds the engine two folders above bin/launcher/, so the folder works wherever it is put. It has no
sources: creating a C++ project from it makes one that downloads the engine from GitHub (and needs CMake and a
compiler), while Lua projects need nothing else.
"""

import argparse
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

# not a bare -j: with Makefiles that is a compiler per source file at once, and the computer runs out of memory
BUILD_JOBS = str(max(1, min((os.cpu_count() or 1) - 2, 8)))

ENGINE_DIR = Path(__file__).resolve().parent.parent
# What a run leaves next to the programs, and the manifest of Vulkan's validation layer, which is this computer's
RUN_LEFTOVERS = shutil.ignore_patterns("cache", "layers", ".DS_Store", "*.ini", "*.bmp", "*.log", "*.pdb", "*.ilk")


# What the launcher's example games copy from examples/assets (create and copyExampleGame in launcher/main.cpp; Dodge
# has two of the sounds, explosion and player_hit)
EXAMPLE_ASSETS = ["games/aliens", "games/knight", "models/alien", "models/spaceship", "models/knight",
                  "textures/skybox/space.png"] + [f"sounds/{name}.wav" for name in (
                      "laser", "enemy_shot", "explosion", "player_hit", "music", "ui_click", "ui_hover")]


def platform_name():
    system = {"Darwin": "macos", "Windows": "windows", "Linux": "linux"}.get(platform.system(), platform.system().lower())
    machine = platform.machine().lower().replace("amd64", "x86_64").replace("aarch64", "arm64")
    return f"{system}-{machine}"


def run(command):
    print("$", " ".join(command), flush=True)
    if subprocess.run(command).returncode != 0:
        sys.exit("package_engine: that failed")


def main():
    parser = argparse.ArgumentParser(description="Package the engine prebuilt into dist/.")
    parser.add_argument("--cmake-arg", action="append", default=[], help="an extra argument for cmake's configure step")
    parser.add_argument("--build-dir", default=str(ENGINE_DIR / "build-release"),
                        help="where to build (default: build-release)")
    args = parser.parse_args()

    build = Path(args.build_dir).resolve()
    run(["cmake", "-S", str(ENGINE_DIR), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release",
         "-DKEEP_BUILD_EXAMPLES=OFF", f"-DKEEP_BIN_DIR={build / 'bin'}", *args.cmake_arg])
    run(["cmake", "--build", str(build), "--config", "Release", "--target", "launcher", "runner", "runner-player", "-j", BUILD_JOBS])

    package = ENGINE_DIR / "dist" / f"keep-{platform_name()}"
    shutil.rmtree(package, ignore_errors=True)
    for program in ("launcher", "runner", "runner-player"):
        shutil.copytree(build / "bin" / program, package / "bin" / program, symlinks=True, ignore=RUN_LEFTOVERS)
    # All of templates/, which includes templates/common (what every project gets)
    shutil.copytree(ENGINE_DIR / "templates", package / "templates", ignore=shutil.ignore_patterns("build", "bin", ".DS_Store"))
    for asset in EXAMPLE_ASSETS:
        source, target = ENGINE_DIR / "examples" / "assets" / asset, package / "examples" / "assets" / asset
        if source.is_dir():
            shutil.copytree(source, target, ignore=shutil.ignore_patterns(".DS_Store"))
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
    shutil.copytree(ENGINE_DIR / "docs", package / "docs", ignore=shutil.ignore_patterns(".DS_Store"))
    for name in ("README.md", "LICENSE", "THIRD_PARTY_LICENSES.txt"):
        shutil.copy2(ENGINE_DIR / name, package / name)
    print(f"\nPackaged the engine in {package}")


if __name__ == "__main__":
    main()
