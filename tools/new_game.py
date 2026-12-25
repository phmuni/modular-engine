#!/usr/bin/env python3
"""Creates a game project on Keep: `launcher --create`, building the launcher first in a checkout that has not yet.

    python3 tools/new_game.py ~/Games/Asteroids lua          # scripts only: runs right away, nothing to compile
    python3 tools/new_game.py ~/Games/Asteroids cpp          # C++ too, built with CMake
    python3 tools/new_game.py ~/Games/Asteroids lua --empty  # an empty project instead of the example game

What it takes is what the launcher takes (docs/projects.md); this has no options of its own. Standard library only.
"""

import os
import subprocess
import sys
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parent.parent
LAUNCHER = ENGINE_DIR / "bin" / "launcher" / ("launcher.exe" if os.name == "nt" else "launcher")
# not a bare -j: with Makefiles that is a compiler per source file at once, and the computer runs out of memory
BUILD_JOBS = str(max(1, min((os.cpu_count() or 1) - 2, 8)))


def build_launcher():
    print("Building the launcher (once)...", flush=True)
    build = str(ENGINE_DIR / "build")
    for step in (["cmake", "-S", str(ENGINE_DIR), "-B", build],
                 ["cmake", "--build", build, "--target", "launcher", "--config", "Release", "-j", BUILD_JOBS]):
        if subprocess.run(step).returncode != 0:
            sys.exit("new_game: could not build the launcher")


def main():
    if len(sys.argv) < 3 or sys.argv[1] in ("-h", "--help"):
        print(__doc__.strip())
        return 0 if len(sys.argv) > 1 and sys.argv[1] in ("-h", "--help") else 1
    if not LAUNCHER.exists():
        build_launcher()
    return subprocess.run([str(LAUNCHER), "--create", *sys.argv[1:]]).returncode


if __name__ == "__main__":
    sys.exit(main())
