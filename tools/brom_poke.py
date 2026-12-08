#!/usr/bin/env python3
"""Live MMIO read/write on the MT6261D over BROM, for step-by-step hardware bring-up.

Catches the phone's BROM window on USB, handshakes, disables the watchdog (volatile)
so it stays in BROM command mode, then applies register operations in order.
Nothing is uploaded or executed and flash is never touched.

Operations (applied left to right):
  r:ADDR               read and print a 32-bit register
  w:ADDR=VAL           write VAL
  s:ADDR=MASK          read-modify-write: set MASK bits
  c:ADDR=MASK          read-modify-write: clear MASK bits

Example (stock backlight enable, see sub_10012DF4):
  brom_poke.py s:0xA0700D2C=0x8000 s:0xA0700D00=0x1 s:0xA0700D1C=0x100
"""

from __future__ import annotations

import argparse
import os
import struct
import sys
import termios
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mtk_brom_probe as m  # noqa: E402
from mtk_ram_run import cmd_write32  # noqa: E402

WDT_MODE = 0xA0030000
WDT_OFF = 0x2200


def already_open(dev: str) -> int | None:
    """Return an fd if BROM is already past the handshake (an earlier session)."""
    try:
        fd = m.open_serial(dev)
    except OSError:
        return None
    try:
        read(fd, WDT_MODE)
        return fd
    except (OSError, RuntimeError):
        os.close(fd)
        return None


def open_session(wait: float) -> int:
    """Wait for the BROM port, handshake, and disable the watchdog."""
    for dev in ("/dev/ttyUSB0", "/dev/ttyACM0"):
        if os.path.exists(dev) and (fd := already_open(dev)) is not None:
            return fd
    deadline = time.monotonic() + wait
    while time.monotonic() < deadline:
        try:
            dev = m.wait_for_device(["/dev/ttyUSB0", "/dev/ttyACM0"], timeout=deadline - time.monotonic())
            fd = m.open_serial(dev)
        except (OSError, TimeoutError, RuntimeError):
            time.sleep(0.2)
            continue
        try:
            if m.brom_handshake(fd, timeout=2.5):
                time.sleep(0.05)
                termios.tcflush(fd, termios.TCIOFLUSH)
                cmd_write32(fd, WDT_MODE, WDT_OFF)
                return fd
        except (OSError, AssertionError):
            pass
        os.close(fd)
        time.sleep(0.2)
    raise SystemExit("BROM not caught: power the phone off, then plug USB in")


def read(fd: int, addr: int) -> int:
    termios.tcflush(fd, termios.TCIOFLUSH)
    return struct.unpack("<I", m.read32(fd, addr, 1))[0]


def write(fd: int, addr: int, val: int) -> None:
    termios.tcflush(fd, termios.TCIOFLUSH)
    cmd_write32(fd, addr, val)


def apply(fd: int, op: str) -> None:
    kind, _, arg = op.partition(":")
    addr_s, _, val_s = arg.partition("=")
    addr = int(addr_s, 0)
    if kind == "r":
        print(f"{addr:#010x} = {read(fd, addr):#010x}")
        return
    val = int(val_s, 0)
    if kind == "w":
        new = val
    elif kind == "s":
        new = read(fd, addr) | val
    elif kind == "c":
        new = read(fd, addr) & ~val
    else:
        raise SystemExit(f"unknown op {op!r}")
    write(fd, addr, new)
    print(f"{addr:#010x} <- {new:#010x} (reads {read(fd, addr):#010x})")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ops", nargs="*", help="register operations, see above")
    ap.add_argument("--wait", type=float, default=120.0, help="seconds to wait for the BROM port (default 120)")
    args = ap.parse_args()
    fd = open_session(args.wait)
    try:
        print("BROM session open, watchdog off", flush=True)
        for op in args.ops:
            apply(fd, op)
    finally:
        os.close(fd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
