#!/usr/bin/env python3
"""emu_h263.py - the H.263 path of the real build/aceplayer.bin under the
emulator (PlayerPhone from emu_module.py): a 3GP (s263) clip is played rather
than handed to the stock player, every picture is decoded in order, the
first one is on screen, landscape/seek/exit work without leaks, and the ARM
instructions per tick (decode + render of one frame) are reported.

    <python-with-unicorn> -I tests/emu_h263.py <patched-image> build/aceplayer.bin \
        [extra.3gp ...]     # extra clips: instruction counts only
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import emu_module as M  # noqa: E402

E = M.E
SAMPLE = os.path.join(HERE, "data", "h263_cif_sample13.3gp")
KEY_STAR, KEY_LEFT, KEY_3, KEY_RSK = 20, 15, 3, 11


def sample_sizes(clip):
    """stsz entries of the (single-track) clip, for the report."""
    i = clip.find(b"stsz")
    uniform, count = struct.unpack_from(">II", clip, i + 8)
    if uniform:
        return [uniform] * count
    return list(struct.unpack_from(f">{count}I", clip, i + 16))


def frame_type(clip, size_list, k):
    """'I' or 'P' from the picture header (sample offsets are consecutive in
    our fixtures: one chunk run per track)."""
    first = clip.find(b"mdat") + 4
    off = first + sum(size_list[:k])
    return "P" if clip[off + 4] & 0x02 else "I"   # PTYPE bit 9 sits in byte 4, bit 1


def play(image, player, clip, label, frames=None):
    p = M.PlayerPhone(image, player, {"E:\\aceplayer.bin": player, E.VIDEO_PATH: clip})
    p.launch()
    assert not p.stock_calls, f"{label}: player declined the H.263 clip"
    assert ("blt", 0, 0, 239, 319) in p.log
    sizes = sample_sizes(clip)
    n = len(sizes) if frames is None else min(frames, len(sizes))
    counts = []
    for k in range(1, n):
        p.counter[0] = 0
        delay = p.tick(68)                          # 15 fps: one new frame per tick (66.7 ms + rounding)
        assert 5 <= delay <= 100, delay
        counts.append((k, p.counter[0]))
    print(f"{label}: instructions per tick (decode + render one frame)")
    for k, c in counts:
        print(f"  frame {k:3d} {frame_type(clip, sizes, k)} {sizes[k]:6d} B  {c / 1e6:6.2f} M")
    avg = sum(c for _, c in counts) / len(counts)
    print(f"  average {avg / 1e6:.2f} M over {len(counts)} frames")
    return p, counts


def main():
    image = open(sys.argv[1], "rb").read()
    player = open(sys.argv[2], "rb").read()
    clip = open(SAMPLE, "rb").read()

    p, counts = play(image, player, clip, "sample CIF H.263 (first 13 frames)")
    # first picture (frame 12 is an I picture after 11 P): screen is not black
    # in the picture area and black in the letterbox bar (352x288 -> 240x196)
    assert p.fb_px(120, 160) != 0 and p.fb_px(120, 20) == 0, hex(p.fb_px(120, 160))
    # render only (OSD toggle redraws without decoding)
    p.counter[0] = 0
    p.call(p.keys[(KEY_3, 0)])
    render_only = p.counter[0]
    p.call(p.keys[(KEY_3, 0)])
    p.call(p.keys[(KEY_STAR, 0)])                   # landscape
    p.counter[0] = 0
    p.call(p.keys[(KEY_3, 0)])
    render_land = p.counter[0]
    print(f"  render only (YUV->RGB565 blit + OSD): portrait {render_only / 1e6:.2f} M, "
          f"landscape {render_land / 1e6:.2f} M")
    p.call(p.keys[(KEY_LEFT, 0)])                   # seek -10 s -> 0: keyframe decode
    assert E.TIMER_P0 in p.timers
    # screen covered and back, then RSK: everything released
    nallocs = len(p.allocs)
    p.call(p.screen["exit"])
    assert len(p.frees) == nallocs - 1, "session heap not released on screen exit"
    p.call(p.screen["entry"])
    p.tick(67)
    p.call(p.keys[(KEY_RSK, 0)])
    ms, close_cb = p.timers[E.TIMER_CLOSE]
    p.call(close_cb)
    p.deinit_group()
    assert sorted(p.frees) == sorted(a for a, _ in p.allocs), "heap leak"
    assert not p.handles, f"file handles leaked: {p.handles}"
    big = max(s for a, s in p.allocs)
    print(f"H.263 session ok: {len(p.allocs)} allocs, largest {big} B (decoder + 2 frames), all freed")

    # an H.263 option we do not decode (PLUSPTYPE): stock player, no leak
    sizes = sample_sizes(clip)
    hdr = clip.find(b"mdat") + 4
    bad = bytearray(clip)
    bad[hdr + 4] |= 0x1C                            # source format 111 = PLUSPTYPE
    p = M.PlayerPhone(image, player, {"E:\\aceplayer.bin": player, E.VIDEO_PATH: bytes(bad)})
    p.launch()
    E.expect_stock(p, "H.263 PLUSPTYPE")
    print("fallback ok: H.263 with PLUSPTYPE goes to the stock player without leaks")

    for extra in sys.argv[3:]:
        play(image, player, open(extra, "rb").read(), os.path.basename(extra), frames=31)
    print("ALL H.263 MODULE EMULATION TESTS PASSED")


if __name__ == "__main__":
    main()
