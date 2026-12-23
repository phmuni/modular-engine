#!/usr/bin/env python3
"""The engine stops cleanly when it cannot draw: exit code 1 and a message, not a crash.

Runs bin/engine twice: with a video driver that does not exist, so SDL fails to start, as it does on a machine without a
display; and with no graphics driver for Vulkan to find. Standard library only:

  python3 tools/check_startup_failure.py
"""

import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "bin")
ENGINE = os.path.join(BIN, "engine.exe" if os.name == "nt" else "engine")
MESSAGE = "Cannot start without a window"
CASES = {
    "it cannot open a window": ({"SDL_VIDEO_DRIVER": "no_such_driver", "SDL_VIDEODRIVER": "no_such_driver"}, MESSAGE),
    "no graphics driver has Vulkan": ({"VK_DRIVER_FILES": os.path.join(ROOT, "no_such_driver.json")},
                                      "No graphics driver with Vulkan was found"),
}


def check(when, changes, message):
    env = dict(os.environ, **changes)
    try:
        done = subprocess.run([ENGINE, "--deterministic", "--benchmark", "1"], cwd=BIN, env=env, capture_output=True,
                              text=True, encoding="utf-8", errors="replace", timeout=60)
    except subprocess.TimeoutExpired:
        print(f"FAIL when {when}: the engine did not stop within 60 s")
        return False
    output = done.stdout + done.stderr
    if done.returncode != 1 or message not in output:
        print(f"FAIL when {when}: exit code {done.returncode} (want 1), "
              f"message {'found' if message in output else 'missing'}")
        print(output[-2000:])
        return False
    print(f"The engine stops with exit code 1 and a message when {when}")
    return True


def main():
    if not os.path.exists(ENGINE):
        print(f"no engine at {ENGINE}: build it first")
        return 1
    return 0 if all([check(when, *case) for when, case in CASES.items()]) else 1


if __name__ == "__main__":
    sys.exit(main())
