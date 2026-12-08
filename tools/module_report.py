#!/usr/bin/env python3
"""Size/RAM report for build/aceplayer.bin (run by `make module`).

usage: module_report.py <elf> <bin> <obj_dir>
Prints the loader header fields, the largest functions/objects, the deepest
per-function stack frames (-fstack-usage) and the heap the player allocates
at run time for a given clip geometry.
"""
import glob
import os
import struct
import subprocess
import sys


def main() -> int:
    elf, binf, objdir = sys.argv[1:4]
    data = open(binf, "rb").read()
    magic, abi, image, bss, reloc_off, nrel = struct.unpack_from("<6I", data, 4)
    assert magic == 0x50454341, "missing ACEP header"
    print(f"aceplayer.bin: file {len(data)} B = image {image} + relocs {nrel}x4; bss {bss} B")
    print(f"  loader block (ctx + image + bss) ~= {image + bss + 600} B")

    nm = os.environ.get("ARM_NM", "arm-none-eabi-nm")
    out = subprocess.run([nm, "-S", "--size-sort", "-r", elf], capture_output=True, text=True).stdout
    print("  largest symbols:")
    for line in out.splitlines()[:10]:
        p = line.split()
        if len(p) == 4:
            print(f"    {int(p[1], 16):7d}  {p[2]}  {p[3]}")

    frames = []
    for su in glob.glob(os.path.join(objdir, "**", "*.su"), recursive=True):
        for line in open(su):
            loc, size, kind = line.rsplit(None, 2)
            frames.append((int(size), loc.split(":")[-1], kind))
    frames.sort(reverse=True)
    print("  deepest stack frames (bytes, function, kind):")
    for size, fn, kind in frames[:6]:
        print(f"    {size:6d}  {fn}  {kind}")

    # Heap per session (see main_ace_os.c session_open): decoded frame
    # w*h*2 (<= 320*240 after descale), JPEG pool 16 KiB, compressed buffer
    # 48 KiB (grows to the largest frame, max 256 KiB), MP4 stsc/stts tables
    # (ACE_MP4_MAX_STSC x 12 + ACE_MP4_MAX_STTS x 8 = 6 + 8 KiB) or AVI index
    # 8 B/frame, SRT text (transient, <= 64 KiB).
    for (w, h) in ((320, 240), (240, 320)):
        heap = w * h * 2 + 16 * 1024 + 48 * 1024 + 14 * 1024
        print(f"  heap for {w}x{h} MJPEG MP4: ~{heap // 1024} KiB "
              f"(+ block {(image + bss) // 1024} KiB = ~{(heap + image + bss) // 1024} KiB total)")
    print("  AVI adds 8 B per idx1 entry for the index (20 fps + audio: ~188 KiB/10 min; "
          "without idx1 at most 1/4 of the largest free block)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
