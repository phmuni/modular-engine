#!/usr/bin/env python3
"""Writes the API reference in docs/api from the code's own comments: the Lua pages from the editor definitions
(templates/common/lua/types/engine.lua), the C++ pages from the public part of the game API's headers. Needs no build.

    python3 tools/generate_api_docs.py            # writes docs/api
    python3 tools/generate_api_docs.py --check    # fails when docs/api is not what the code gives
"""
import argparse
import re
import sys
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parent.parent
OUTPUT = ENGINE_DIR / "docs" / "api"
LUA_DEFINITIONS = "templates/common/lua/types/engine.lua"
NOTE = "<!-- Written by tools/generate_api_docs.py from {source}: edit the comments there, not this file. -->"

# C++ page -> (what it is, [(header, class or struct)...]). The first one names the page's subject.
CPP_PAGES = {
    "App": ("The game's own class: what the engine calls", [("src/engine/app.h", "App")]),
    "Project": ("`project.json` as C++ sees it, and `runProject`, a game's `main`",
                [("src/engine/project.h", "ProjectFile"), ("src/engine/project.h", "ProjectApp")]),
    "Engine": ("Start-up, scenes, entities and components, and the way to everything below",
               [("src/engine/engine.h", "Engine"), ("src/engine/engine.h", "EntityBuilder")]),
    "GameEntity": ("One entity: transform, looks, physics, animation, combat (Lua: `Entity`)",
                   [("src/engine/gameEntity.h", name)
                    for name in ("GameEntity", "EntityDesc", "SocketDesc", "SightOptions", "SweepHit")]),
    "GameCamera": ("`engine.camera()`: follow, lock-on, shake", [("src/engine/gameCamera.h", "GameCamera")]),
    "GameGraphics": ("`engine.graphics()`: sky, fog, antialiasing, render scale",
                     [("src/engine/gameGraphics.h", "GameGraphics")]),
    "GameInput": ("`engine.input()`: keys, mouse, gamepads, actions",
                  [("src/engine/gameInput.h", "GameInput"), ("src/systems/app/inputBinding.h", "InputBinding"),
                   ("src/systems/app/controlMap.h", "InputControl")]),
    "GameNavigation": ("`engine.navigation()`: the walkable map and paths",
                       [("src/engine/gameNavigation.h", "GameNavigation"),
                        ("src/systems/scene/navigationSystem.h", "NavigationSettings")]),
    "GamePhysics": ("`engine.physics()`: rays, contacts, gravity, collision layers",
                    [("src/engine/gamePhysics.h", "GamePhysics"),
                     ("src/foundation/collisionLayers.h", "CollisionLayers")]),
    "GameSave": ("`engine.save()`: saved values and slots", [("src/engine/gameSave.h", "GameSave")]),
    "GameSound": ("`engine.sound()`: effects and music", [("src/engine/gameSound.h", "GameSound")]),
    "GameStreaming": ("`engine.streaming()`: worlds loaded by distance",
                      [("src/engine/gameStreaming.h", "GameStreaming")]),
    "GameTime": ("`engine.time()`: timers, pause, slow motion", [("src/engine/gameTime.h", "GameTime")]),
    "GameTween": ("`engine.tween()`: values animated over time", [("src/engine/gameTween.h", "GameTween")]),
    "GameUI": ("`engine.ui()`: documents, menus, the HUD",
               [("src/engine/gameUI.h", "GameUI"), ("src/engine/menu.h", "Menu"), ("src/engine/menu.h", "MenuOptions")]),
    "PlayerSettings": ("`engine.settings()`: the player's options",
                       [("src/engine/playerSettings.h", "PlayerSettings")]),
}

# Component structs left out of the components page: the engine's own bookkeeping, not something a game sets
INTERNAL_COMPONENTS = {"Particle", "TrailPoint", "TerrainData", "Hit", "CharacterCapsule", "NavLinkArc", "LadderWay", "LadderPlace", "PrefabPart",
                       "PrefabInstance", "SaveId"}


# Text ---------------------------------------------------------------------------------------------------------------


def escape(text):
    """Markdown for a plain comment: what looks like HTML or emphasis is text, except inside `code`."""
    parts = re.split(r"(`[^`]*`)", text)
    return "".join(p if p.startswith("`") else p.replace("<", "&lt;").replace("*", "\\*") for p in parts)


def prose(lines):
    """Comment lines (without their marker) as Markdown: paragraphs, lists, and indented lines as code."""
    out, paragraph, code = [], [], []

    def flush():
        if paragraph:
            out.append(escape(" ".join(paragraph)))
            paragraph.clear()
        if code:
            indent = min(len(l) - len(l.lstrip()) for l in code)
            out.append("```\n" + "\n".join(l[indent:] for l in code) + "\n```")
            code.clear()

    fenced = False
    for line in lines:
        text = line[1:] if line.startswith(" ") else line
        if text.startswith("```"):
            if not fenced:
                flush()
                out.append(text)
            else:
                out[-1] += "\n" + text
            fenced = not fenced
        elif fenced:
            out[-1] += "\n" + text
        elif not text.strip():
            flush()
        elif re.match(r"\s{2,}\S", text):
            if paragraph:
                flush()
            code.append(text)
        else:
            if code or re.match(r"[-*] ", text):
                flush()
            paragraph.append(text.strip())
    flush()
    joined = "\n\n".join(out)
    return re.sub(r"(^|\n)(\\?[-*] [^\n]*)\n\n(?=\\?[-*] )", r"\1\2\n", joined)


def cell(text):
    return escape(text).replace("|", "\\|")


# Lua ----------------------------------------------------------------------------------------------------------------


def code_cell(text):
    return "`" + text.replace("|", "\\|") + "`"


def split_type(text):
    """("type", "description") of what follows a @param or @field name: a type ends at a space outside brackets."""
    depth, i, quoted = 0, 0, False
    while i < len(text):
        c = text[i]
        if c == '"':
            quoted = not quoted
        elif not quoted and c in "([{<":
            depth += 1
        elif not quoted and c in ")]}>":
            depth -= 1
        elif c == " " and not quoted and depth == 0 and text[i - 1] not in ":,|" and text[i + 1:i + 2] != "|":
            break
        i += 1
    return text[:i], text[i + 1:].strip()


def lua_blocks(text):
    """The definitions file as [(section, doc lines, tags, code line)]; tags are the ---@ and ---| lines in order."""
    section, doc, tags, blocks = "", [], [], []

    def flush(code):
        if section and (doc or tags or code):
            blocks.append((section, list(doc), list(tags), code))
        doc.clear()
        tags.clear()

    for line in text.splitlines():
        if match := re.match(r"-- (\S.*?) -{5,}$", line):
            flush("")
            section = match[1]
        elif line.startswith("---@"):
            tags.append(line[4:])
        elif line.startswith("---|"):
            tags.append("|" + line[4:])
        elif line.startswith("---"):
            doc.append(line[3:])
        elif line.startswith("--") or not section:
            flush("")
        else:
            flush(line.strip())
    flush("")
    return blocks


def lua_fields(tags):
    rows = []
    for tag in tags:
        if match := re.match(r"field\s+(\[[^\]]+\]|\w+)(\?)?\s+(.*)", tag):
            kind, text = split_type(match[3])
            optional = " (optional)" if match[2] else ""
            rows.append(f"| `{match[1]}` | {code_cell(kind)}{optional} | {cell(text)} |")
    return ["| Field | Type | |\n| --- | --- | --- |\n" + "\n".join(rows)] if rows else []


def lua_shape(name, tag):
    """`---@operator add(vec3): vec3` and `---@overload fun(v: number): vec3` as they are written in a script."""
    if match := re.match(r"operator (\w+)(?:\((.*)\))?: (.*)", tag):
        sign = {"add": "+", "sub": "-", "mul": "*", "div": "/", "unm": "-"}[match[1]]
        return f"{name} {sign} {match[2]}" if match[2] else f"{sign}{name}"
    return tag.replace("overload fun", name).rsplit("):", 1)[0] + ")"


def lua_function(doc, tags, code):
    name, arguments = re.match(r"function ([\w.:]+)\((.*?)\)", code).groups()
    out = [f"### `{name}({arguments})`"]
    if doc:
        out.append(prose(doc))
    rows, returns = [], []
    for tag in tags:
        if match := re.match(r"param\s+(\w+|\.\.\.)(\?)?\s+(.*)", tag):
            if match[1] == "self":
                continue
            kind, text = split_type(match[3])
            optional = " (optional)" if match[2] else ""
            rows.append(f"| `{match[1]}` | {code_cell(kind)}{optional} | {cell(text)} |")
        elif tag.startswith("return "):
            kind, text = split_type(tag[7:])
            returns.append(f"`{kind}`" + (f" {escape(text)}" if text else ""))
    if rows:
        out.append("| Argument | Type | |\n| --- | --- | --- |\n" + "\n".join(rows))
    if returns:
        out.append("Returns " + ", ".join(returns) + ".")
    return out


def lua_pages(text):
    """{page name: (summary, Markdown)}, one page per section of the definitions."""
    blocks = lua_blocks(text)
    aliases = {}  # what the aliases of the callbacks (OnStart...) say, for the callback of the same name
    for _, doc, tags, _ in blocks:
        for tag in tags:
            if match := re.match(r"alias (On\w+) fun", tag):
                aliases[match[1].lower()] = doc
    pages = {}
    for section, doc, tags, code in blocks:
        title = "Entity" if section.startswith("Entity ") else section
        out = pages.setdefault(title, [])
        kinds = [re.match(r"\w+|\|", tag)[0] for tag in tags]
        if code.startswith("function "):
            out += lua_function(doc, tags, code)
        elif "class" in kinds:
            name = re.match(r"class ([\w.]+)", tags[kinds.index("class")])[1]
            if name != title:
                out.append(f"### {name}")
            if doc:
                out.append(prose(doc))
            shapes = [tag for tag in tags if tag.startswith(("operator ", "overload "))]
            if shapes:
                out.append("\n".join(f"- `{lua_shape(name, tag)}`" for tag in shapes))
            out += lua_fields(tags)
        elif "alias" in kinds:
            match = re.match(r"alias ([\w.]+)\s*(.*)", tags[kinds.index("alias")])
            if match[1].lower() in aliases:
                continue  # told with its callback, below
            if match[2].startswith("fun("):  # a remark, not a set of choices
                out.append(prose(doc))
                continue
            out.append(f"### {match[1]}")
            if doc:
                out.append(prose(doc))
            choices = [tag[1:].strip() for tag in tags if tag.startswith("|")] or split_choices(match[2])
            rows = [re.match(r'("[^"]*"|\S+)\s*(?:#\s*(.*))?', choice) for choice in choices]
            out.append("\n".join(f"- `{row[1]}`" + (f": {escape(row[2])}" if row[2] else "") for row in rows))
        elif match := re.match(r"(\w+) = ", code):  # a callback, or a table the engine reads
            kind = tags[kinds.index("type")][5:] if "type" in kinds else ""
            shown = kind.replace("fun(", match[1] + "(", 1) if kind.startswith("fun(") else match[1]
            out.append(f"### `{shown}`")
            told = doc or aliases.get(match[1].lower(), [])
            if told:
                out.append(prose(told))
        elif doc:
            out.append(prose(doc))
    return pages


def split_choices(text):
    return [choice.strip() for choice in text.split("|") if choice.strip()]


# C++ ----------------------------------------------------------------------------------------------------------------


def type_body(code, name):
    """(comment lines above, text between the braces) of a class or struct."""
    match = re.search(rf"^[ ]*(?:class|struct)\s+{name}\b[^;{{]*\{{", code, re.M)
    if not match:
        sys.exit(f"generate_api_docs: no class or struct {name}")
    above = []
    for line in reversed(code[:match.start()].splitlines()):
        if not line.strip().startswith("//"):
            break
        above.insert(0, line.strip()[2:])
    end = matching(code, match.end() - 1)
    return above, code[match.end():end]


def matching(code, i):
    """The index of the bracket that closes the one at i, comments and strings skipped."""
    depth = 0
    while True:
        two = code[i:i + 2]
        if two == "//":
            i = code.index("\n", i)
            continue
        if code[i] == '"' or (code[i] == "'" and not code[i - 1].isalnum()):
            quote, i = code[i], i + 1
            while code[i] != quote:
                i += 2 if code[i] == "\\" else 1
        elif code[i] in "([{":
            depth += 1
        elif code[i] in ")]}":
            depth -= 1
            if depth == 0:
                return i
        i += 1


def cpp_items(body):
    """The public members, in order: ("comment", text), ("blank",) and ("member", declaration, trailing comment)."""
    items, i, public = [], 0, True

    def add(*item):
        if public:
            items.append(item)

    while i < len(body):
        if body[i] == "\n":
            if re.match(r"\n[ \t]*\n", body[i:]):
                add("blank")
            i += 1
            continue
        if body[i].isspace():
            i += 1
            continue
        if match := re.match(r"(public|private|protected):", body[i:]):
            public = match[1] == "public"
            i += match.end()
            continue
        if body.startswith("//", i):
            end = body.find("\n", i)
            end = len(body) if end < 0 else end
            add("comment", body[i + 2:end])
            i = end
            continue
        start, cut = i, None  # a declaration: up to its ; or the end of its body
        called = False  # its parameter list was seen
        while True:
            c = body[i]
            if body.startswith("//", i):
                i = body.index("\n", i)
            elif c == ";":
                end = i
                i += 1
                break
            elif c in "([":
                called = called or c == "("
                i = matching(body, i) + 1
            elif c == "{":
                close = matching(body, i)
                if called and not re.match(r"\s*(?:class|struct|enum|union)\b", body[start:i]):
                    cut = i
                    i = close + 1
                    if re.match(r"\s*[,{]", body[i:]):  # a constructor's m_x{...}, not its body yet
                        continue
                    end = cut
                    if body[i:i + 1] == ";":
                        i += 1
                    break
                i = close + 1
            else:
                i += 1
        text = body[start:end].rstrip()
        if called:
            text = re.sub(r"\)\s*:\s[^:].*$", ")", text, flags=re.S)  # a constructor's initializers
        trailing = re.match(r"[ \t]*//(.*)", body[i:])
        if trailing:
            i += trailing.end()
        add("member", text, trailing[1].strip() if trailing else "")
    return items


def member_name(text):
    flat = re.sub(r"^template\s*<.*?>\s*(?=[\w:])", "", " ".join(text.split()))
    if match := re.match(r"(?:class|struct|enum class|enum)\s+(\w+)", flat):
        return match[1]
    head = flat.split("(")[0] if "(" in flat else re.split(r"[={]", flat)[0]
    return re.findall(r"\w+", head)[-1]


def shown(text, owner):
    """Whether a member belongs in the reference: not constructors, operators, friends and nested classes."""
    flat = " ".join(text.split())
    return not (flat.startswith(("friend ", "~", "virtual ~")) or "operator" in flat or
                re.match(rf"(?:explicit )?{owner}\(", flat) or re.match(r"class \w+", flat))


def dedent(text):
    """A declaration over several lines, its later lines moved with the first."""
    lines = text.split("\n")
    return "\n".join([lines[0]] + [re.sub(r"^  ", "", line) for line in lines[1:]])


def declaration(text, trailing):
    return dedent(text) + ";" + (f" // {trailing}" if trailing else "")


def cpp_class(body, owner):
    """A class: its members in the groups the header has them in, each under what the comment above says."""
    out, comment, group = [], [], []

    def flush():
        names = list(dict.fromkeys(member_name(text) for text, _ in group))
        if names:
            heading = "### " + ", ".join(f"`{name}`" for name in names)
            if heading not in out:  # another overload goes under the heading of the first
                out.append(heading)
            if comment:
                out.append(prose(comment))
            out.append("```cpp\n" + "\n".join(declaration(*member) for member in group) + "\n```")
            comment.clear()
            group.clear()

    for item in cpp_items(body):
        if item[0] == "blank":
            if group:
                flush()
            elif comment:  # a remark on what follows, not on one member
                out.append(prose(comment))
                comment.clear()
        elif item[0] == "comment":
            if group:
                flush()
            comment.append(item[1])
        elif shown(item[1], owner):
            group.append(item[1:])
        elif not group:
            comment.clear()
    flush()
    return out


def cpp_struct(body, owner):
    """A struct of values: its fields as they are written, comments included."""
    lines, comment = [], []
    for item in cpp_items(body):
        if item[0] == "comment":
            comment.append("//" + item[1])
        elif item[0] == "member":
            if shown(item[1], owner):
                lines += comment + [declaration(*item[1:])]
            comment.clear()
        else:
            comment.clear()
    return ["```cpp\n" + "\n".join(lines) + "\n```"] if lines else []


def read(path):
    return (ENGINE_DIR / path).read_text(encoding="utf-8")


def header_comment(code):
    """What a header says about itself, between #pragma once and the first include."""
    lines = []
    for line in code.splitlines()[1:]:
        if not line.startswith("//"):
            break
        lines.append(line[2:])
    return lines


def cpp_page(page, types):
    out, first = [], True
    for path, name in types:
        code = read(path)
        above, body = type_body(code, name)
        is_struct = re.search(rf"^\s*struct\s+{name}\b[^;]*\{{", code, re.M)
        if first:
            out.append(f"Declared in `{path[4:]}`.")
            told = header_comment(code)
        else:
            out.append(f"## {name}")
            told = []
        if told or above:
            out.append(prose(told or above))
        out += cpp_struct(body, name) if is_struct else cpp_class(body, name)
        first = False
    return [f"# {page}"] + out


def components_page():
    out = ["# Components",
           "The values of each component. Scene and prefab files use the same names (`\"RigidBody\": { \"mass\": 2 }`), "
           "the editor's Properties panel shows them, and C++ reads them with `engine.get<RigidBody>(entity)`."]
    for file in sorted((ENGINE_DIR / "src/components").glob("*.h"), key=lambda file: file.name):
        code = file.read_text(encoding="utf-8")
        names = [n for n in re.findall(r"^struct (\w+)[^;{]*\{", code, re.M) if n not in INTERNAL_COMPONENTS]
        told = header_comment(code)
        # The header speaks of the component it is named after
        subject = next((n for n in names if n.lower() == file.stem.lower()), names[0] if names else "")
        for index, name in enumerate(names):
            above, body = type_body(code, name)
            fields = cpp_struct(body, name)
            if not fields and not above and name != subject:
                continue
            out.append(f"## {name}")
            if name == subject and told:
                out.append(prose(told))
            if above:
                out.append(prose(above))
            if index == 0:
                enums = re.findall(r"^enum class \w+[^;{]*\{[^}]*\};[^\n]*", code, re.M)
                if enums:
                    out.append("```cpp\n" + "\n".join(enums) + "\n```")
            out += fields
    return out


# Pages --------------------------------------------------------------------------------------------------------------


LUA_SUMMARIES = {
    "Script callbacks": "The functions the engine calls in a script",
    "vec3": "Vectors: positions, rotations, colors",
    "Components": "The component handles an entity gives (`self.light`, `self.particles`...)",
    "Entity": "One entity: `self`, `other`, and what `engine.find` returns",
    "engine": "Entities, scenes, the window, sky, fog and graphics",
    "streaming": "Worlds loaded by distance",
    "game": "The table every script shares",
    "camera": "Follow, lock-on, shake",
    "time": "Timers, pause, slow motion",
    "tween": "Values animated over time",
    "input": "Actions, keys, mouse, gamepads",
    "physics": "Rays, overlaps, gravity, collision layers",
    "nav": "The walkable map and paths",
    "sound": "Effects and music",
    "save": "Saved values and slots",
    "settings": "The player's options",
    "ui": "Documents, menus, the HUD",
}


def slug(title):
    return title.lower().replace(" ", "-")


def pages():
    """{path under docs/api: text} of the whole reference."""
    found = {}
    index = ["# API reference",
             "The game API in Lua and in C++. Both are the same code: a Lua function converts its arguments and calls "
             "the C++ method. New here? Start with the [guide](../README.md).",
             "## Lua"]
    rows = []
    note = NOTE.format(source=LUA_DEFINITIONS)
    for title, out in lua_pages(read(LUA_DEFINITIONS)).items():
        if title not in LUA_SUMMARIES:
            sys.exit(f"generate_api_docs: say what the section \"{title}\" of {LUA_DEFINITIONS} is in LUA_SUMMARIES")
        name = f"lua/{slug(title)}.md"
        found[name] = "\n\n".join([note, f"# {title}"] + out) + "\n"
        rows.append(f"| [{title}]({name}) | {LUA_SUMMARIES[title]} |")
    index.append("| | |\n| --- | --- |\n" + "\n".join(rows))
    rows = []
    for page, (summary, types) in CPP_PAGES.items():
        note = NOTE.format(source=", ".join(dict.fromkeys(path for path, _ in types)))
        found[f"cpp/{page}.md"] = "\n\n".join([note] + cpp_page(page, types)) + "\n"
        rows.append(f"| [{page}](cpp/{page}.md) | {summary} |")
    found["cpp/components.md"] = "\n\n".join([NOTE.format(source="src/components")] + components_page()) + "\n"
    rows.append("| [Components](cpp/components.md) | The values of each component, also in scene files |")
    index += ["## C++", "| | |\n| --- | --- |\n" + "\n".join(rows)]
    found["README.md"] = "\n\n".join([NOTE.format(source="the pages beside it")] + index) + "\n"
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="change nothing; fail when a page is out of date")
    check = parser.parse_args().check
    found = pages()
    there = {file.relative_to(OUTPUT).as_posix(): file for file in OUTPUT.rglob("*.md")} if OUTPUT.exists() else {}
    stale = [name for name, text in found.items()
             if name not in there or there[name].read_text(encoding="utf-8") != text]
    gone = [name for name in there if name not in found]
    if check:
        if stale or gone:
            print("docs/api is not what the code says; run python3 tools/generate_api_docs.py:")
            for name in stale + gone:
                print(f"  {name}")
            sys.exit(1)
        print(f"docs/api is up to date ({len(found)} pages)")
        return
    for name in stale:
        path = OUTPUT / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(found[name].encode("utf-8"))
    for name in gone:
        there[name].unlink()
    print(f"{len(found)} pages, {len(stale)} written, {len(gone)} removed")


if __name__ == "__main__":
    main()
