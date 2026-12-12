#!/usr/bin/env python3
"""The engine stops cleanly when it cannot open a window: exit code 1 and a message, not a crash.

Runs bin/engine with a video driver that does not exist, so SDL fails to start, as it does on a machine without a
display. Standard library only:

  python3 tools/check_startup_failure.py
"""

import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "bin")
ENGINE = os.path.join(BIN, "engine.exe" if os.name == "nt" else "engine")
MESSAGE = "Cannot start without a window"


def main():
    if not os.path.exists(ENGINE):
        print(f"no engine at {ENGINE}: build it first")
        return 1
    env = dict(os.environ, SDL_VIDEO_DRIVER="no_such_driver", SDL_VIDEODRIVER="no_such_driver")
    try:
        done = subprocess.run([ENGINE, "--deterministic", "--benchmark", "1"], cwd=BIN, env=env, capture_output=True,
                              text=True, encoding="utf-8", errors="replace", timeout=60)
    except subprocess.TimeoutExpired:
        print("FAIL: the engine did not stop within 60 s")
        return 1
    output = done.stdout + done.stderr
    if done.returncode != 1 or MESSAGE not in output:
        print(f"FAIL: exit code {done.returncode} (want 1), message {'found' if MESSAGE in output else 'missing'}")
        print(output[-2000:])
        return 1
    print("The engine stops with exit code 1 and a message when it cannot open a window")
    return 0


if __name__ == "__main__":
    sys.exit(main())
