#!/usr/bin/env python3
"""Frame times of one or more builds of the engine, measured in alternating rounds so that a slow moment of the
computer falls on every build alike.

    python3 tools/compare_builds.py bin                                  # this build alone
    python3 tools/compare_builds.py build/gl-reference/bin bin           # before and after
    python3 tools/compare_builds.py bin --only stress --scale 2          # four times the pixels
    python3 tools/compare_builds.py bin --json out.json                  # and keep the numbers

Each build is a folder that holds the engine. The cases are the ones of tools/regression.py; the figure of a case is the
median of its rounds, and the spread is how far apart its fastest and slowest rounds were. Run it on an idle computer:
where pgrep exists (not on Windows), it refuses to start while another engine runs. Standard library only.
"""

import argparse
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile

from regression import BIN, CASES

SUMMARY = re.compile(r"\[Benchmark\] \d+ frames \| avg ([\d.]+) ms .*?p50 ([\d.]+) \| p95 ([\d.]+) \| p99 ([\d.]+)")
STAGE = re.compile(r"\[Profile\] ( *)(\S.*?) {2,}([\d.]+) +([\d.]+) +(\S+) +(\S+)\s*$")
ENGINE = "engine.exe" if os.name == "nt" else "engine"


def run(folder, arguments, seconds, profile):
    """One run of a build: its statistics and, with a profile, the milliseconds of each stage (cpu, gpu or None)."""
    command = [os.path.join(folder, ENGINE), *arguments, "--deterministic", "--benchmark", str(seconds)]
    if profile:
        command.append(profile)
    result = subprocess.run(command, cwd=folder, capture_output=True, text=True, timeout=120 + seconds,
                            errors="replace")
    log = result.stdout + result.stderr
    if "[Script]" in log and "file not found" in log:
        raise RuntimeError(f"a script of {' '.join(command)} was not found")
    found = SUMMARY.search(log)
    if not found:
        raise RuntimeError(f"no benchmark in the output of {' '.join(command)} (exit code {result.returncode})")
    numbers = dict(zip(("avg", "p50", "p95", "p99"), map(float, found.groups())))
    stages, path = {}, []
    for line in log.splitlines():
        row = STAGE.search(line)
        if row and row.group(3) != "cpu":
            path = path[:len(row.group(1)) // 2] + [row.group(2)]
            stages["/".join(path)] = (float(row.group(3)), None if row.group(5) == "-" else float(row.group(5)))
    return numbers, stages


def with_scale(arguments, scale, scratch):
    """The case's arguments, drawing at another render scale; None when it runs a script of its own, as only one can."""
    arguments = list(arguments)
    if "--script" in arguments:
        # This checkout's script for every build: a copy of an older build may not have it beside its bin/
        at = arguments.index("--script") + 1
        arguments[at] = os.path.normpath(os.path.join(BIN, arguments[at]))
        return arguments if scale == 1 else None
    if scale == 1:
        return arguments
    path = os.path.join(scratch, "scale.lua")
    with open(path, "w", encoding="utf-8") as file:
        file.write(f"function onStart()\n  engine.setRenderScale({scale})\nend\n")
    return [*arguments, "--script", path]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("builds", nargs="+", help="folders that hold an engine")
    parser.add_argument("--only", nargs="+", action="extend", choices=CASES, metavar="case", help="these cases of tools/regression.py")
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--seconds", type=float, default=1.0, help="measured per run, after a second of warm-up")
    parser.add_argument("--scale", type=float, default=1, help="render scale, 0.5 to 2 (cases with a script of their own are left out)")
    parser.add_argument("--profile", choices=("cpu", "gpu"), help="also write the time of each stage to --json")
    parser.add_argument("--json", help="write every round here")
    options = parser.parse_args()
    if options.rounds < 1:
        parser.error("--rounds must be at least 1")
    if not 0.5 <= options.scale <= 2:
        parser.error("--scale must be from 0.5 to 2, as the engine's is")
    if options.profile and not options.json:
        parser.error("--profile needs --json, where the stages are written")

    running = ""
    if shutil.which("pgrep"):
        running = subprocess.run(["pgrep", "-x", "engine"], capture_output=True, text=True).stdout
    if running.strip():
        sys.exit(f"Another engine is running (process {running.split()[0]}): its work would be measured too")

    folders = [os.path.abspath(folder) for folder in options.builds]
    for folder in folders:
        if not os.path.isfile(os.path.join(folder, ENGINE)):
            sys.exit(f"No engine in {folder}")

    profile = {"cpu": "--profile-cpu", "gpu": "--profile"}.get(options.profile)
    failures = []
    record = {}  # case -> for each build, in the order given, its rounds
    with tempfile.TemporaryDirectory() as scratch:
        cases = {name: with_scale(CASES[name], options.scale, scratch) for name in options.only or CASES}
        left_out = [name for name, arguments in cases.items() if arguments is None]
        if left_out:
            print(f"Left out, as they run a script of their own: {', '.join(left_out)}")
            cases = {name: arguments for name, arguments in cases.items() if name not in left_out}
        for name in cases:
            record[name] = [[] for _ in folders]
        for number in range(options.rounds):
            for name, arguments in cases.items():
                if name not in record:
                    continue  # it failed in an earlier round
                # every other round starts from the last build, so none always runs on the warmer computer
                order = range(len(folders))
                try:
                    for build in order if number % 2 == 0 else reversed(order):
                        numbers, stages = run(folders[build], arguments, options.seconds, profile)
                        record[name][build].append({**numbers, "stages": stages})
                except (RuntimeError, subprocess.TimeoutExpired) as error:  # the other cases are still worth measuring
                    failures.append(f"{name}: {error}")
                    del record[name]

    print(f"{'case':24}" + "".join(f"{'p50':>9}{'spread':>8}{'p99':>9}" for _ in folders) +
          (f"{'p50 ratio':>11}" if len(folders) == 2 else ""))
    for name, builds in record.items():
        line, medians = f"{name:24}", []
        for rounds in builds:
            p50 = [each["p50"] for each in rounds]
            medians.append(statistics.median(p50))
            spread = (max(p50) - min(p50)) / medians[-1]
            line += f"{medians[-1]:9.3f}{spread:8.0%}{statistics.median(each['p99'] for each in rounds):9.3f}"
        if len(folders) == 2:
            line += f"{medians[0] / medians[1]:10.2f}x"
        print(line)

    if options.json:
        with open(options.json, "w", encoding="utf-8") as file:
            json.dump({"builds": folders, "scale": options.scale, "seconds": options.seconds, "cases": record}, file, indent=1)
    if failures:
        sys.exit("Failed, and left out of the table:\n  " + "\n  ".join(failures))


if __name__ == "__main__":
    main()
