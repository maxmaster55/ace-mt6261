#!/bin/sh
# usage: re/audio/ida/run.sh script.py   (one idalib process machine-wide; DB never saved)
S="$(readlink -f "$1")"
"${IDA_PYTHON:-python3}" - "$S" <<'PYEOF'
import os,sys
os.environ.setdefault("IDADIR","/opt/ida-pro"); os.environ.setdefault("IDAUSR",os.path.expanduser("~/.idapro"))
import idapro
idapro.open_database(os.path.join(os.environ.get("ACE_REPO", "."), "unpacked/ace-mt6261-runtime.elf.i64"), run_auto_analysis=False)
import ida_hexrays; ida_hexrays.init_hexrays_plugin()
import idc, idautils, ida_funcs, ida_bytes, idaapi
def dec(ea):
    try: return str(ida_hexrays.decompile(ea))
    except Exception as e: return "DECOMPILE FAIL %s"%e
try: exec(open(sys.argv[1]).read())
finally: idapro.close_database(False)
PYEOF
