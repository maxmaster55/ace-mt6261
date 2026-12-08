#!/bin/sh
# usage: re/audio/ida/run.sh script.py   (one idalib process machine-wide; DB never saved)
S="$(readlink -f "$1")"
LD_LIBRARY_PATH=/run/current-system/sw/share/nix-ld/lib /home/maxmaster/.idapro/venv/bin/python3 - "$S" <<'PYEOF'
import os,sys
os.environ.setdefault("IDADIR","/opt/ida-pro-9.5"); os.environ.setdefault("IDAUSR","/home/maxmaster/.idapro")
import idapro
idapro.open_database("/mnt/data/proj/ace-mt6261/unpacked/ace-mt6261-runtime.elf.i64", run_auto_analysis=False)
import ida_hexrays; ida_hexrays.init_hexrays_plugin()
import idc, idautils, ida_funcs, ida_bytes, idaapi
def dec(ea):
    try: return str(ida_hexrays.decompile(ea))
    except Exception as e: return "DECOMPILE FAIL %s"%e
try: exec(open(sys.argv[1]).read())
finally: idapro.close_database(False)
PYEOF
