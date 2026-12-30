#!/usr/bin/env python3
# check_boards.py: is every board in every list?
#
# A board's name is written by hand in a dozen files: the firmware build, the release, the web
# flasher, the desktop app, the size budget and more. Leave one out and the board builds but
# cannot be flashed from the web page, or is released without a size check. This reads the
# boards from lib/mesh/board_id.h (the list whose numbers go over the air) and says where
# one is missing. Run by CI; run it yourself after adding a board:
#
#   python3 scripts/check_boards.py
#
# scripts/test_check_boards.py tests this script.
import os, re, sys

# What must name every board: (file, how the name is written there, what the file is).
# {name} = rak-4631-nrf52840, {NAME} = RAK_4631_NRF52840.
PLACES = [
    ("platformio.ini",                       "[env:{name}]",        "the build"),
    ("include/board_config.h",               "AGN_BOARD_{NAME}",    "pins and radio"),
    ("test_radio/test.cpp",                  "BOARD_{NAME}",        "the radio set-up test"),
    ("docs/size-budget.md",                  "`{name}`",            "the size budget"),
    (".github/workflows/build.yml",          "{name}",              "the CI build and the release"),
    ("scripts/refresh_web_fw.sh",            "{name}",              "the web flasher's firmware"),
    ("web/index.html",                       'value="{name}"',      "the web flasher's board list"),
    ("app/ui/index.html",                    "'{name}'",            "the desktop app's board list"),
    ("controller/internal/httpd/index.html", 'value="{name}"',      "the controller's board list"),
    ("README.md",                            "{name}",              "the README"),
]
# Boards that are left out of a list on purpose: {board: {file: why}}.
EXCEPT = {}


def boards(root):
    """[(number, name)] from board_id.h; raises ValueError when its two lists disagree."""
    t = open(os.path.join(root, "lib/mesh/board_id.h")).read()
    ids = {m.group(1): int(m.group(2)) for m in re.finditer(r"BOARD_(\w+)\s*=\s*(\d+)", t) if m.group(1) != "UNKNOWN"}
    body = t[t.index("NAMES[BOARD_COUNT]"):]
    names = re.findall(r'"([a-z0-9-]+)"', body[:body.index("};")])
    out = []
    for i, name in enumerate(names, start=1):
        key = name.upper().replace("-", "_")
        if ids.get(key) != i:
            raise ValueError(f'board_id.h: "{name}" is name number {i}, but BOARD_{key} is {ids.get(key)}')
        out.append((i, name))
    if len(out) != len(ids):
        raise ValueError(f"board_id.h: {len(ids)} numbers but {len(out)} names")
    return out


def check(root, places=PLACES, exceptions=EXCEPT):
    """The problems found, as lines of text; empty when every board is everywhere."""
    try:
        bs = boards(root)
    except ValueError as e:
        return [str(e)]
    bad = []
    for path, form, what in places:
        try:
            text = open(os.path.join(root, path)).read()
        except OSError:
            bad.append(f"{path}: cannot be read ({what})")
            continue
        for _, name in bs:
            if path in exceptions.get(name, {}):
                continue
            want = form.format(name=name, NAME=name.upper().replace("-", "_"))
            if want not in text:
                bad.append(f"{name}: not in {path} ({what}); expected {want}")
    # and the other way: a build that has no number
    ini = open(os.path.join(root, "platformio.ini")).read()
    known = {n for _, n in bs}
    for env in re.findall(r"^\[env:([a-z0-9-]+)\]", ini, re.M):
        if re.fullmatch(r"[a-z0-9]+-[a-z0-9]+-(nrf52840|esp32\w*)", env) and env not in known:
            bad.append(f"{env}: built by platformio.ini but has no number in lib/mesh/board_id.h")
    return bad


if __name__ == "__main__":
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    bad = check(root)
    for b in bad:
        print(b)
    if bad:
        sys.exit(f"{len(bad)} problem(s). A board is added to every list; see CONTRIBUTING.md.")
    print(f"{len(boards(root))} boards, each in all {len(PLACES)} lists")
