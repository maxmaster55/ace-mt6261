#!/usr/bin/env python3
"""Generate valid test .mp4 (ISO-BMFF MJPEG), .avi (RIFF MJPEG), and .srt files."""

import os
import struct


def box(btype: bytes, payload: bytes) -> bytes:
    return struct.pack(">I4s", 8 + len(payload), btype) + payload


def build_mp4(path: str, frames, fourcc=b"mjpa", w=320, h=240, delta=50,
              samples_per_chunk=None, co64=False) -> None:
    """ISO-BMFF with one video track. samples_per_chunk: list of chunk sizes
    (default: one chunk with all frames); stsc is run-length encoded from it."""
    spc = samples_per_chunk or [len(frames)]
    assert sum(spc) == len(frames)
    ftyp = box(b"ftyp", b"isom" + struct.pack(">I", 0x200) + b"isommp41")

    # mvhd (v0): timescale=1000, duration=250 (5 frames @ 50ms = 20fps)
    dur = delta * len(frames)
    mvhd_body = struct.pack(">I4I2I2H", 0, 0, 0, 1000, dur, 0x00010000, 0x0100, 0, 0) + b"\x00" * 76
    mvhd = box(b"mvhd", mvhd_body)

    # mdhd (v0): timescale=1000
    mdhd = box(b"mdhd", struct.pack(">5IHH", 0, 0, 0, 1000, dur, 0, 0))
    hdlr = box(b"hdlr", struct.pack(">II4s", 0, 0, b"vide") + b"\x00" * 12 + b"VideoHandler\x00")

    # stsd with 1 'mjpa' entry (320x240)
    vsample = (
        struct.pack(">I4s", 86, fourcc)
        + b"\x00" * 6
        + struct.pack(">H", 1)
        + b"\x00" * 16
        + struct.pack(">HH", w, h)
        + b"\x00" * 50
    )
    stsd = box(b"stsd", struct.pack(">II", 0, 1) + vsample)
    stts = box(b"stts", struct.pack(">IIII", 0, 1, len(frames), delta))
    runs = []
    for ci, n in enumerate(spc, start=1):
        if not runs or runs[-1][1] != n:
            runs.append((ci, n))
    stsc = box(b"stsc", struct.pack(">II", 0, len(runs)) + b"".join(struct.pack(">III", c, n, 1) for c, n in runs))
    stsz = box(b"stsz", struct.pack(">III", 0, 0, len(frames)) + b"".join(struct.pack(">I", len(f)) for f in frames))

    def stco_box(base):
        offs, o = [], base
        for n_i, n in enumerate(spc):
            offs.append(o)
            first = sum(spc[:n_i])
            o += sum(len(f) for f in frames[first:first + n])
        if co64:
            return box(b"co64", struct.pack(">II", 0, len(offs)) + b"".join(struct.pack(">Q", x) for x in offs))
        return box(b"stco", struct.pack(">II", 0, len(offs)) + b"".join(struct.pack(">I", x) for x in offs))

    # Build once with placeholder stco to get exact mdat offset
    stbl_ph = box(b"stbl", stsd + stts + stsc + stsz + stco_box(0))
    moov_ph = box(b"moov", mvhd + box(b"trak", box(b"mdia", mdhd + hdlr + box(b"minf", stbl_ph))))
    mdat_data_off = len(ftyp) + len(moov_ph) + 8

    stbl = box(b"stbl", stsd + stts + stsc + stsz + stco_box(mdat_data_off))
    moov = box(b"moov", mvhd + box(b"trak", box(b"mdia", mdhd + hdlr + box(b"minf", stbl))))
    mdat = box(b"mdat", b"".join(frames))

    with open(path, "wb") as f:
        f.write(ftyp + moov + mdat)


def build_test_mp4(path: str) -> None:
    build_mp4(path, [f"FRAME{i:02d}_JPEG_DATA_".encode() * (4 + i) for i in range(5)])


def long_frames(n):
    # distinct, variable-size payloads: "LONG%04d" + filler
    return [f"LONG{i:04d}".encode() + bytes([i & 0xFF]) * (i % 7 * 3) for i in range(n)]


def build_mjpeg_avi(path: str, frames, absolute_idx1=False, audio=True) -> None:
    """AVI 1.0 with hdrl/strl (vids MJPG + optional auds), interleaved movi and idx1."""
    def chunk(ckid, data):
        return struct.pack("<4sI", ckid, len(data)) + data + (b"\x00" if len(data) & 1 else b"")

    def lst(kind, body):
        return struct.pack("<4sI4s", b"LIST", 4 + len(body), kind) + body

    avih = chunk(b"avih", struct.pack("<14I", 50000, 0, 0, 0x10, len(frames), 0, 2 if audio else 1, 0, 64, 48, 0, 0, 0, 0))
    strh_v = chunk(b"strh", b"vids" + b"MJPG" + b"\x00" * 48)
    strf_v = chunk(b"strf", struct.pack("<IiiHH4sIiiII", 40, 64, 48, 1, 24, b"MJPG", 64 * 48 * 3, 0, 0, 0, 0))
    strls = lst(b"strl", strh_v + strf_v)
    if audio:
        strls += lst(b"strl", chunk(b"strh", b"auds" + b"\x00" * 52) + chunk(b"strf", b"\x00" * 16))
    hdrl = lst(b"hdrl", avih + strls)

    body, idx = b"", b""
    movi_fourcc_off = 12 + len(hdrl) + 8  # RIFF hdr + hdrl + LIST hdr -> 'movi'
    for i, fr in enumerate(frames):
        items = [(b"01wb", b"AUDIO%03d" % i)] if audio else []
        items.append((b"00dc", fr))
        for ckid, data in items:
            rel = 4 + len(body)  # offset of chunk header from the 'movi' fourcc
            off = rel + (movi_fourcc_off if absolute_idx1 else 0)
            idx += struct.pack("<4sIII", ckid, 0x10, off, len(data))
            body += chunk(ckid, data)
    movi = lst(b"movi", body)
    riff_body = b"AVI " + hdrl + movi + chunk(b"idx1", idx)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sI", b"RIFF", len(riff_body)) + riff_body)


def strip_dht(jpg: bytes) -> bytes:
    """Remove every DHT segment before SOS (simulates hardware MJPEG frames)."""
    out, i = jpg[:2], 2
    while True:
        m, ln = jpg[i + 1], (jpg[i + 2] << 8) | jpg[i + 3]
        if m == 0xDA:
            return out + jpg[i:]
        if m != 0xC4:
            out += jpg[i:i + 2 + ln]
        i += 2 + ln


def build_test_avi(path: str) -> None:
    frames = [f"AVI_FRAME_{i:02d}_".encode() * (5 + i) for i in range(4)]
    avih = struct.pack("<4sI14I", b"avih", 56, 40000, 0, 0, 0, len(frames), 0, 1, 0, 240, 320, 0, 0, 0, 0)
    hdrl = struct.pack("<4sI4s", b"LIST", 4 + len(avih), b"hdrl") + avih
    movi_body = b""
    for fr in frames:
        pad = b"\x00" if (len(fr) & 1) else b""
        movi_body += struct.pack("<4sI", b"00dc", len(fr)) + fr + pad
    movi = struct.pack("<4sI4s", b"LIST", 4 + len(movi_body), b"movi") + movi_body
    riff = struct.pack("<4sI4s", b"RIFF", 4 + len(hdrl) + len(movi), b"AVI ") + hdrl + movi
    with open(path, "wb") as f:
        f.write(riff)


def build_test_srt(path: str) -> None:
    content = (
        "1\n"
        "00:00:00,000 --> 00:00:02,500\n"
        "Hello Ace MT6261!\n\n"
        "2\n"
        "00:00:03,000 --> 00:00:05,500\n"
        "Zoom + MP4 working\n\n"
    )
    with open(path, "w", encoding="utf-8") as f:
        f.write(content)


if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    fx = os.path.join(here, "fixtures")
    os.makedirs(fx, exist_ok=True)
    build_test_mp4(os.path.join(fx, "sample.mp4"))
    build_test_avi(os.path.join(fx, "sample.avi"))
    build_test_srt(os.path.join(fx, "sample.srt"))
    # 200 frames, chunks of 3/3/.../2 samples: crosses the 64-entry lazy-table window
    lf = long_frames(200)
    spc = [3] * 66 + [2]
    build_mp4(os.path.join(fx, "long.mp4"), lf, samples_per_chunk=spc)
    build_mp4(os.path.join(fx, "long_co64.mp4"), lf, samples_per_chunk=spc, co64=True)
    # real MJPEG payloads (baseline JPEG from tests/data, with and without DHT)
    with open(os.path.join(here, "data", "quadrants_64x48.jpg"), "rb") as f:
        jpg = f.read()
    nodht = strip_dht(jpg)
    with open(os.path.join(fx, "quadrants_nodht.jpg"), "wb") as f:
        f.write(nodht)
    build_mp4(os.path.join(fx, "mjpeg.mp4"), [jpg, nodht, jpg], fourcc=b"jpeg", w=64, h=48)
    build_mjpeg_avi(os.path.join(fx, "mjpeg_idx1.avi"), [nodht, jpg, nodht, jpg])
    build_mjpeg_avi(os.path.join(fx, "mjpeg_idx1_abs.avi"), [nodht, jpg, nodht, jpg], absolute_idx1=True)
    build_mjpeg_avi(os.path.join(fx, "mjpeg_noaudio.avi"), [jpg, jpg], audio=False)
    print("Generated test fixtures in", fx)
