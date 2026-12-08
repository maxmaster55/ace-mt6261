#!/usr/bin/env python3
"""Read-only MediaTek BROM (0e8d:0003) handshake, chip ID, and memory dumper.

Uses only Python stdlib (termios/select/struct) — no external dependencies.
Never writes to flash or modifies device state.
"""

from __future__ import annotations

import argparse
import os
import select
import struct
import sys
import termios
import time


def open_serial(dev: str, baud: int = termios.B115200) -> int:
    fd = os.open(dev, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    # Raw 8N1, no flow control
    attrs[0] = 0  # iflag
    attrs[1] = 0  # oflag
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag
    attrs[3] = 0  # lflag
    attrs[4] = baud  # ispeed
    attrs[5] = baud  # ospeed
    attrs[6][termios.VMIN] = 0
    attrs[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIOFLUSH)
    return fd


def read_exact(fd: int, n: int, timeout: float = 1.0) -> bytes:
    buf = bytearray()
    deadline = time.monotonic() + timeout
    while len(buf) < n:
        rem = deadline - time.monotonic()
        if rem <= 0:
            break
        r, _, _ = select.select([fd], [], [], rem)
        if not r:
            break
        chunk = os.read(fd, n - len(buf))
        if not chunk:
            break
        buf.extend(chunk)
    return bytes(buf)


def write_all(fd: int, data: bytes) -> None:
    view = memoryview(data)
    written = 0
    while written < len(data):
        _, w, _ = select.select([], [fd], [], 1.0)
        if not w:
            raise TimeoutError("serial write timeout")
        written += os.write(fd, view[written:])


def brom_handshake(fd: int, timeout: float = 5.0) -> bool:
    """Send MediaTek BROM start sequence: A0->5F, 0A->F5, 50->AF, 05->FA."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        write_all(fd, b"\xa0")
        resp = read_exact(fd, 1, timeout=0.05)
        if resp == b"\x5f":
            for tx, expected in ((b"\x0a", b"\xf5"), (b"\x50", b"\xaf"), (b"\x05", b"\xfa")):
                write_all(fd, tx)
                r = read_exact(fd, 1, timeout=0.5)
                if r != expected:
                    print(f"Handshake mismatch on {tx.hex()}: got {r.hex()}", file=sys.stderr)
                    return False
            return True
    return False


def brom_cmd(fd: int, cmd: int) -> bool:
    write_all(fd, bytes([cmd]))
    echo = read_exact(fd, 1, timeout=1.0)
    return echo == bytes([cmd])


def get_hw_code(fd: int) -> tuple[int, int]:
    if not brom_cmd(fd, 0xFD):
        raise RuntimeError("GET_HW_CODE (0xFD) echo failed")
    data = read_exact(fd, 4, timeout=1.0)
    if len(data) != 4:
        raise RuntimeError(f"GET_HW_CODE short read: {data.hex()}")
    hw_code, status = struct.unpack(">HH", data)
    return hw_code, status


def get_hw_sw_ver(fd: int) -> tuple[int, int, int, int]:
    if not brom_cmd(fd, 0xFC):
        raise RuntimeError("GET_HW_SW_VER (0xFC) echo failed")
    data = read_exact(fd, 8, timeout=1.0)
    if len(data) != 8:
        raise RuntimeError(f"GET_HW_SW_VER short read: {data.hex()}")
    return struct.unpack(">HHHH", data)


def get_target_config(fd: int) -> tuple[int, int] | None:
    if not brom_cmd(fd, 0xD8):
        return None
    data = read_exact(fd, 6, timeout=1.0)
    if len(data) != 6:
        return None
    cfg, status = struct.unpack(">IH", data)
    return cfg, status


def read32(fd: int, addr: int, count: int) -> bytes:
    """Read `count` 32-bit words from `addr` using BROM CMD_READ32 (0xD1)."""
    if not brom_cmd(fd, 0xD1):
        raise RuntimeError("CMD_READ32 (0xD1) echo failed")
    payload = struct.pack(">II", addr, count)
    write_all(fd, payload)
    echo = read_exact(fd, 8, timeout=1.0)
    if echo != payload:
        raise RuntimeError(f"READ32 arg echo mismatch: got {echo.hex()}")
    st1 = read_exact(fd, 2, timeout=1.0)
    if len(st1) != 2:
        raise RuntimeError("READ32 status1 short read")
    (status1,) = struct.unpack(">H", st1)
    if status1 != 0:
        raise RuntimeError(f"READ32 status1=0x{status1:04x} at 0x{addr:08x}")
    raw = read_exact(fd, count * 4, timeout=5.0)
    if len(raw) != count * 4:
        raise RuntimeError(f"READ32 data short read ({len(raw)}/{count*4}) at 0x{addr:08x}")
    st2 = read_exact(fd, 2, timeout=1.0)
    if len(st2) != 2:
        raise RuntimeError("READ32 status2 short read")
    (status2,) = struct.unpack(">H", st2)
    if status2 != 0:
        raise RuntimeError(f"READ32 status2=0x{status2:04x} at 0x{addr:08x}")
    # BROM sends 32-bit words big-endian; convert to ARM little-endian bytes.
    words = struct.unpack(f">{count}I", raw)
    return struct.pack(f"<{count}I", *words)


def dump_memory(fd: int, addr: int, length: int, out_path: str, chunk_words: int = 256) -> None:
    total_words = (length + 3) // 4
    done_words = 0
    with open(out_path, "wb") as f:
        while done_words < total_words:
            n = min(chunk_words, total_words - done_words)
            cur = addr + done_words * 4
            data = read32(fd, cur, n)
            f.write(data)
            done_words += n
            if done_words % 4096 == 0 or done_words == total_words:
                pct = 100.0 * done_words / total_words
                print(
                    f"\rDumping 0x{addr:08x}: {done_words*4}/{total_words*4} bytes ({pct:.1f}%)",
                    end="",
                    flush=True,
                )
    print(f"\nSaved {total_words*4} bytes to {out_path}")


def wait_for_device(devs: list[str], timeout: float = 30.0) -> str:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for d in devs:
            if os.path.exists(d):
                return d
        time.sleep(0.05)
    raise TimeoutError(f"Timed out waiting for {devs}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Read-only MediaTek BROM probe & memory dumper")
    ap.add_argument("--dev", default="/dev/ttyUSB0", help="Serial device (default /dev/ttyUSB0)")
    ap.add_argument("--wait", type=float, default=30.0, help="Seconds to wait for device")
    ap.add_argument("--dump-addr", type=lambda x: int(x, 0), help="Start address (hex/dec) to dump via READ32")
    ap.add_argument("--dump-len", type=lambda x: int(x, 0), help="Length in bytes to dump")
    ap.add_argument("--out", help="Output file path for --dump-addr")
    args = ap.parse_args()

    print(f"Waiting up to {args.wait:.0f}s for {args.dev} (or /dev/ttyACM0)...", flush=True)
    dev = wait_for_device([args.dev, "/dev/ttyACM0"], timeout=args.wait)
    print(f"Found {dev}, attempting BROM handshake...", flush=True)
    fd = open_serial(dev)
    try:
        if not brom_handshake(fd):
            print("BROM handshake failed (device may have left BROM before handshake).", file=sys.stderr)
            return 1
        print("BROM handshake OK! Device is held in BootROM.", flush=True)
        hw_code, st = get_hw_code(fd)
        print(f"HW_CODE: 0x{hw_code:04x} (MT{hw_code:04x})  status=0x{st:04x}")
        hw_sub, hw_ver, sw_ver, st2 = get_hw_sw_ver(fd)
        print(f"HW_SUB=0x{hw_sub:04x}  HW_VER=0x{hw_ver:04x}  SW_VER=0x{sw_ver:04x}  status=0x{st2:04x}")
        tc = get_target_config(fd)
        if tc is not None:
            cfg, st3 = tc
            print(
                f"TARGET_CONFIG: 0x{cfg:08x} (SBC={bool(cfg&1)} SLA={bool(cfg&2)} DAA={bool(cfg&4)}) status=0x{st3:04x}"
            )
        else:
            print("TARGET_CONFIG: not supported on this BootROM (normal for MT6260/MT6261)")
        if args.dump_addr is not None and args.dump_len and args.out:
            dump_memory(fd, args.dump_addr, args.dump_len, args.out)
    finally:
        os.close(fd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
