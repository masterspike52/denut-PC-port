"""Writes data/tracker/functions.csv from reNut's IDB (default_tu3.xex.i64): every function's address, size, name and
IDA flags, plus the system imports the game calls.

Run it inside IDA (File > Script file) or on its own, which opens the IDB through idalib without saving it:

  python tools/tracker/ida_export_functions.py [path to .i64]

Close any other IDA session on the IDB first. Then run denut_status.py.

  address  8 hex digits, the function's start
  size     bytes, every chunk of the function
  name     IDA's name for it
  flags    lib, thunk (IDA's own flags); import:<module> for an import thunk; separated by |
"""
import csv
import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
OUT = os.path.join(ROOT, "data", "tracker", "functions.csv")
IDB = r"F:\renut2\xex&xexp\default_tu3.xex.i64"
IMPORT_THUNK_SIZE = 16

try:
    import idaapi  # noqa: F401, inside IDA already
    STANDALONE = False
except ImportError:
    STANDALONE = True

if STANDALONE:
    import idapro

    path = sys.argv[1] if len(sys.argv) > 1 else IDB
    if idapro.open_database(path, run_auto_analysis=False) != 0:
        sys.exit("idalib couldn't open " + path)

import ida_funcs
import ida_nalt
import idautils
import idc


def Imports():
    """(address, name, module) of every function import thunk in .text, by address."""
    found = {}
    for index in range(ida_nalt.get_import_module_qty()):
        module = ida_nalt.get_import_module_name(index) or "unknown"

        def Visit(ea, name, ordinal, module=module):
            if idc.get_segm_name(ea) == ".text" and ea not in found and ida_funcs.get_func(ea) is None:
                found[ea] = (ea, name or "%s_%d" % (module.split(".")[0], ordinal), module)
            return True

        ida_nalt.enum_import_names(index, Visit)
    return sorted(found.values())


def main():
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    functions = 0
    thunks = 0
    with open(OUT, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["address", "size", "name", "flags"])
        for ea in idautils.Functions():
            fn = ida_funcs.get_func(ea)
            size = sum(end - start for start, end in idautils.Chunks(ea))
            flags = []
            if fn.flags & ida_funcs.FUNC_LIB:
                flags.append("lib")
            if fn.flags & ida_funcs.FUNC_THUNK:
                flags.append("thunk")
            w.writerow(["%08X" % ea, size, idc.get_func_name(ea), "|".join(flags)])
            functions += 1
        for ea, name, module in Imports():
            w.writerow(["%08X" % ea, IMPORT_THUNK_SIZE, name, "import:%s" % module])
            thunks += 1
    print("wrote %d functions and %d import thunks to %s" % (functions, thunks, OUT))


main()
if STANDALONE:
    idapro.close_database(save=False)
