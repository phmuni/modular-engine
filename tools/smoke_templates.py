#!/usr/bin/env python3
"""Creates a project of each kind with the launcher, runs its game and drives its screens.

The projects are the ones the launcher makes: in Lua and with C++ too, each as the example game and as an empty project.
The empty one with C++ is made in Lua and gets its C++ from `launcher --add-cpp`. What that keeps and refuses is
checked first, and what `launcher --export` makes, with nothing built. Every game runs with --deterministic and `--script tools/smoke/<example|empty>.lua`, which plays it
the way a player would, by clicking the buttons of its documents (ui.click): the example games go main menu -> Options
-> Back -> Play -> pause menu (Options, Resume) -> game over (Try again, Main menu) -> Play; the empty ones open the
pause menu, visit Options and Resume. Space Aliens (a Lua game under examples/assets/games/aliens, started with `bin/engine aliens`)
is played the same way by tools/smoke/aliens.lua, after the projects. A game fails the test when it exits with an error, hangs (timeout), logs an
error (ERR or FTL lines, which include script errors) or never reaches the script's "SMOKE OK" line.

Before it is played, each project is made to look like one of an older engine and brought back with `launcher --update`.

The projects with C++ are built against this checkout first (the same cmake calls as CI: a full engine build in
the project's own build folder, so it takes minutes). A folder that already holds the project is used as it is: CI's
"Create a project of each kind" and "Build the C++ game" steps leave theirs in $RUNNER_TEMP, and one that is
built (bin/<Name> exists) is not built again.

    python3 tools/smoke_templates.py                      all four, built into a temporary folder
    python3 tools/smoke_templates.py --cpp none           only the Lua projects (seconds)
    python3 tools/smoke_templates.py --cpp examples       skip the empty C++ project's build
    python3 tools/smoke_templates.py LuaGame CppGame      only these (LuaGame CppGame EmptyLua EmptyCpp Aliens)
    python3 tools/smoke_templates.py --work-dir ~/smoke   keep the projects there (reused by the next run)
    python3 tools/smoke_templates.py --cmake-arg=-DCPM_SDL_SOURCE=... --cmake-arg=...   for the cmake of C++ projects

It needs a display and Vulkan 1.3 like the tests: on a machine without a screen,
`xvfb-run -a -s "-screen 0 1280x720x24" python3 tools/smoke_templates.py`. bin/launcher and the engine's other
binaries must be built. Standard library only.
"""

import argparse
import json
import os
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "bin")
SCRIPTS = os.path.join(ROOT, "tools", "smoke")
EXE_SUFFIX = ".exe" if os.name == "nt" else ""
RUN_TIMEOUT_SECONDS = 120
OK_LINE = "SMOKE OK"

# (folder and program name, launcher kind, empty project)
PROJECTS = [
    ("LuaGame", "lua", False),
    ("CppGame", "cpp", False),
    ("EmptyLua", "lua", True),
    ("EmptyCpp", "cpp", True),
]

ALIENS = "Aliens"  # the engine's example game, run from bin/engine rather than a project of its own


def run(command, **options):
    return subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", **options)


def tail(text, lines=25):
    return "\n".join(text.strip().splitlines()[-lines:])


def launcher(*arguments, env):
    """Runs the launcher with a command; what it printed, or an error when it failed."""
    program = os.path.join(BIN, "launcher", "launcher" + EXE_SUFFIX)
    done = run([program, *arguments], env=env, timeout=1800)
    if done.returncode != 0:
        raise RuntimeError(f"launcher {arguments[0]} failed:\n" + tail(done.stdout + done.stderr))
    return done.stdout


def text_of(path):
    with open(path, encoding="utf-8") as file:
        return file.read()


def contents(folder):
    """Every file of a project but the ones its bin/ holds, with what is in it; its MCP port left out."""
    files = {}
    for where, folders, names in os.walk(folder):
        if where == folder and "bin" in folders:
            folders.remove("bin")
        for name in names:
            path = os.path.join(where, name)
            with open(path, "rb") as file:
                files[os.path.relpath(path, folder)] = re.sub(rb"127\.0\.0\.1:\d+", b"", file.read())
    return files


def check_add_cpp(work_dir, env):
    """What `launcher --add-cpp` keeps, refuses and says. Nothing is built."""
    folder = os.path.join(work_dir, "AddCpp")
    launcher("--create", folder, "lua", env=env)
    agents = os.path.join(folder, "AGENTS.md")
    ignored = os.path.join(folder, ".gitignore")
    for path, line in ((agents, "Our own rule.\n"), (ignored, "notes.txt")):  # no newline at the end of the second
        with open(path, "a", encoding="utf-8") as file:
            file.write(line)
    before = contents(folder)

    def refused(why):
        try:
            launcher("--add-cpp", folder, env=env)
        except RuntimeError as error:
            if why not in str(error):
                raise RuntimeError(f"--add-cpp did not say \"{why}\": {error}") from error
        else:
            raise RuntimeError(f"--add-cpp went on, with \"{why}\"")

    os.mkdir(os.path.join(folder, "src"))
    refused("is in the way")
    os.rmdir(os.path.join(folder, "src"))
    project = os.path.join(folder, "project.json")
    named = text_of(project)
    with open(project, "w", encoding="utf-8") as file:
        file.write(named.replace("AddCpp", "Add C++"))
    refused("letters, digits and _ only")
    with open(project, "w", encoding="utf-8") as file:
        file.write(named)
    if os.name != "nt" and os.geteuid() != 0:  # a failure half way, after src/ was made: the folder for bin/ is locked
        locked = os.path.join(folder, "bin")
        os.chmod(locked, 0o555)
        try:
            refused("is in use")
        finally:
            os.chmod(locked, 0o755)
    if contents(folder) != before:
        raise RuntimeError("--add-cpp changed a project it refused")

    if "AGENTS.md is not the one this engine makes" not in launcher("--add-cpp", folder, env=env):
        raise RuntimeError("--add-cpp did not say that it kept the changed AGENTS.md")
    after = contents(folder)
    added = sorted(after.keys() - before.keys())
    if added != ["CMakeLists.txt", os.path.join("src", "main.cpp")]:
        raise RuntimeError(f"--add-cpp added {added}")
    changed = [name for name in before if after.get(name) != before[name]]
    if changed != [".gitignore"] or text_of(ignored).splitlines() != ["bin/cache/", "notes.txt", "build/", "bin/"]:
        raise RuntimeError(f"--add-cpp changed {changed}; .gitignore is {text_of(ignored).splitlines()}")
    refused("has C++ already")
    shutil.rmtree(folder)

    # What it gives an empty project is what --create gives at once. The README is the developer's from the start; the
    # .gitignore keeps the line of the Lua project
    launcher("--create", folder, "cpp", "--empty", env=env)
    at_once = contents(folder)
    shutil.rmtree(folder)
    launcher("--create", folder, "lua", "--empty", env=env)
    launcher("--add-cpp", folder, env=env)
    later = contents(folder)
    shutil.rmtree(folder)
    differ = {path for path in at_once.keys() | later.keys() if at_once.get(path) != later.get(path)}
    if differ != {"README.md", ".gitignore"}:
        raise RuntimeError(f"--add-cpp and --create cpp do not give the same: {sorted(differ)}")


def check_for_players(game, name):
    """An exported game (its folder or .app) has nothing of the developer's: no path of this computer in its program,
    no hidden files or leftovers of a run, no manifest of Vulkan's validation layer."""
    program = os.path.join(game, "Contents/MacOS" if sys.platform == "darwin" else "bin", name + EXE_SUFFIX)
    with open(program, "rb") as file:
        code = file.read()
    for path in {ROOT, os.path.expanduser("~")}:
        for spelled in {path + os.sep, path.replace("\\", "/") + "/"}:
            if len(path) > 1 and spelled.encode() in code:
                raise RuntimeError(f"{program} has the path {spelled} in it")
    for folder, folders, files in os.walk(game):
        for file in folders + files:
            if file.startswith(".") or file in ("cache", "layers") or file.endswith((".ini", ".bmp", ".log", ".tmp")):
                raise RuntimeError(f"the exported game has {os.path.join(folder, file)}")
    if sys.platform == "darwin":
        with open(os.path.join(game, "Contents", "Info.plist"), "rb") as file:
            plist = plistlib.load(file)
        if plist["CFBundleExecutable"] != name or not re.fullmatch(r"[A-Za-z0-9.-]+", plist["CFBundleIdentifier"]):
            raise RuntimeError(f"the exported app's Info.plist is {plist}")


def check_exported_runs(folder, output, env):
    """An exported game whose script changes the scene and prints: it runs with nothing in its log, and closes when it is
    asked to (the editor's question about unsaved changes held it open)."""
    with open(os.path.join(folder, "assets", "scripts", "game.lua"), "w", encoding="utf-8") as file:
        file.write('function onStart()\n  engine.setSkyColor(vec3(1, 0, 0))\n  engine.create("Box", { model = "box" })\n'
                   '  print("for the developer")\nend\n')
    launcher("--export", folder, output, env=env)
    game = os.path.join(output, "ExportMe.app/Contents/MacOS" if sys.platform == "darwin" else "ExportMe/bin", "ExportMe")
    playing = subprocess.Popen([game], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
    try:
        time.sleep(8)  # an SDL program takes SIGTERM as its window closed; Windows has no such signal
        if playing.poll() is not None:
            raise RuntimeError("the exported game ended by itself:\n" + tail(playing.stdout.read()))
        playing.terminate()
        said, _ = playing.communicate(timeout=20)
    except subprocess.TimeoutExpired as error:
        raise RuntimeError("the exported game does not close") from error
    finally:
        playing.kill()
        playing.wait()
    if playing.returncode != 0:
        raise RuntimeError(f"the exported game ended with {playing.returncode}:\n" + tail(said))
    if "for the developer" in said or " INF " in said:
        raise RuntimeError("the exported game's log has the developer's lines:\n" + tail(said))


def check_export(work_dir, env):
    """A Lua project exported for players: project.json goes with it, its developer's tools off, and the name that is
    not a file's is not used for the folder the export replaces."""
    folder, output = os.path.join(work_dir, "ExportMe"), os.path.join(work_dir, "exported")
    launcher("--create", folder, "lua", "--empty", env=env)
    project = os.path.join(folder, "project.json")
    for hidden in (".DS_Store", ".vscode/settings.json"):
        os.makedirs(os.path.dirname(os.path.join(folder, "assets", hidden)), exist_ok=True)
        open(os.path.join(folder, "assets", hidden), "w").close()
    os.makedirs(output)
    with open(os.path.join(output, "keep.txt"), "w", encoding="utf-8") as file:
        file.write("not the export's")
    for name in ("Tom & Jerry", "ExportMe", "..", ""):
        with open(project, encoding="utf-8") as file:
            settings = json.load(file)
        with open(project, "w", encoding="utf-8") as file:
            json.dump(dict(settings, name=name), file)
        launcher("--export", folder, output, env=env)
        made = sorted(os.listdir(output))
        named = name if name.startswith("Tom") else "ExportMe"
        game = named + (".app" if sys.platform == "darwin" else "")
        if made != sorted([game, "keep.txt"]):
            raise RuntimeError(f"the export of a project named {name!r} left {made}")
        check_for_players(os.path.join(output, game), named)
        if named != "ExportMe":
            shutil.rmtree(os.path.join(output, game))
    inside = os.path.join(output, game, *(["Contents"] if sys.platform == "darwin" else []), "project.json")
    with open(inside, encoding="utf-8") as file:
        exported = json.load(file)
    if exported.get("developerTools") is not False or exported.get("scene") != "scenes/level.json" \
            or exported.get("name") != "ExportMe":
        raise RuntimeError(f"the exported project.json is {exported}")
    if sys.platform != "win32":
        check_exported_runs(folder, output, env)

    # Only an earlier export is replaced: neither another folder of that name, nor the project (exported to its parent)
    shutil.rmtree(os.path.join(output, game))
    os.makedirs(os.path.join(output, game))
    with open(os.path.join(output, game, "keep.txt"), "w", encoding="utf-8") as file:
        file.write("not an export")
    before = contents(folder)
    for where in (output, *([] if sys.platform == "darwin" else [work_dir]), os.path.join(folder, "assets")):
        try:
            launcher("--export", folder, where, env=env)
        except RuntimeError as error:
            if "choose another folder" not in str(error):
                raise
        else:
            raise RuntimeError(f"the export to {where} went on")
    if contents(folder) != before or os.listdir(os.path.join(output, game)) != ["keep.txt"]:
        raise RuntimeError("an export that was refused changed what was there")
    shutil.rmtree(folder)
    shutil.rmtree(output)


LAUNCHER_CHECKS = {"--add-cpp": check_add_cpp, "--export": check_export}


def create(name, kind, empty, work_dir, env):
    folder = os.path.join(work_dir, name)
    if os.path.isdir(folder) and os.listdir(folder):
        return folder
    if kind == "cpp" and empty:
        launcher("--create", folder, "lua", "--empty", env=env)
        launcher("--add-cpp", folder, env=env)
    else:
        launcher("--create", folder, kind, *(["--empty"] if empty else []), env=env)
    # The project's name replaces the template's placeholder everywhere, the menus' titles too
    for root, _, files in os.walk(os.path.join(folder, "assets")):
        for file in files:
            if file.endswith((".rml", ".rcss", ".json", ".lua")):
                with open(os.path.join(root, file), encoding="utf-8", errors="replace") as text:
                    if "MyGame" in text.read():
                        raise RuntimeError(f"launcher --create left the placeholder MyGame in {file}")
    # The instructions for AI assistants: AGENTS.md for the project's kind, named after the game,
    # and CLAUDE.md importing it
    agents = os.path.join(folder, "AGENTS.md")
    if not os.path.exists(agents) or not os.path.exists(os.path.join(folder, "CLAUDE.md")):
        raise RuntimeError(f"launcher --create made no AGENTS.md / CLAUDE.md in {folder}")
    with open(agents, encoding="utf-8") as text:
        instructions = text.read()
    expected = {"lua": "**Lua 5.4**", "cpp": "**C++ and Lua 5.4**"}[kind]
    if "MyGame" in instructions or name not in instructions or expected not in instructions:
        raise RuntimeError(f"AGENTS.md in {folder} is not the {kind} one named {name}")
    # And the settings that point Claude Code, VS Code and Cursor at the open editor's MCP server, all on the port the
    # launcher picked for this project
    ports = set()
    for config in (".mcp.json", os.path.join(".vscode", "mcp.json"), os.path.join(".cursor", "mcp.json")):
        path = os.path.join(folder, config)
        if not os.path.exists(path):
            raise RuntimeError(f"launcher --create made no {config} in {folder}")
        with open(path, encoding="utf-8") as text:
            found = re.findall(r"http://127\.0\.0\.1:(\d+)/mcp", text.read())
        if not found:
            raise RuntimeError(f"{config} in {folder} does not point at the editor's MCP server")
        ports.update(found)
    if len(ports) != 1 or not 21000 <= int(next(iter(ports))) < 30000:
        raise RuntimeError(f"the MCP settings in {folder} do not share one project port: {sorted(ports)}")
    return folder


def build(folder, name, cmake_args, jobs):
    if os.path.exists(os.path.join(folder, "bin", name + EXE_SUFFIX)):
        return
    build_dir = os.path.join(folder, "build")
    configured = run(["cmake", "-S", folder, "-B", build_dir, "-DCMAKE_BUILD_TYPE=Release", *cmake_args])
    if configured.returncode != 0:
        raise RuntimeError("cmake configure failed:\n" + tail(configured.stdout + configured.stderr))
    built = run(["cmake", "--build", build_dir, "--config", "Release", "--parallel", str(jobs)])
    if built.returncode != 0:
        raise RuntimeError("cmake build failed:\n" + tail(built.stdout + built.stderr))
    if not os.path.exists(os.path.join(folder, "bin", name + EXE_SUFFIX)):
        raise RuntimeError(f"the build left no bin/{name}{EXE_SUFFIX}")


def age_and_update(folder, name, kind, env):
    """Makes the project look like one of an older engine and brings it back with `launcher --update`; the problems
    found: the engine's part has to come back, and the game's to stay as it was."""
    program = os.path.join(folder, "bin", name + EXE_SUFFIX)
    types = os.path.join(folder, "types", "engine.lua")
    cmake = os.path.join(folder, "CMakeLists.txt")

    def write(path, text):
        with open(path, "w", encoding="utf-8") as file:
            file.write(text)

    for changed in ("AGENTS.md", os.path.join("assets", "game.json")):  # the developer's own changes
        write(os.path.join(folder, changed), text_of(os.path.join(folder, changed)) + "\n")

    def of_the_game():
        files = [os.path.join(folder, name) for name in ("project.json", "README.md", "AGENTS.md", "CLAUDE.md", ".mcp.json")]
        for part in ("assets", "src"):
            for where, _, names in os.walk(os.path.join(folder, part)):
                files += [os.path.join(where, name) for name in names]
        contents = {}
        for path in files:
            if os.path.exists(path):
                with open(path, "rb") as file:
                    contents[path] = file.read()
        return contents

    before = of_the_game()
    if kind == "lua":
        write(program, "an old runner")
    else:  # an engine at a place that is gone
        write(cmake, re.sub(r'set\(KEEP_DIR "[^"]*"', 'set(KEEP_DIR "/gone/keep"', text_of(cmake)))
    write(types, "-- old\n")
    os.remove(os.path.join(folder, ".luarc.json"))

    launcher("--update", folder, env=env)
    after = of_the_game()
    problems = [f"--update changed {path}" for path in sorted(before.keys() | after.keys()) if before.get(path) != after.get(path)]
    if not os.path.exists(program) or os.path.getsize(program) < 100000:
        problems.append(f"--update put no program in {program}")
    if kind != "lua" and "/gone/" in text_of(cmake):
        problems.append("--update left CMakeLists.txt pointing at the old engine")
    if text_of(types) != text_of(os.path.join(ROOT, "templates", "common", "lua", "types", "engine.lua")):
        problems.append("--update left the old types/engine.lua")
    if not os.path.exists(os.path.join(folder, ".luarc.json")):
        problems.append("--update did not add the missing .luarc.json")
    return problems


def play(folder, name, empty, env):
    """Runs the game with the driver script; returns the problems found (empty when it passed)."""
    script = os.path.join(SCRIPTS, "empty.lua" if empty else "example.lua")
    program = os.path.join(folder, "bin", name + EXE_SUFFIX)
    return check_run([program, "--deterministic", "--script", script], os.path.join(folder, "bin"), env)


def check_run(command, cwd, env):
    """Runs a game with its driver script; the problems found: a bad exit, a hang, errors logged, no "SMOKE OK"."""
    try:
        done = run(command, cwd=cwd, env=env, timeout=RUN_TIMEOUT_SECONDS)
    except subprocess.TimeoutExpired as hang:
        log = (hang.stdout or b"") + (hang.stderr or b"")
        log = log.decode("utf-8", "replace") if isinstance(log, bytes) else log
        return [f"hung: no exit after {RUN_TIMEOUT_SECONDS} s", tail(log, 10)]
    log = done.stdout + done.stderr  # the engine logs to stderr
    problems = []
    if done.returncode != 0:
        problems.append(f"exit code {done.returncode}")
    problems += [line.strip() for line in log.splitlines() if " ERR " in line or " FTL " in line]
    if OK_LINE not in log:
        problems.append(f'the script never reached "{OK_LINE}"; the end of the log:\n' + tail(log, 15))
    return problems


def play_aliens(env):
    """Runs `engine aliens` with tools/smoke/aliens.lua; returns the problems found."""
    program = os.path.join(BIN, "engine" + EXE_SUFFIX)
    if not os.path.exists(program):
        return ["bin/engine is not built (cmake --build build)"]
    return check_run([program, "aliens", "--deterministic", "--script", os.path.join(SCRIPTS, "aliens.lua")], BIN, env)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("projects", nargs="*", metavar="PROJECT", help="only these (default: all of them)")
    parser.add_argument("--cpp", choices=("all", "examples", "none"), default="all",
                        help="which projects with C++ to build and run (default: all)")
    parser.add_argument("--work-dir", help="where the projects are made (default: a temporary folder)")
    parser.add_argument("--cmake-arg", action="append", default=[], help="an extra argument for the cmake of C++ projects")
    parser.add_argument("-j", "--jobs", type=int, default=max(1, min((os.cpu_count() or 1) - 2, 8)), help="parallel compile jobs")
    options = parser.parse_args()

    known = [name for name, _, _ in PROJECTS] + [ALIENS]
    for name in options.projects:
        if name not in known:
            sys.exit(f"unknown project {name} (one of {', '.join(known)})")
    chosen = [p for p in PROJECTS if not options.projects or p[0] in options.projects]
    aliens = not options.projects or ALIENS in options.projects
    if not options.projects:
        if options.cpp == "none":
            chosen = [p for p in chosen if p[1] == "lua"]
        elif options.cpp == "examples":
            chosen = [p for p in chosen if p[1] == "lua" or not p[2]]
    if not os.path.exists(os.path.join(BIN, "launcher", "launcher" + EXE_SUFFIX)):
        sys.exit("bin/launcher/launcher is not built (cmake --build build)")

    env = dict(os.environ, SMOKE_DIR=SCRIPTS)
    # The launcher adds what it creates to its project list: keep these out of the real one where it is configurable
    scratch = tempfile.mkdtemp(prefix="smoke-prefs-")
    env["XDG_DATA_HOME"] = scratch
    work_dir = options.work_dir or tempfile.mkdtemp(prefix="smoke-templates-")
    os.makedirs(work_dir, exist_ok=True)

    # Where XDG_DATA_HOME does not apply (macOS, Windows), the launcher writes to the real list: put it back afterwards
    listed = launcher_list()
    saved = open(listed, "rb").read() if listed and os.path.exists(listed) else None
    try:
        return run_all(chosen, aliens, options, work_dir, env)
    finally:
        if listed and saved is not None:
            with open(listed, "wb") as file:
                file.write(saved)
        elif listed and os.path.exists(listed):
            os.remove(listed)


def launcher_list():
    """The launcher's project list (SDL_GetPrefPath("Keep", "launcher")) on macOS and Windows."""
    if sys.platform == "darwin":
        return os.path.expanduser("~/Library/Application Support/Keep/launcher/projects.json")
    if os.name == "nt" and os.environ.get("APPDATA"):
        return os.path.join(os.environ["APPDATA"], "Keep", "launcher", "projects.json")
    return None


def run_all(chosen, aliens, options, work_dir, env):
    failures = []
    total = time.time()
    if not options.projects:
        for name, check in LAUNCHER_CHECKS.items():
            try:
                check(work_dir, env)
                print(f"{name:12} ok")
            except Exception as error:
                failures.append(name)
                print(f"{name:12} FAIL\n    " + str(error).replace("\n", "\n    "))
    for name, kind, empty in chosen:
        print(f"{name:12}", end=" ", flush=True)
        start = time.time()
        try:
            folder = create(name, kind, empty, work_dir, env)
            built = time.time()
            if kind != "lua":
                build(folder, name, options.cmake_arg, options.jobs)
            built_seconds = time.time() - built
            problems = age_and_update(folder, name, kind, env) or play(folder, name, empty, env)
        except Exception as error:  # a failed creation or build is this project's failure, the others still run
            problems = [str(error)]
            built_seconds = 0.0
        note = f"(build {built_seconds:.0f} s, " if kind != "lua" else "("
        print(("ok   " if not problems else "FAIL ") + note + f"total {time.time() - start:.1f} s)")
        if problems:
            failures.append(name)
            for problem in problems:
                print("    " + problem.replace("\n", "\n    "))
    if aliens:
        print(f"{ALIENS:12}", end=" ", flush=True)
        start = time.time()
        problems = play_aliens(env)
        print(("ok   " if not problems else "FAIL ") + f"(total {time.time() - start:.1f} s)")
        if problems:
            failures.append(ALIENS)
            for problem in problems:
                print("    " + problem.replace("\n", "\n    "))
    count = len(chosen) + (1 if aliens else 0) + (0 if options.projects else len(LAUNCHER_CHECKS))
    print(f"{count - len(failures)}/{count} passed in {time.time() - total:.1f} s (projects in {work_dir})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
