#!/usr/bin/env python3
"""Open ace-mt6261-combined.elf in headless IDA Pro 9.5 (idalib), save .i64,
and batch-map the video/media/G2D/GDI/HW-JPEG/audio pipeline."""

from __future__ import annotations

import os
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
import sys

os.environ.setdefault("IDADIR", "/opt/ida-pro-9.5")
os.environ.setdefault("IDAUSR", os.path.expanduser("~/.idapro"))

import idapro  # type: ignore

ELF_PATH = os.path.join(REPO, "unpacked/ace-mt6261-combined.elf")
IDB_PATH = os.path.join(REPO, "unpacked/ace-mt6261-combined.i64")
OUT_MD = os.path.join(REPO, "notes", "local", "02-media-pipeline-decompiled.md")

LANDMARKS = [
    ("mjpeg_dec_init (MJPEG_DEC_EVEVT)", 0x1041F22C),
    ("g2d_common_api.c landmark", 0x100125E4),
    ("gdi_image_hwjpg_v2.c landmark", 0x1004BDCE),
    ("gdi_layer.c landmark", 0x100555BA),
    ("GC9305 LCD init", 0x10023F5E),
    ("aud_player_media.c landmark", 0x10264CC4),
    ("mdi_common.c landmark", 0x103BFF6A),
    ("daf_seek.c landmark", 0x102C2C50),
]


def main() -> int:
    target = IDB_PATH if os.path.exists(IDB_PATH) else ELF_PATH
    print(f"Opening {target} in idalib...", flush=True)
    rc = idapro.open_database(target, run_auto_analysis=True)
    if rc != 0:
        print(f"open_database failed: {rc}", file=sys.stderr)
        return 1

    import ida_auto  # type: ignore
    import ida_funcs  # type: ignore
    import ida_hexrays  # type: ignore
    import ida_loader  # type: ignore
    import ida_name  # type: ignore
    import idautils  # type: ignore

    ida_auto.auto_wait()
    if not os.path.exists(IDB_PATH):
        ida_loader.save_database(IDB_PATH, 0)
        print(f"Saved persistent database: {IDB_PATH}", flush=True)

    has_hr = ida_hexrays.init_hexrays_plugin()
    print(f"Hex-Rays available: {has_hr}", flush=True)

    lines = ["# Ace MT6261D — Media, Video, G2D, GDI & Audio Pipeline (IDA Pro 9.5)\n"]

    for title, ea in LANDMARKS:
        fn = ida_funcs.get_func(ea)
        if fn is None:
            ida_funcs.add_func(ea)
            fn = ida_funcs.get_func(ea)
        lines.append(f"\n## {title} (`0x{ea:08x}`)\n")
        if fn is None:
            lines.append("- Could not create function at this address.\n")
            continue

        start = fn.start_ea
        end = fn.end_ea
        fname = ida_name.get_name(start) or f"sub_{start:08X}"
        callers = sorted(
            {
                (ida_funcs.get_func(x.frm).start_ea if ida_funcs.get_func(x.frm) else x.frm)
                for x in idautils.XrefsTo(start)
                if x.iscode
            }
        )
        lines.append(f"- **Function:** `{fname}` (`0x{start:08x}`..`0x{end:08x}`, `{end - start}` bytes)\n")
        lines.append(
            "- **Callers:** "
            + (", ".join(f"`0x{c:08x}`" for c in callers[:10]) if callers else "(none found yet)")
            + "\n"
        )
        if has_hr:
            try:
                cfunc = ida_hexrays.decompile(start)
                if cfunc:
                    code = str(cfunc)
                    if len(code) > 4000:
                        code = code[:4000] + "\n// ... truncated ...\n"
                    lines.append(f"\n```c\n{code}\n```\n")
            except Exception as exc:
                lines.append(f"- Decompile error: `{exc}`\n")

    # Also find xrefs to the AVI/MP4 extension table (0x1006a5e8) and MIME table (0x100c6bc0)
    lines.append("\n## File Extension & MIME Table Xrefs\n")
    for label, addr in [
        ("file_ext_tbl (.avi/.3gp/.mp4)", 0x1006A5E8),
        ("mime_type_tbl (video/avi, video/mp4)", 0x100C6BC0),
        ("movi fourCC", 0x103D4708),
    ]:
        xrefs = [f"`0x{x.frm:08x}`" for x in idautils.XrefsTo(addr)]
        lines.append(f"- **{label}** (`0x{addr:08x}`): {', '.join(xrefs[:12]) or '(none)'}\n")

    with open(OUT_MD, "w", encoding="utf-8") as f:
        f.writelines(lines)
    print(f"Wrote {OUT_MD} ({len(lines)} sections/lines)", flush=True)
    idapro.close_database(save=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
