#!/usr/bin/env python3
"""Runs the behavior tests of the game API: every Lua script in tests/lua and every C++ test case in tests/cpp. Before
them, the tests of the GPU layer (tests/gpu, bin/gpu_tests): all of them without a window, then with one.

Each test is one start of bin/engine_tests (it opens a window, starts Vulkan 1.3, and plays the test for a
fixed number of 1/60 s frames), so it needs the build with -DKEEP_BUILD_TESTS=ON and a display. On a machine
with no GPU or screen (CI):

    xvfb-run -a -s "-screen 0 1280x720x24" python3 tools/run_tests.py

    python3 tools/run_tests.py                 run them all; exit code 1 if any fails
    python3 tools/run_tests.py tags camera     only the tests whose name contains one of these words
    python3 tools/run_tests.py -j 4            four at a time (default: the CPU count, at most 8)
    python3 tools/run_tests.py -v              show each test's own output, not only the failures'
    python3 tools/run_tests.py --list          the test names
    python3 tools/run_tests.py --no-validation without Vulkan's validation layer, any message of which fails a test

Standard library only.
"""

import argparse
import concurrent.futures
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = "engine_tests.exe" if os.name == "nt" else "engine_tests"
GPU_EXE = EXE.replace("engine_tests", "gpu_tests")
LUA_DIR = os.path.join(ROOT, "tests", "lua")
HELPER = "test.lua"  # the helper every Lua test loads, not a test
TIMEOUT_SECONDS = 120
SLOW_SECONDS = 5  # a test that takes longer is flagged SLOW
MAX_DEFAULT_JOBS = 8  # each test opens a window and starts the GPU: more at once only slow each other down


def default_jobs():
    return max(1, min(os.cpu_count() or 1, MAX_DEFAULT_JOBS))


def find_tests(binary, options):
    """(name, command) for the GPU layer's tests, each Lua script, then each C++ case."""
    gpu = os.path.join(os.path.dirname(binary), GPU_EXE)
    tests = [("gpu/headless", [gpu] + options), ("gpu/window", [gpu, "--window"] + options)]
    for name in sorted(os.listdir(LUA_DIR)):
        if name.endswith(".lua") and name != HELPER:
            tests.append(("lua/" + name[:-4], [binary, os.path.join(LUA_DIR, name)] + options))
    # Decoded as UTF-8 whatever the console's code page is (Windows': cp1252, where some bytes do not decode)
    listed = subprocess.run([binary, "--list"], capture_output=True, text=True, encoding="utf-8", errors="replace",
                            timeout=30)
    if listed.returncode != 0:
        sys.exit("engine_tests --list failed:\n" + listed.stdout + listed.stderr)
    for name in listed.stdout.split():
        tests.append(("cpp/" + name, [binary, name] + options))
    return tests


# The display may not be up yet when the first tests start (xvfb on the Linux runners: "x11 not available"). The engine
# then stops at once with this line before running anything: run that test once more after a pause, never a real failure.
NO_DISPLAY_MARKER = "[Window System] Failed to initialize SDL"


def run_test(test, timeout_seconds=TIMEOUT_SECONDS):
    name, passed, seconds, output = run_test_once(test, timeout_seconds)
    if not passed and NO_DISPLAY_MARKER in output:
        time.sleep(2)
        name, passed, retry_seconds, retry_output = run_test_once(test, timeout_seconds)
        seconds += retry_seconds
        output = output + "\n(no display at the first try: ran again)\n" + retry_output
    return name, passed, seconds, output


# For a build with KEEP_SANITIZERS. RmlUi compares a string to longer keywords with memcmp, which stops at the string's
# end: only what is compared is checked. Leaks are not looked for: graphics drivers have their own.
TEST_ENVIRONMENT = dict(os.environ)
TEST_ENVIRONMENT.setdefault("ASAN_OPTIONS", "strict_memcmp=0:detect_leaks=0")
TEST_ENVIRONMENT.setdefault("UBSAN_OPTIONS", "print_stacktrace=1")


def run_test_once(test, timeout_seconds):
    name, command = test
    start = time.time()
    try:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                              timeout=timeout_seconds, env=TEST_ENVIRONMENT)
        output = done.stdout + done.stderr
        passed = done.returncode == 0
        if not passed and done.returncode not in (1,):
            output += "\n(exit code %d: the engine did not get as far as running the test)\n" % done.returncode
    except subprocess.TimeoutExpired as timeout:
        output = (timeout.stdout or b"").decode(errors="replace") if isinstance(timeout.stdout, bytes) else (timeout.stdout or "")
        output += "\n(no result after %d s: hung)\n" % timeout_seconds
        passed = False
    except OSError as error:
        output = "\n(could not start %s: %s)\n" % (command[0], error)
        passed = False
    return name, passed, time.time() - start, output


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("filters", nargs="*", help="run only tests whose name contains one of these")
    parser.add_argument("-j", "--jobs", type=int, default=default_jobs(),
                        help="tests to run at the same time (default: the CPU count, at most %d)" % MAX_DEFAULT_JOBS)
    parser.add_argument("--timeout", type=int, default=TIMEOUT_SECONDS,
                        help="seconds after which a test counts as hung (default %d)" % TIMEOUT_SECONDS)
    parser.add_argument("-v", "--verbose", action="store_true", help="print the output of passing tests too")
    parser.add_argument("--list", action="store_true", help="list the tests and exit")
    parser.add_argument("--binary", default=os.path.join(ROOT, "bin", EXE), help="engine_tests to run")
    parser.add_argument("--no-validation", action="store_true", help="run without Vulkan's validation layer")
    args = parser.parse_args()

    # The engine's output may have characters the console's code page (Windows') cannot print: never fail on them
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="replace")

    if not os.path.exists(args.binary):
        sys.exit("%s is not built: configure with -DKEEP_BUILD_TESTS=ON and build targets engine_tests and gpu_tests" %
                 args.binary)
    tests = find_tests(args.binary, ["--no-validation"] if args.no_validation else [])
    if args.filters:
        tests = [t for t in tests if any(word in t[0] for word in args.filters)]
    if args.list:
        print("\n".join(name for name, _ in tests))
        return 0
    if not tests:
        sys.exit("no test matches")

    started = time.time()
    failed = []
    durations = []

    def report(result):
        name, passed, seconds, output = result
        durations.append((seconds, name))
        flag = "PASS" if passed else "FAIL"
        note = "  SLOW" if passed and seconds > SLOW_SECONDS else ""
        print("%s %-36s %5.1f s%s" % (flag, name, seconds, note), flush=True)
        if not passed or args.verbose:
            # The engine's log lines are long; the failures are the lines that are not log lines
            lines = output.splitlines()
            shown = lines if (args.verbose or len(lines) <= 60) else lines[-60:]
            print("\n".join("    " + line for line in shown), flush=True)
        if not passed:
            failed.append(name)

    # Input tests push mouse and key events at their window: with other test windows open at the same time the
    # window system can send them elsewhere, so they run alone, after the others
    alone = [t for t in tests if "input" in t[0]]
    together = [t for t in tests if "input" not in t[0]]
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        pending = [pool.submit(run_test, t, args.timeout) for t in together]
        for done in concurrent.futures.as_completed(pending):  # reported as each one finishes
            report(done.result())
    for test in alone:
        report(run_test(test, args.timeout))
    print("\n%d tests, %d failed, %.0f s" % (len(tests), len(failed), time.time() - started))
    slowest = sorted(durations, reverse=True)[:3]
    print("slowest: " + ", ".join("%s %.1f s" % (name, seconds) for seconds, name in slowest))
    if failed:
        print("failed: " + ", ".join(failed))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
