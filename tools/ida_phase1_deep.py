#!/usr/bin/env python3
"""Phase 1 deep RE on cached ace-mt6261-combined.i64:
- GC9305 LCD init & blit functions
- AVI movi video player functions
- Hardware peripheral xrefs (LCD 0xA0450000, KP 0xA00D0000, G2D 0xA0470000, MSDC 0xA0130000)
"""

from __future__ import annotations

import os
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
import sys

os.environ.setdefault("IDADIR", "/opt/ida-pro-9.5")
os.environ.setdefault("IDAUSR", os.path.expanduser("~/.idapro"))

import idapro  # type: ignore

IDB_PATH = os.path.join(REPO, "unpacked/ace-mt6261-combined.i64")
OUT_MD = os.path.join(REPO, "notes", "local", "03-phase1-lcd-video-hw.md")


def main() -> int:
    rc = idapro.open_database(IDB_PATH, run_auto_analysis=False)
    if rc != 0:
        print(f"open_database failed: {rc}", file=sys.stderr)
        return 1

    import ida_funcs  # type: ignore
    import ida_hexrays  # type: ignore
    import ida_name  # type: ignore
    import idautils  # type: ignore

    has_hr = ida_hexrays.init_hexrays_plugin()
    lines = ["# Ace MT6261D — Phase 1: GC9305 LCD, AVI Video Player & Hardware Map\n"]

    def dump_fn(title: str, ea: int, max_chars: int = 3500) -> None:
        fn = ida_funcs.get_func(ea)
        if fn is None:
            ida_funcs.add_func(ea)
            fn = ida_funcs.get_func(ea)
        lines.append(f"\n## {title} (`0x{ea:08x}`)\n")
        if fn is None:
            lines.append("- No function found.\n")
            return
        start, end = fn.start_ea, fn.end_ea
        name = ida_name.get_name(start) or f"sub_{start:08X}"
        callers = sorted(
            {
                (ida_funcs.get_func(x.frm).start_ea if ida_funcs.get_func(x.frm) else x.frm)
                for x in idautils.XrefsTo(start)
                if x.iscode
            }
        )
        lines.append(f"- `{name}` (`0x{start:08x}`..`0x{end:08x}`, `{end - start}` bytes)\n")
        lines.append(f"- Callers: {', '.join(f'`0x{c:08x}`' for c in callers[:10]) or '(none)'}\n")
        if has_hr:
            try:
                cf = ida_hexrays.decompile(start)
                if cf:
                    code = str(cf)
                    if len(code) > max_chars:
                        code = code[:max_chars] + "\n// ... truncated ...\n"
                    lines.append(f"\n```c\n{code}\n```\n")
            except Exception as exc:
                lines.append(f"- Decompile error: `{exc}`\n")

    # 1. List all functions around GC9305 LCD driver (0x10023600 .. 0x10024800)
    lines.append("\n## GC9305 LCD Driver Region (`0x10023600`..`0x10024800`)\n")
    lcd_funcs = []
    for fea in idautils.Functions(0x10023600, 0x10024800):
        fn = ida_funcs.get_func(fea)
        if fn:
            lcd_funcs.append((fn.start_ea, fn.end_ea - fn.start_ea))
            lines.append(f"- `0x{fn.start_ea:08x}` ({fn.end_ea - fn.start_ea} bytes)\n")

    # Decompile the largest functions in the GC9305 region (init + block_write)
    for fea, sz in sorted(lcd_funcs, key=lambda x: -x[1])[:6]:
        dump_fn(f"GC9305 LCD func ({sz}B)", fea, max_chars=4500)

    # 2. Decompile AVI movi parser region around 0x103d4706
    dump_fn("AVI movi parser", 0x103D4706, max_chars=4000)
    # Also check functions immediately before/after 0x103d4706
    for fea in list(idautils.Functions(0x103D4400, 0x103D4C00))[:4]:
        dump_fn("AVI region func", fea, max_chars=2500)

    # 3. Check callers of file_ext_tbl (0x1006a5e6)
    dump_fn("File extension table caller", 0x1006A5E6, max_chars=2500)

    with open(OUT_MD, "w", encoding="utf-8") as f:
        f.writelines(lines)
    print(f"Wrote {OUT_MD} ({len(lines)} entries)", flush=True)
    idapro.close_database(save=False)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
