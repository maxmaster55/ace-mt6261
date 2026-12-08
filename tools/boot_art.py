#!/usr/bin/env python3
"""Build flash patches that replace the Ace MT6261D boot artwork.

Two images are shown at power-on:
  * the raw boot logo: header {u32 240, u32 320} at flash 0x6AAAC, then 5
    more header bytes (10 e0 01 00 00, kept as-is), then 240x320 RGB565
    little-endian pixels from 0x6AAB9 (an odd address; verified by matching
    the firmware's own GIF copy of the stock logo), drawn early by boot code;
  * the power-on animation: a GIF image resource at flash 0xB55EC, an 8-byte
    MTK image header {u8 type=3 (GIF), u8 frames, u24 size, 12-bit w, 12-bit h}
    followed by the GIF89a data. Its only reference is the image table entry
    at 0xBA8BC, which points at the header, so the GIF may shrink but never
    grow past the original span.

The hook loader lives in the last logo rows (flash 0x8F800..0x8FFFF); the
logo patch stops before it so the loader is never touched.

Usage:
  boot_art.py DUMP --gif anim.gif --logo still.png OUTDIR
Writes OUTDIR/<flash offset>.bin files for tools/ace_flash_patch.sh plus
OUTDIR/revert/ with the original bytes. Needs ffmpeg on PATH for --logo.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys

W, H = 240, 320
LOGO_HDR = 0x6AAAC
LOGO_EXTRA = LOGO_HDR + 8                 # 5 opaque header bytes, preserved
LOGO_EXTRA_BYTES = bytes.fromhex("10e0010000")
LOGO_PIX = LOGO_EXTRA + len(LOGO_EXTRA_BYTES)
LOADER_START = 0x8F800                    # hook/loader occupies 0x8F800..0x8FFFF
GIF_HDR = 0xB55EC
GIF_ORIG = struct.pack("<BB", 3, 24) + (18465).to_bytes(3, "little")
GIF_SPAN = 8 + 18465                      # original header + GIF bytes
GIF_TABLE_REF = 0xBA8BC                   # image table entry -> 0x100B55EC


def mtk_gif_header(gif: bytes) -> bytes:
    if gif[:6] not in (b"GIF89a", b"GIF87a"):
        raise SystemExit("not a GIF")
    w, h = struct.unpack("<HH", gif[6:10])
    if (w, h) != (W, H):
        raise SystemExit(f"GIF must be {W}x{H}, got {w}x{h}")
    frames = count_frames(gif)
    if not 1 <= frames <= 255:
        raise SystemExit(f"frame count {frames} does not fit the header")
    wh = (w << 12) | h
    return struct.pack("<BB", 3, frames) + len(gif).to_bytes(3, "little") + wh.to_bytes(3, "little")


def count_frames(gif: bytes) -> int:
    p, flags = 13, gif[10]
    if flags & 0x80:
        p += 3 * (2 << (flags & 7))
    frames = 0
    while p < len(gif):
        b = gif[p]
        if b == 0x3B:
            return frames
        if b == 0x21:
            p += 2
        elif b == 0x2C:
            frames += 1
            fl = gif[p + 9]
            p += 10 + (3 * (2 << (fl & 7)) if fl & 0x80 else 0) + 1
        else:
            raise SystemExit(f"bad GIF block 0x{b:02x} at {p}")
        while gif[p]:
            p += gif[p] + 1
        p += 1
    raise SystemExit("GIF has no trailer")


def logo_pixels(png: str) -> bytes:
    if not shutil.which("ffmpeg"):
        raise SystemExit("ffmpeg not found on PATH")
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf", f"scale={W}:{H}",
                          "-f", "rawvideo", "-pix_fmt", "rgb565le", "-frames:v", "1", "-"],
                         capture_output=True, check=True).stdout
    if len(raw) != W * H * 2:
        raise SystemExit(f"logo conversion gave {len(raw)} bytes")
    return raw


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dump", help="original 4 MB flash dump (verified backup)")
    ap.add_argument("outdir")
    ap.add_argument("--gif", help=f"{W}x{H} GIF for the power-on animation")
    ap.add_argument("--logo", help="still image for the raw boot logo")
    args = ap.parse_args()
    flash = open(args.dump, "rb").read()

    # the layout this tool assumes must match the dump exactly
    assert flash[LOGO_HDR:LOGO_EXTRA] == struct.pack("<II", W, H), "raw logo header moved"
    assert flash[LOGO_EXTRA:LOGO_PIX] == LOGO_EXTRA_BYTES, "raw logo extra header differs"
    assert flash[GIF_HDR:GIF_HDR + 5] == GIF_ORIG, "power-on GIF header differs from the known firmware"
    assert flash[GIF_HDR + 8:GIF_HDR + 14] == b"GIF89a", "power-on GIF missing"
    assert flash[GIF_TABLE_REF:GIF_TABLE_REF + 4] == struct.pack("<I", 0x10000000 + GIF_HDR), "image table moved"

    patches = {}
    if args.gif:
        gif = open(args.gif, "rb").read()
        blob = mtk_gif_header(gif) + gif
        if len(blob) > GIF_SPAN:
            raise SystemExit(f"GIF is {len(gif)} B; the slot holds {GIF_SPAN - 8} B")
        patches[GIF_HDR] = blob + b"\0" * (GIF_SPAN - len(blob))
    if args.logo:
        pix = logo_pixels(args.logo)
        # one region from the extra header (rewritten unchanged) to just before
        # the loader, so it also repairs a dump region a bad patch overwrote
        patches[LOGO_EXTRA] = LOGO_EXTRA_BYTES + pix[:LOADER_START - LOGO_PIX]
    if not patches:
        raise SystemExit("nothing to do: give --gif and/or --logo")

    os.makedirs(os.path.join(args.outdir, "revert"), exist_ok=True)
    for off, data in patches.items():
        name = f"{off:06x}.bin"
        open(os.path.join(args.outdir, name), "wb").write(data)
        open(os.path.join(args.outdir, "revert", name), "wb").write(flash[off:off + len(data)])
        print(f"0x{off:06X}:{os.path.join(args.outdir, name)}  ({len(data)} B)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
