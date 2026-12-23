#!/usr/bin/env python3
"""Fails when a file of src/ includes a header of a layer above its own, so the folders keep meaning something.

    foundation <- components <- rendering <- systems <- engine, scripting, editor, mcp

A folder includes only itself and the ones before it; the four at the top may include each other. Needs no build.

    python3 tools/check_includes.py
"""

import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"
LAYERS = [["foundation"], ["components"], ["rendering"], ["systems"], ["engine", "scripting", "editor", "mcp"]]
LEVEL = {folder: level for level, folders in enumerate(LAYERS) for folder in folders}

# Includes that point upwards since before this check. The list only shrinks: fix one and remove its line (the check
# fails on a line no longer needed); never add to it.
KNOWN = {
    ("rendering/decals.cpp", "systems/render/resourceSystem.h"),
    ("rendering/decals.cpp", "systems/scene/transformSystem.h"),
    ("rendering/impostors.cpp", "systems/render/resourceSystem.h"),
    ("rendering/lightProbes.cpp", "systems/render/lightSystem.h"),
    ("rendering/lightmaps.cpp", "systems/render/lightSystem.h"),
    ("rendering/lightmaps.cpp", "systems/render/resourceSystem.h"),
    ("rendering/lightmaps.cpp", "systems/scene/transformSystem.h"),
    ("rendering/materialPreview.cpp", "systems/render/resourceSystem.h"),
    ("rendering/resources/clipSharing.cpp", "systems/animation/animationSystem.h"),
    ("rendering/resources/clipSharing.cpp", "systems/animation/skeletonRoles.h"),
    ("rendering/resources/modelExtract.cpp", "systems/render/materialFile.h"),
    ("rendering/resources/modelExtract.cpp", "systems/render/resourceSystem.h"),
    ("rendering/resources/textureSets.cpp", "systems/render/materialFile.h"),
    ("rendering/resources/textureSets.cpp", "systems/render/resourceSystem.h"),
    ("systems/app/windowSystem.cpp", "editor/keepStyle.h"),
    ("systems/scene/sceneSystem.cpp", "scripting/scriptSystem.h"),
    ("systems/ui/loadingScreen.cpp", "engine/engine.h"),
}


def upward_includes(src):
    """(problems, upward): what does not fit any layer, and every (file, header) include that points upwards."""
    problems, upward = [], set()
    for path in sorted(src.rglob("*")):
        if path.suffix not in (".h", ".cpp", ".mm"):
            continue
        name = path.relative_to(src).as_posix()
        folder = name.split("/")[0]
        if folder not in LEVEL:
            problems.append(f"src/{name}: its folder has no layer. Give it one in LAYERS (tools/check_includes.py)")
            continue
        for header in re.findall(r'^\s*#\s*include\s+["<]([^">]+)[">]', path.read_text(encoding="utf-8"), re.MULTILINE):
            if (src / header).is_file() and ".." not in header:
                if LEVEL.get(header.split("/")[0], 0) > LEVEL[folder]:
                    upward.add((name, header))
            elif (path.parent / header).is_file() or (src / header).is_file():
                # Relative to the file or through "..", it would go around the layers; anything else is a library's
                problems.append(f'src/{name}: write "{header}" as its path from src/')
    return problems, upward


def main():
    problems, upward = upward_includes(SRC)
    for name, header in sorted(upward - KNOWN):
        problems.append(f'src/{name}: includes "{header}", of a layer above {name.split("/")[0]}/')
    for name, header in sorted(KNOWN - upward):
        problems.append(f'src/{name}: no longer includes "{header}": remove it from KNOWN (tools/check_includes.py)')
    if problems:
        print("\n".join(problems))
        print(f"\n{len(problems)} problems. The layers: " + " <- ".join(", ".join(folders) for folders in LAYERS))
        return 1
    print(f"Every include in src/ respects the layers ({len(KNOWN)} known exceptions)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
