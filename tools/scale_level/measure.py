#!/usr/bin/env python3
"""Measures the engine in the scale test level (tools/scale_level/generate.py makes it; bin/engine must be a Release
build and nothing else should be running). The knight runs a loop through the areas by itself (run.lua).

  python3 tools/scale_level/measure.py --bake             # bake the lighting and the cubemaps (once per generate)
  python3 tools/scale_level/measure.py frames             # frame times per part, area streaming on
  python3 tools/scale_level/measure.py frames --all       # the same with every area loaded
  python3 tools/scale_level/measure.py cpu | gpu [--all]  # where the time goes
  python3 tools/scale_level/measure.py memory             # the process's memory in each part (macOS)
Each run takes about a minute and a quarter; one at a time, or they slow each other down. Standard library only.
"""
import argparse
import collections
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BIN = os.path.join(ROOT, "bin")
GAME = os.path.join(ROOT, "examples", "assets", "games", "scale_test")


def run(scene, script, options=(), env=None, on_line=None):
    command = ["./engine", "scene", os.path.join(GAME, "scenes", scene + ".json"), "--script", os.path.join(HERE, script), *options]
    process = subprocess.Popen(command, cwd=BIN, env={**os.environ, **(env or {})}, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, text=True, errors="replace")
    lines = []
    for line in process.stdout:
        lines.append(line.rstrip())
        if on_line:
            on_line(line, process)
    if process.wait() or not any("SCALE done" in line or "SCALE baked" in line for line in lines):
        sys.exit("the engine failed:\n" + "\n".join(lines[-30:]))
    return lines


def bake():
    before = set(glob.glob(os.path.join(ROOT, "assets", "probes", "*", "*.probe")))
    for line in run("all", "bake.lua", ["--deterministic"]):
        if re.search(r"SCALE|Baked|page\(s\)", line):
            print(line.split("] ", 1)[-1])
    made = set(glob.glob(os.path.join(ROOT, "assets", "probes", "*", "*.probe"))) - before
    for path in made:  # the engine writes them to its own assets; they belong with the level
        shutil.move(path, os.path.join(GAME, "probes", os.path.basename(path)))
        try:
            os.rmdir(os.path.dirname(path))
            os.rmdir(os.path.join(ROOT, "assets", "probes"))
        except OSError:
            pass  # others are there


def percentile(values, share):
    values = sorted(values)
    return values[int(share * (len(values) - 1))]


def frames(rows, log):
    parts, events = collections.OrderedDict(), []
    index = {}
    for row in rows:
        if row[0] == "frame":
            parts.setdefault(row[2], []).append(float(row[3]))
            index[int(row[1])] = float(row[3])
        elif row[0] == "event":
            events.append((int(row[1]), row[2]))
    everything = [ms for part in parts.values() for ms in part]
    print(f"{'part':<18}{'frames':>8}{'avg':>8}{'p50':>8}{'p95':>8}{'p99':>8}{'max':>8}{'>11.1':>7}{'>16.7':>7}   (ms)")
    for name, part in [*parts.items(), ("whole run", everything)]:
        print(f"{name:<18}{len(part):>8}{sum(part) / len(part):>8.2f}{percentile(part, .5):>8.2f}{percentile(part, .95):>8.2f}"
              f"{percentile(part, .99):>8.2f}{max(part):>8.2f}{sum(ms > 11.1 for ms in part):>7}{sum(ms > 16.7 for ms in part):>7}")
    capped = sum(ms >= 249.9 for ms in everything)
    if capped:
        print(f"{capped} frame(s) reached the engine's 250 ms cap and took longer than shown: `cpu` gives their real time")
    print("\nevents (the worst frame within 10 frames of each):")
    for frame, what in events:
        near = max((index.get(i, 0) for i in range(frame - 10, frame + 11)), default=0)
        print(f"  frame {frame:>6} {what:<28} {near:.2f} ms")
    worst = sorted(index, key=index.get)[-12:][::-1]
    print("worst frames: " + ", ".join(f"{i}: {index[i]:.1f}" for i in worst))
    for line in log:
        if "[Streaming]" in line and ("loaded:" in line):
            print("  " + re.sub(r"^.*scenes/", "", line))


def profile(rows, column):
    sums, counts, order = collections.defaultdict(float), collections.Counter(), []
    parts = []
    for row in rows:
        if row[0] != "profile":
            continue
        _, part, path = row[:3]
        value = float(row[column])
        if part not in parts:
            parts.append(part)
        if path not in order:
            order.append(path)
        if value >= 0:
            sums[path, part] += value
            counts[path, part] += 1
    print(f"{'ms per frame':<34}" + "".join(f"{p[:11]:>12}" for p in parts))
    for path in order:
        values = [sums[path, p] / counts[path, p] if counts[path, p] else None for p in parts]
        if max((v or 0) for v in values) < 0.05:
            continue
        name = "  " * path.count("/") + path.rsplit("/", 1)[-1]
        print(f"{name:<34}" + "".join(f"{v:>12.2f}" if v is not None else f"{'-':>12}" for v in values))


def spikes(rows):
    found = collections.OrderedDict()
    for row in rows:
        if row[0] == "spike" and float(row[3]) >= 2:
            found.setdefault(row[1], []).append((row[2], float(row[3])))
    for what, stages in found.items():
        print(f"\nworst CPU ms from 100 frames before to 20 after: {what}")
        for path, ms in stages:
            print("  " * (path.count("/") + 1) + f"{path.rsplit('/', 1)[-1]}: {ms:.1f}")


def memory_reader():
    def read(line, process):
        if "SCALE segment" in line or "SCALE done" in line:
            text = subprocess.run(["footprint", str(process.pid)], capture_output=True, text=True).stdout
            total = re.search(r"Footprint:\s*([\d.]+ \w+)", text)
            graphics = [re.sub(r"\s+", " ", l.strip()) for l in text.splitlines() if re.search(r"IOAccel|IOSurface|MALLOC_LARGE", l)]
            print(f"{line.split('SCALE ')[1].strip():<28} total {total.group(1) if total else '?':<10} " + " | ".join(graphics[:4]),
                  flush=True)
    return read


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("what", nargs="?", choices=["frames", "cpu", "gpu", "memory"])
    parser.add_argument("--bake", action="store_true")
    parser.add_argument("--all", action="store_true", help="every area loaded, no streaming")
    parser.add_argument("--option", action="append", default=[], help="another option for the engine")
    options = parser.parse_args()
    if options.bake:
        bake()
    if not options.what:
        return
    if options.what == "memory" and not shutil.which("footprint"):
        sys.exit("memory needs macOS's footprint")
    csv = os.path.join(tempfile.mkdtemp(prefix="scale_"), "run.csv")
    env = {"SCALE_OUT": csv}
    if options.what in ("cpu", "gpu"):
        env["SCALE_PROFILE"] = options.what
    # --benchmark is what turns vsync off; run.lua quits long before it ends
    log = run("all" if options.all else "scale", "run.lua", ["--benchmark", "900", *options.option], env,
              memory_reader() if options.what == "memory" else None)
    with open(csv) as f:
        rows = [line.rstrip("\n").split(",") for line in f]
    print(f"{'all areas loaded' if options.all else 'streaming'}, {[r[1] + ' x ' + r[2] for r in rows if r[0] == 'resolution']}, {csv}")
    if options.what == "frames":
        frames(rows, log)
    elif options.what in ("cpu", "gpu"):
        profile(rows, 3 if options.what == "cpu" else 4)
        if options.what == "cpu":
            spikes(rows)
    for line in log:
        if re.search(r" (ERR|WRN) ", line):
            print("  " + line[20:260])


if __name__ == "__main__":
    main()
