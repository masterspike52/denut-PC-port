#!/usr/bin/env python3
"""denut progress: the state of every function of the game in the port, and the tracker page that shows it.

Every function in data/tracker/functions.csv (reNut's IDB, exported by ida_export_functions.py) gets one status:

  decompiled    the port defines it: a "// 0xADDR" comment starting a line in src/ (library headers aside)
  todo          game code not started
  unreferenced  game code nothing references (IDA names it Unreferenced_), so likely never needed
  library       library code the port replaces natively (Havok, XUI, Direct3D, the XDK, the C runtime, ...)
  compiler      compiler-made helpers: exception funclets, register save and restore routines

Libraries come from data/tracker/libraries.csv (library, status, name pattern or "@LO-HI" address range; the first
match wins), plus anything IDA flags as a library function. A decompiled function keeps that status even when it matches a library pattern.

  python tools/tracker/denut_status.py                 writes out/tracker (index.html, tracker_data.json, graph.html)
  python tools/tracker/denut_status.py --list todo     prints the functions of one status
  python tools/tracker/denut_status.py --label "File system"
                                                       names the history snapshot this run adds when a count changed
"""
import argparse
import csv
import json
import os
import re
import sys
import time

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
FUNCTIONS = os.path.join(ROOT, "data", "tracker", "functions.csv")
LIBRARIES = os.path.join(ROOT, "data", "tracker", "libraries.csv")
HISTORY = os.path.join(ROOT, "data", "tracker", "history.json")
PAGE = os.path.join(ROOT, "tools", "tracker", "page.html")
OUT = os.path.join(ROOT, "out", "tracker")
# Headers that declare the library functions the game calls; an address in them isn't decompiled code.
LIBRARY_HEADERS = ("src/libraries/", "src/core/zlib.h", "src/core/sha1.h")

STATUSES = ("decompiled", "todo", "unreferenced", "library", "compiler")
LABELS = {
    "decompiled": "Decompiled",
    "todo": "Not started",
    "unreferenced": "Never referenced",
    "library": "Library, replaced natively",
    "compiler": "Compiler helper",
}
GAME_STATUSES = ("decompiled", "todo", "unreferenced")
SOURCE_EXTS = {".cpp", ".h", ".inl", ".hpp"}
MARKER = re.compile(r"^\s*//\s*0x(8[0-9A-Fa-f]{7})\b")
TRAILING = re.compile(r"\s*0x(8[0-9A-Fa-f]{7})\b")
ANY_ADDRESS = re.compile(r"\b0x(8[0-9A-Fa-f]{7})\b")


class Function:
    __slots__ = ("address", "size", "name", "flags", "status", "library", "where")

    def __init__(self, row):
        self.address = int(row["address"], 16)
        self.size = int(row["size"])
        self.name = row["name"]
        self.flags = row["flags"].split("|") if row["flags"] else []
        self.status = "todo"
        self.library = ""
        self.where = []


def LoadFunctions():
    if not os.path.exists(FUNCTIONS):
        sys.exit("No %s: run tools/tracker/ida_export_functions.py first" % FUNCTIONS)
    with open(FUNCTIONS, newline="", encoding="utf-8") as f:
        return sorted((Function(row) for row in csv.DictReader(f)), key=lambda fn: fn.address)


class AddressRange:
    """A libraries.csv pattern "@LO-HI": the functions starting in [LO, HI), for a library's block of the image."""

    def __init__(self, text):
        lo, hi = text[1:].split("-")
        self.lo, self.hi = int(lo, 16), int(hi, 16)

    def matches(self, fn):
        return self.lo <= fn.address < self.hi


class NamePattern:
    def __init__(self, text):
        self.pattern = re.compile(text)

    def matches(self, fn):
        return self.pattern.search(fn.name) is not None


def LoadLibraries():
    with open(LIBRARIES, newline="", encoding="utf-8") as f:
        rules = [(AddressRange(row["pattern"]) if row["pattern"].startswith("@") else NamePattern(row["pattern"]),
                  row["library"], row["status"]) for row in csv.DictReader(f)]
    for _, library, status in rules:
        if status not in ("library", "compiler", "unreferenced"):
            sys.exit("libraries.csv: %s has unknown status %r" % (library, status))
    return rules


def Library(fn, rules, declared=False):
    """(library, status) when the function is library or compiler code, else None. An address range doesn't claim a
    function the library headers declare: game code sits between library blocks, so a name rule must claim it."""
    for rule, library, status in rules:
        if declared and isinstance(rule, AddressRange):
            continue
        if rule.matches(fn):
            return library, status
    if "lib" in fn.flags:
        return "Kernel and XAPI", "library"
    return None


def Trailing(line):
    """The address match of a function line with its address in a trailing comment (an inline definition, or a
    declaration in a module header, where a function moves once it's decompiled), else None."""
    code, sep, comment = line.partition("//")
    if not sep or "(" not in code or not code.strip():
        return None
    return TRAILING.match(comment)


def Scan():
    """{address: ["file:line"]} of the port's definitions, of the library headers, and every address src/ mentions."""
    defined, declared, mentioned = {}, {}, set()
    for folder, dirs, files in os.walk(os.path.join(ROOT, "src")):
        dirs.sort()
        for name in sorted(files):
            if os.path.splitext(name)[1].lower() not in SOURCE_EXTS:
                continue
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, ROOT).replace("\\", "/")
            with open(path, encoding="utf-8", errors="replace") as f:
                for number, line in enumerate(f, 1):
                    where = "%s:%d" % (rel, number)
                    if rel.startswith(LIBRARY_HEADERS):
                        for m in ANY_ADDRESS.finditer(line):
                            declared.setdefault(int(m.group(1), 16), []).append(where)
                        continue
                    m = MARKER.match(line) or Trailing(line)
                    if m:
                        defined.setdefault(int(m.group(1), 16), []).append(where)
                    mentioned.update(int(a, 16) for a in ANY_ADDRESS.findall(line))
    return defined, declared, mentioned


def Group(fn):
    """The block the page puts it in: its name up to the first underscore."""
    name = fn.name[2:] if fn.name.startswith("j_") else fn.name
    stripped = name.lstrip("_?")
    head = re.split(r"[_:@?<$]", stripped, 1)[0]
    return head or name


def Classify(functions, rules, defined, declared):
    for fn in functions:
        if fn.address in defined:
            fn.status, fn.where = "decompiled", defined[fn.address]
            continue
        fn.where = declared.get(fn.address, [])
        library = Library(fn, rules, fn.address in declared)
        if library:
            fn.library, fn.status = library
        elif fn.name.startswith("Unreferenced_"):
            fn.status = "unreferenced"


def Totals(functions):
    out = {}
    for s in STATUSES:
        members = [fn for fn in functions if fn.status == s]
        out[s] = {"functions": len(members), "bytes": sum(fn.size for fn in members)}
    return out


def RecordHistory(totals, label):
    history = []
    if os.path.exists(HISTORY):
        with open(HISTORY, encoding="utf-8") as f:
            history = json.load(f)
    counts = {s: [totals[s]["functions"], totals[s]["bytes"]] for s in STATUSES}
    if history and history[-1]["counts"] == counts:
        return history, False
    history.append({"time": time.strftime("%Y-%m-%d %H:%M"), "label": label or "", "counts": counts})
    with open(HISTORY, "w", encoding="utf-8") as f:
        json.dump(history, f, indent=1)
    return history, True


def PageData(functions, totals, history):
    tops, groups, group_index = [], [], {}
    rows = []
    for fn in functions:
        top = fn.library or ("Game" if fn.status in GAME_STATUSES else "Other")
        key = (top, Group(fn))
        if key not in group_index:
            if top not in tops:
                tops.append(top)
            group_index[key] = len(groups)
            groups.append([tops.index(top), key[1]])
        row = [fn.address, fn.size, STATUSES.index(fn.status), group_index[key], fn.name]
        if fn.where:
            row.append(fn.where[:3])
        rows.append(row)
    return {
        "generated": time.strftime("%Y-%m-%d %H:%M"),
        "statuses": list(STATUSES),
        "labels": LABELS,
        "game": list(GAME_STATUSES),
        "totals": totals,
        "tops": tops,
        "groups": groups,
        "f": rows,
        "history": history[-40:],
    }


def WritePage(data):
    with open(PAGE, encoding="utf-8") as f:
        page = f.read()
    os.makedirs(OUT, exist_ok=True)
    blob = json.dumps(data, separators=(",", ":"))
    with open(os.path.join(OUT, "tracker_data.json"), "w", encoding="utf-8") as f:
        f.write(blob)
    with open(os.path.join(OUT, "index.html"), "w", encoding="utf-8") as f:
        f.write(page.replace("/*DATA*/", ""))
    with open(os.path.join(OUT, "graph.html"), "w", encoding="utf-8") as f:
        f.write(page.replace("/*DATA*/", blob.replace("</", "<\\/")))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", choices=STATUSES + ("mentioned",))
    ap.add_argument("--label", default="", help="the history snapshot's name")
    ap.add_argument("--no-history", action="store_true", help="add no history snapshot")
    a = ap.parse_args()

    functions = LoadFunctions()
    starts = {fn.address for fn in functions}
    defined, declared, mentioned = Scan()
    Classify(functions, LoadLibraries(), defined, declared)

    if a.list == "mentioned":
        # Functions src/ names in passing (a comment, a skipped call) without defining them.
        for fn in functions:
            if fn.address in mentioned and fn.status != "decompiled":
                print("%08X %6d %-12s %s" % (fn.address, fn.size, fn.status, fn.name))
        return
    if a.list:
        for fn in functions:
            if fn.status == a.list:
                print("%08X %6d %s  %s" % (fn.address, fn.size, fn.name, " ".join(fn.where)))
        return

    totals = Totals(functions)
    history = []
    if not a.no_history:
        history, added = RecordHistory(totals, a.label)
        if added:
            print("history: snapshot %s%s" % (history[-1]["time"], " (%s)" % a.label if a.label else ""))
    elif os.path.exists(HISTORY):
        with open(HISTORY, encoding="utf-8") as f:
            history = json.load(f)
    WritePage(PageData(functions, totals, history))

    game_bytes = sum(totals[s]["bytes"] for s in GAME_STATUSES) or 1
    for s in STATUSES:
        t = totals[s]
        print("%-13s %6d functions %9d bytes" % (s, t["functions"], t["bytes"]))
    print("game code decompiled: %.2f%% of %d bytes" % (100.0 * totals["decompiled"]["bytes"] / game_bytes, game_bytes))
    stray = sorted(a for a in defined if a not in starts and any(w.split(":")[0].endswith(".cpp") for w in defined[a]))
    if stray:
        print("%d .cpp markers name data, not a function: %s" % (len(stray), " ".join("%08X" % a for a in stray[:12])))
    print("wrote", OUT)


if __name__ == "__main__":
    main()
