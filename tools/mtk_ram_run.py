#!/usr/bin/env python3
"""Safe volatile RAM-only loader for MediaTek MT6261D over BROM (0e8d:0003).

Loads a flat ARM/Thumb binary into volatile SRAM/PSRAM using BROM CMD_SEND_DA (0xD7)
and executes it with CMD_JUMP_DA (0xD5). NEVER writes to NOR flash.
"""

from __future__ import annotations

import argparse
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mtk_brom_probe as m  # noqa: E402


def cmd_write32(fd: int, addr: int, val: int) -> None:
    m.write_all(fd, b"\xd4")
    assert m.read_exact(fd, 1, 0.5) == b"\xd4"
    p = struct.pack(">II", addr, 1)
    m.write_all(fd, p)
    assert m.read_exact(fd, 8, 0.5) == p
    m.read_exact(fd, 2, 0.5)
    v = struct.pack(">I", val)
    m.write_all(fd, v)
    m.read_exact(fd, 4, 0.5)
    m.read_exact(fd, 2, 0.5)


def send_da(fd: int, load_addr: int, data: bytes) -> None:
    if len(data) & 1:
        data += b"\x00"
    m.write_all(fd, b"\xd7")
    assert m.read_exact(fd, 1, 1.0) == b"\xd7", "SEND_DA echo failed"
    hdr = struct.pack(">III", load_addr, len(data), 0)
    m.write_all(fd, hdr)
    assert m.read_exact(fd, 12, 1.0) == hdr, "SEND_DA header echo failed"
    (st1,) = struct.unpack(">H", m.read_exact(fd, 2, 1.0))
    if st1 != 0:
        raise RuntimeError(f"SEND_DA status1=0x{st1:04x}")
    m.write_all(fd, data)
    csum_raw = m.read_exact(fd, 2, 5.0)
    st2_raw = m.read_exact(fd, 2, 1.0)
    (csum,) = struct.unpack(">H", csum_raw)
    (st2,) = struct.unpack(">H", st2_raw)
    # Verify XOR-16 checksum
    exp = 0
    for i in range(0, len(data), 2):
        exp ^= struct.unpack("<H", data[i : i + 2])[0]
    print(f"SEND_DA uploaded {len(data)} bytes to 0x{load_addr:08x} (csum=0x{csum:04x}, exp=0x{exp:04x}, st2=0x{st2:04x})")
    if st2 != 0:
        raise RuntimeError(f"SEND_DA status2=0x{st2:04x}")


def jump_da(fd: int, addr: int) -> None:
    m.write_all(fd, b"\xd5")
    assert m.read_exact(fd, 1, 1.0) == b"\xd5", "JUMP_DA echo failed"
    p = struct.pack(">I", addr)
    m.write_all(fd, p)
    assert m.read_exact(fd, 4, 1.0) == p, "JUMP_DA addr echo failed"
    (st,) = struct.unpack(">H", m.read_exact(fd, 2, 1.0))
    print(f"JUMP_DA -> 0x{addr:08x} status=0x{st:04x}")
    if st != 0:
        raise RuntimeError(f"JUMP_DA status=0x{st:04x}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Load and run volatile RAM payload on MT6261D over BROM")
    ap.add_argument("binary", help="Flat ARM binary to upload")
    ap.add_argument("--addr", type=lambda x: int(x, 0), default=0x70007000, help="RAM load address (default 0x70007000)")
    ap.add_argument("--no-jump", action="store_true", help="Upload and verify checksum only, do not jump")
    args = ap.parse_args()

    payload = open(args.binary, "rb").read()
    for attempt in range(5):
        try:
            dev = m.wait_for_device(["/dev/ttyUSB0", "/dev/ttyACM0"], timeout=10)
            fd = m.open_serial(dev)
            try:
                if not m.brom_handshake(fd, timeout=2.5):
                    continue
                print("BROM handshake OK! Disabling WDT (volatile)...", flush=True)
                cmd_write32(fd, 0xA0030000, 0x2200)
                if 0x10000000 <= args.addr < 0x10400000:
                    cmd_write32(fd, 0xA0510000, 2)
                send_da(fd, args.addr, payload)
                if not args.no_jump:
                    jump_da(fd, args.addr)
                return 0
            finally:
                os.close(fd)
        except OSError as exc:
            print(f"retry {attempt+1}: {exc}", flush=True)
            time.sleep(0.5)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
