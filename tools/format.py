#!/usr/bin/env python3
"""Formats the C and C++ code as .clang-format says; third-party code (external/) is left alone.

    python3 tools/format.py            formats every file
    python3 tools/format.py --check    changes nothing: lists what is not formatted, and fails if anything is (CI)
    python3 tools/format.py a.cpp b.h  only these files

Two versions of clang-format disagree on some lines, so one is used everywhere: the one in VERSION. It is taken from
$CLANG_FORMAT or the PATH when that is the version there, else downloaded by uvx (https://docs.astral.sh/uv).
"""

import argparse
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

VERSION = "18.1.8"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PATTERNS = ["*.c", "*.cpp", "*.h", ":!external"]


def clang_format():
    """The command that runs clang-format VERSION."""
    for program in (os.environ.get("CLANG_FORMAT"), shutil.which("clang-format")):
        if program:
            shown = subprocess.run([program, "--version"], capture_output=True, text=True).stdout
            if f"version {VERSION}" in shown:
                return [program]
    if shutil.which("uvx"):
        return ["uvx", f"clang-format@{VERSION}"]
    sys.exit(f"clang-format {VERSION} not found: python3 -m pip install clang-format=={VERSION} (or install uv)")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="only list what is not formatted")
    parser.add_argument("files", nargs="*", help="the files (default: all)")
    args = parser.parse_args()

    files = [os.path.abspath(file) for file in args.files]
    if not files:
        # New files not added to git yet are included
        listed = subprocess.run(["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard", *PATTERNS],
                                cwd=ROOT, capture_output=True, text=True, check=True).stdout
        files = [path for path in (os.path.join(ROOT, name) for name in listed.split("\0") if name)
                 if os.path.isfile(path)]
    command = clang_format()

    def formatted(path):
        """Whether the file was already formatted; without --check, it is after this."""
        with open(path, "rb") as source:
            before = source.read()
        after = subprocess.run([*command, f"--assume-filename={path}"], input=before, capture_output=True, check=True,
                               cwd=ROOT).stdout
        if after == before:
            return True
        if not args.check:
            with open(path, "wb") as target:
                target.write(after)
        return False

    with ThreadPoolExecutor(os.cpu_count()) as pool:
        changed = [path for path, same in zip(files, pool.map(formatted, files)) if not same]
    for path in changed:
        print(os.path.relpath(path, ROOT))
    if args.check and changed:
        print(f"{len(changed)} of {len(files)} files are not formatted: run python3 tools/format.py")
        return 1
    print(f"{len(files)} files formatted" + (f", {len(changed)} changed" if changed else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
