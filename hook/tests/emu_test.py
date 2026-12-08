#!/usr/bin/env python3
"""emu_test.py - runs the patched flash image's loader + aceplayer.bin under Unicorn.

Firmware services are replaced by Python stubs at their real addresses, so
this checks the loader/player logic and the calling conventions they assume,
not the firmware itself. Needs the 'unicorn' package:

    python3 -I tests/emu_test.py IMAGE PLAYER [--ppm screen.ppm]
        [--image MORE_IMAGE ...] [--diag-player aceplayer_diag.bin] [--alice ALICE]

Every image gets the same tests; an image whose loader writes acelog.txt
(the ACE_LDR_LOG build) also gets its log lines checked, and the diagnostic
player is run on the first image.

Every stub checks the CPU state it is entered in against the real firmware
bytes at its address: an ARM "LDR PC,[PC,#-4]" stub (04 F0 1F E5, the
0x103387xx..0x10338Axx MMI/ASM thunks) must be entered in ARM state, all
other targets in Thumb state. On the phone a wrong state reboots it.
"""
import argparse
import os
import struct

from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, arm_const
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR)

ROM, ROM_SIZE = 0x10000000, 0x212000     # plain NOR; ALICE (stubs only) is mapped above it
ALICE_END = 0x10460000
ALICE_IMAGE_END = 0x1045C860              # end of unpacked/alice-py.bin
ARM_LDR_PC_STUB = bytes.fromhex("04f01fe5")
HERE = os.path.dirname(os.path.abspath(__file__))
ALICE_PATH = os.path.join(HERE, "..", "..", "unpacked", "alice-py.bin")
_alice = None
RAM, RAM_SIZE = 0xF0000000, 0x800000
STACK_TOP = 0xF07F0000
RET_TRAP = 0xF07FF000
POOL = 0xF0600000         # ASM ADM pool control block (*0xF00DABB8)
CUR_APP = 0x1234          # *(u16 *)0xF00D9D28: the file manager's app id
HEAP = 0xF0610000
PATH_BUF = 0xF0500000
INFO_BUF = 0xF0500400
EVT_BUF = 0xF0500500
STUB_COLOR = 0xF07FF100
STUB_GLOBAL_EXEC = 0xF07FF200
SHIM = 0xF07FF300           # Thumb wrapper that overrides the player's return value
LAYER = 0xF0620000          # gdi layer struct (w +4, h +6, bpp +10, buf +32, clip +40)
LCD = 0xF0620200            # act_lcd struct (base layer +4, blt layers +20..+32)
FRAMEBUF = 0xF0640000

LOADER_EXEC = 0x1008F801
PLAY_MENU = 0x2E5
GROUP_ID, SCREEN_ID = 0x8578, 0x8579
TIMER_CLOSE, TIMER_P0, TIMER_P1 = 0x8578, 0x8579, 0x857A
VIDEO_PATH = "E:\\Videos\\clip.avi"
CTX_MAGIC = 0x31454341
CTX_ON_DEINIT, CTX_LDR_PRIVATE = 556, 560    # ace_ctx (ABI 2) field offsets
HDR_OFF, SUM_WORD, HDR_END = 4, 7, 32
LOG_MAX = 16 * 1024

# run_ace() reasons in the diagnostic "stock" line
ERR_OPEN, ERR_HEADER, ERR_POOL, ERR_ALLOC, ERR_READ, ERR_RELOC, ERR_CHECKSUM = 2, 3, 4, 5, 6, 7, 8


def u16s(s):
    return s.encode("utf-16le") + b"\0\0"


def alice():
    global _alice
    if _alice is None:
        with open(ALICE_PATH, "rb") as f:
            _alice = f.read()
        assert 0x10212000 + len(_alice) == ALICE_IMAGE_END, "unexpected alice-py.bin size"
    return _alice


def with_checksum(data):
    """Recomputes ace_player_hdr.checksum (ace_abi.h) after editing an image."""
    data = bytearray(data)
    c = 0x811C9DC5
    for i, (w,) in enumerate(struct.iter_unpack("<I", bytes(data))):
        c = ((c ^ (0 if i == SUM_WORD else w)) * 0x01000193) & 0xFFFFFFFF
    struct.pack_into("<I", data, 4 * SUM_WORD, c)
    return bytes(data)


def player_hdr(player):
    return struct.unpack_from("<7I", player, HDR_OFF)   # magic abi image bss reloc_off count sum


class Phone:
    """One emulated launch. Knobs select the failure path under test."""

    EMU_BUDGET = 2_000_000      # instructions per call(); subclasses running real decoding raise it

    def __init__(self, image, player, *, drive="E", files=None, max_free=0x80000,
                 alloc_fails=False, no_pool=False, node_exists=False, scrn_ok=True,
                 video=VIDEO_PATH, sync_deinit=False, create_fails=False, enter_fails=False,
                 close_ignored=False, short_read=False, player_rc=None):
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        uc.mem_map(ROM, ALICE_END - ROM)
        uc.mem_write(ROM, image[:ROM_SIZE])
        uc.mem_map(RAM, RAM_SIZE)
        self.files = dict({"E:\\aceplayer.bin": player} if files is None else files)
        self.video = video
        self.drive, self.max_free = drive, max_free
        self.alloc_fails, self.node_exists, self.scrn_ok = alloc_fails, node_exists, scrn_ok
        # MMI model: per-id node state. group_close either de-inits synchronously
        # (sync_deinit, nested emulation) or leaves the node until deinit_group().
        self.sync_deinit, self.create_fails, self.enter_fails = sync_deinit, create_fails, enter_fails
        self.close_ignored, self.short_read = close_ignored, short_read
        self.nodes = {GROUP_ID, SCREEN_ID} if node_exists else set()
        self.busy_timers = {TIMER_CLOSE, TIMER_P0, TIMER_P1} if node_exists else set()
        self.deinits = 0
        self.on_deinit_calls = []
        self.depth = 0
        self.log = []
        self.handles = {}
        self.allocs, self.frees = [], []
        self.timers = {}
        self.keys = {}
        self.screen = None
        self.group = None
        self.fb = bytearray(240 * 320 * 2)
        self.stock_calls = []
        # ADM pool header: magic, busy halfword at +6
        uc.mem_write(POOL, struct.pack("<IHH", 0x20101027, 0, 0))
        self.w32(0xF00DABB8, 0 if no_pool else POOL)
        uc.mem_write(0xF00D9D28, struct.pack("<H", CUR_APP))
        self.w32(0xF00E3AE4, STUB_COLOR | 1)
        self.w32(0xF017AE30, STUB_GLOBAL_EXEC | 1)
        uc.mem_write(LAYER, struct.pack("<IHHHB", 0, 240, 320, 0, 16))
        uc.mem_write(LAYER + 32, struct.pack("<I", FRAMEBUF))
        uc.mem_write(LAYER + 40, struct.pack("<hhhh", 0, 0, 239, 319))
        uc.mem_write(LCD + 4, struct.pack("<I", LAYER))
        self.w32(0xF00E3AE0, LAYER)
        self.w32(0xF0126D44, LCD)
        self.heap = HEAP
        stubs = {
            0x100405DC: self.fs_open, 0x100405E6: self.fs_close, 0x1003FFA4: self.fs_read,
            0x1003E8C6: self.fs_size, 0x1005BCE0: self.fs_drive,
            0x1003DBCC: self.fs_write, 0x10059F98: self.fs_seek,
            0x10338A10: self.asm_alloc, 0x103387E8: self.asm_free, 0x1005B130: self.adm_max,
            0x10338970: self.group_create, 0x10338978: self.group_enter,
            0x103389D8: self.group_close, 0x103389F8: self.exists, 0x1037A530: self.timer_exists,
            0x10338988: self.active_group, 0x10377AA0: self.get_key,
            0x10338A98: self.scrn_enter, 0x103766A0: self.set_key,
            0x1037CA00: self.start_timer, 0x102F73F4: self.stop_timer,
            0x10035A04: self.draw_rect, 0x1003A380: self.blt,
            STUB_COLOR: self.color, STUB_GLOBAL_EXEC: self.global_exec,
        }
        self.stubs = stubs
        self.image = image
        for addr in stubs:
            uc.hook_add(UC_HOOK_CODE, self._dispatch, begin=addr, end=addr)
        uc.hook_add(UC_HOOK_CODE, lambda u, a, s, d: u.emu_stop(), begin=RET_TRAP, end=RET_TRAP)
        self.player_rc = player_rc
        if player_rc is not None:       # first entry into the image goes through SHIM
            self.shimmed = False
            uc.hook_add(UC_HOOK_CODE, self._shim_entry, begin=HEAP, end=HEAP + 0x100000)

    # -- memory helpers
    def r32(self, a):
        return struct.unpack("<I", self.uc.mem_read(a, 4))[0]

    def w32(self, a, v):
        self.uc.mem_write(a, struct.pack("<I", v & 0xFFFFFFFF))

    def reg(self, r):
        return self.uc.reg_read(r)

    def arg(self, i):
        if i < 4:
            return self.reg((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)[i])
        return self.r32(self.reg(UC_ARM_REG_SP) + 4 * (i - 4))

    def wstr(self, a):
        out = []
        while True:
            c = struct.unpack("<H", self.uc.mem_read(a + 2 * len(out), 2))[0]
            if c == 0:
                return "".join(out)
            out.append(chr(c))

    # -- call plumbing
    def arm_stub(self, addr):
        """True if the real firmware at addr is an ARM LDR-PC stub (ARM state)."""
        if ROM <= addr < ROM + ROM_SIZE:
            code = self.image[addr - ROM:addr - ROM + 4]
        elif ROM + ROM_SIZE <= addr < ALICE_IMAGE_END:
            code = alice()[addr - ROM - ROM_SIZE:addr - ROM - ROM_SIZE + 4]
        else:
            return False        # RAM stubs (function pointers set with the Thumb bit)
        return bytes(code) == ARM_LDR_PC_STUB

    def _dispatch(self, uc, addr, size, _):
        thumb = bool(uc.reg_read(UC_ARM_REG_CPSR) & 0x20)
        arm = self.arm_stub(addr)
        assert thumb != arm, (f"CPU mode: 0x{addr:08x} entered in {'Thumb' if thumb else 'ARM'} state, "
                              f"firmware there is {'an ARM LDR-PC stub' if arm else 'Thumb code'} "
                              f"(called from 0x{uc.reg_read(UC_ARM_REG_LR):08x})")
        ret = self.stubs[addr]()
        if ret is not None:
            uc.reg_write(UC_ARM_REG_R0, ret & 0xFFFFFFFF)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def _shim_entry(self, uc, addr, size, _):
        if self.shimmed or not self.allocs or addr != self.r32(self.allocs[0][0] + 12):
            return
        self.shimmed = True
        # push {r4,lr}; ldr r4,[pc,#8]; blx r4; movs r0,#rc; pop {r4,pc}; pad; .word entry|1
        code = struct.pack("<6HI", 0xB510, 0x4C02, 0x47A0, 0x2000 | self.player_rc, 0xBD10, 0, addr | 1)
        uc.mem_write(SHIM, code)
        uc.reg_write(UC_ARM_REG_PC, SHIM | 1)

    SAVED = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP,
             UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR) + \
        tuple(getattr(arm_const, f"UC_ARM_REG_R{i}") for i in range(4, 13))

    def call(self, fn, *args):
        """Runs fn(*args) to RET_TRAP. From inside a stub (depth > 0) this is a
        nested emulation below the current stack; the caller's registers are
        restored afterwards (the stub then returns to its LR as usual)."""
        uc = self.uc
        saved = [uc.reg_read(r) for r in self.SAVED] if self.depth else None
        sp = (uc.reg_read(UC_ARM_REG_SP) - 0x400) & ~7 if self.depth else STACK_TOP
        regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
        for r, v in zip(regs, args):
            uc.reg_write(r, v)
        uc.reg_write(UC_ARM_REG_SP, sp)
        uc.reg_write(UC_ARM_REG_LR, RET_TRAP | 1)
        uc.reg_write(UC_ARM_REG_CPSR, uc.reg_read(UC_ARM_REG_CPSR) & ~0x80)  # MMI task: IRQs on
        self.depth += 1
        try:
            uc.emu_start(fn, RET_TRAP, count=self.EMU_BUDGET)
        except UcError as e:
            raise AssertionError(f"emulation fault at 0x{uc.reg_read(UC_ARM_REG_PC):08x}: {e}")
        finally:
            self.depth -= 1
        pc = uc.reg_read(UC_ARM_REG_PC)
        assert pc == RET_TRAP, f"call 0x{fn:08x} did not return (pc 0x{pc:08x}; budget exhausted?)"
        assert uc.reg_read(UC_ARM_REG_SP) == sp, "stack imbalance"
        r0 = uc.reg_read(UC_ARM_REG_R0)
        if saved:
            for r, v in zip(self.SAVED, saved):
                uc.reg_write(r, v)
        return r0

    # -- firmware stubs
    def fs_drive(self):
        assert (self.arg(0), self.arg(1), self.arg(2)) == (0x10, 1, 1)
        return ord(self.drive) if self.drive else 0xFFFFFFFE

    def fs_open(self):
        name, flags = self.wstr(self.arg(0)), self.arg(1)
        if flags == 0x10000:            # FS_CREATE: only the diagnostic log writes
            assert name.endswith(":\\acelog.txt"), name
            self.files.setdefault(name, bytearray())
        else:
            assert flags == 0x100
            self.log.append(("open", name, flags))
        if name not in self.files:
            return -1
        h = 0x100 + len(self.handles)
        while h in self.handles:
            h += 1
        self.handles[h] = [self.files[name], 0]
        return h

    def fs_seek(self):
        h, off, whence = self.arg(0), self.arg(1), self.arg(2)
        assert (off, whence) == (0, 2), "log only seeks to the end"
        self.handles[h][1] = len(self.handles[h][0])
        return self.handles[h][1]

    def fs_write(self):
        h, buf, n, wr = (self.arg(i) for i in range(4))
        data, pos = self.handles[h]
        assert isinstance(data, bytearray) and pos == len(data), "write to a read-only file"
        data += self.uc.mem_read(buf, n)
        self.handles[h][1] = len(data)
        self.w32(wr, n)
        return 0

    def acelog(self, drive):
        """Lines of <drive>:\\acelog.txt as (tag, text, a, b) tuples."""
        out = []
        for line in bytes(self.files.get(drive + ":\\acelog.txt", b"")).decode().splitlines():
            head, a, b = line.rsplit(" ", 2)
            tag, text = head.split(" ", 1)
            out.append((tag, text, int(a, 16), int(b, 16)))
        return out

    def fs_close(self):
        h = self.arg(0)
        assert h in self.handles, "close of unknown handle"
        del self.handles[h]
        return 0

    def fs_size(self):
        self.w32(self.arg(1), len(self.handles[self.arg(0)][0]))
        return 0

    def fs_read(self):
        h, buf, n, rd = (self.arg(i) for i in range(4))
        data, pos = self.handles[h]
        chunk = data[pos:pos + n]
        if self.short_read and pos > 0:
            chunk = chunk[:-4]          # the body read comes up short
        self.uc.mem_write(buf, bytes(chunk))
        self.handles[h][1] = pos + len(chunk)
        self.w32(rd, len(chunk))
        return 0

    def adm_max(self):
        assert self.arg(0) == POOL
        return self.max_free

    def asm_alloc(self):
        """0x10338A10 (app_id, size, flags, 0, line); app 0 = current app."""
        app, size, flags = self.arg(0), self.arg(1), self.arg(2)
        assert app == 0 and flags == 0, (app, flags)
        assert not self.reg(UC_ARM_REG_CPSR) & 0x80, "ASM takes a mutex: IRQs must stay on"
        if self.alloc_fails:
            return 0
        p = self.heap
        self.heap = (p + size + 31) & ~31
        self.allocs.append((p, size))
        return p

    def asm_free(self):
        """0x103387E8 (app_id, ptr, 0, line); a stale pointer crashes the real list walk."""
        app, ptr = self.arg(0), self.arg(1)
        assert app == 0
        assert ptr in [a for a, _ in self.allocs] and ptr not in self.frees, "free of a dead block"
        self.frees.append(ptr)
        return 0

    def exists(self):
        return 1 if self.arg(0) in self.nodes else 0

    def timer_exists(self):
        return 1 if self.arg(0) in self.busy_timers or self.arg(0) in self.timers else 0

    def group_create(self):
        """0xF0367F44: gid, or 0 on failure."""
        self.group = dict(parent=self.arg(0), gid=self.arg(1), proc=self.arg(2), user=self.arg(3))
        self.log.append(("group_create", self.group["gid"]))
        if self.create_fails:
            self.group = None
            return 0
        self.nodes.add(self.arg(1))
        return self.arg(1)

    def group_enter(self):
        """0xF0364600: gid, or 0 after closing the group itself (0xF036464E)."""
        assert self.arg(0) == GROUP_ID and self.arg(1) == 1
        self.log.append(("group_enter",))
        if self.enter_fails:
            self.log.append(("group_close", GROUP_ID, "by group_enter"))
            self._close(GROUP_ID)
            return 0
        return GROUP_ID

    def active_group(self):
        return GROUP_ID if ("group_enter",) in self.log and not self.enter_fails else 0

    def group_close(self):
        self.log.append(("group_close", self.arg(0)))
        self._close(self.arg(0))

    def _close(self, gid):
        if gid != GROUP_ID or gid not in self.nodes or self.close_ignored:
            return
        if self.sync_deinit:
            self.deinit_group()     # nested: the proc runs inside group_close

    def scrn_enter(self):
        self.screen = dict(parent=self.arg(0), sid=self.arg(1), exit=self.arg(2),
                           entry=self.arg(3), type=self.arg(4))
        self.log.append(("scrn_enter", self.screen["parent"], self.screen["sid"]))
        if self.scrn_ok:
            self.nodes.add(self.arg(1))
        return 1 if self.scrn_ok else 0

    def get_key(self):
        return self.keys.get((self.arg(0), self.arg(1)), 0)

    def set_key(self):
        self.keys[(self.arg(1), self.arg(2))] = self.arg(0)

    def start_timer(self):
        self.timers[self.arg(0)] = (self.arg(1), self.arg(2))
        self.log.append(("start_timer", self.arg(0), self.arg(1)))

    def stop_timer(self):
        self.timers.pop(self.arg(0), None)

    def color(self):
        a, r, g, b = (self.arg(i) for i in range(4))
        assert a == 255
        return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)

    def draw_rect(self):
        x1, y1, x2, y2, c = (self.arg(i) for i in range(5))
        for y in range(max(0, y1), min(319, y2) + 1):
            for x in range(max(0, x1), min(239, x2) + 1):
                struct.pack_into("<H", self.fb, 2 * (y * 240 + x), c)

    def blt(self):
        self.log.append(("blt", self.arg(0), self.arg(1), self.arg(2), self.arg(3)))
        return 0

    def global_exec(self):
        assert self.r32(0xF017AE38) == self.arg(1), "path global not set"
        assert self.r32(0xF017AE3C) == self.arg(2), "info global not set"
        self.stock_calls.append((self.arg(0), self.wstr(self.arg(1)), self.arg(2)))

    # -- scenario helpers
    def launch(self):
        self.uc.mem_write(PATH_BUF, u16s(self.video))
        self.call(LOADER_EXEC, PLAY_MENU, PATH_BUF, INFO_BUF)
        assert not self.handles, "file handle leaked"

    def deinit_group(self):
        """What the framework does when the group closes: screen exit, then group DEINIT."""
        if self.screen:
            self.call(self.screen["exit"])
        self.deinits += 1
        self.uc.mem_write(EVT_BUF, struct.pack("<HHI", 15, 12, self.group["user"]))
        self.call(self.group["proc"], EVT_BUF)
        self.nodes -= {GROUP_ID, SCREEN_ID}

    def fire(self, timer_id):
        """A one-shot timer expires: removed, then its callback runs."""
        _, cb = self.timers.pop(timer_id)
        self.call(cb)

    def watch(self, addr, tag):
        """Records (tag, frees so far) whenever code at addr runs."""
        self.uc.hook_add(UC_HOOK_CODE, lambda u, a, s, d: self.on_deinit_calls.append((tag, list(self.frees))),
                         begin=addr & ~1, end=addr & ~1)

    def ppm(self, path):
        out = bytearray(b"P6 240 320 255\n")
        for i in range(0, len(self.fb), 2):
            c = struct.unpack_from("<H", self.fb, i)[0]
            out += bytes(((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3))
        with open(path, "wb") as f:
            f.write(out)


def expect_stock(p, why, reason=None):
    assert p.stock_calls == [(PLAY_MENU, p.video, INFO_BUF)], f"{why}: stock not called once"
    assert p.r32(0xF017AE38) == 0 and p.r32(0xF017AE3C) == 0, f"{why}: globals not cleared"
    assert len(p.frees) == len(p.allocs), f"{why}: leak {p.allocs} vs {p.frees}"
    assert not p.timers, f"{why}: timers left armed {p.timers}"
    log = p.acelog("E")
    if reason is not None and log:     # diagnostic build: the logged reason
        assert log[-1][0] == "stock" and log[-1][2] == reason, (why, log[-1])


def ctx_of(p):
    return p.allocs[0][0]


def exit_via_key(p):
    """Key -> request_exit -> 10 ms close timer; returns the close callback."""
    p.call(next(iter(p.keys.values())))
    ms, close_cb = p.timers[TIMER_CLOSE]
    assert ms == 10 and 0x1008F800 <= close_cb < 0x10090000
    return close_cb


def test_happy(image, player, ppm):
    p = Phone(image, player)
    p.launch()
    assert not p.stock_calls
    assert len(p.allocs) == 1 and not p.frees
    ctx, size = p.allocs[0]
    g = p.group
    assert (g["parent"], g["gid"], g["user"]) == (5, GROUP_ID, ctx)
    assert g["proc"] & 1 and 0x1008F800 <= g["proc"] < 0x10090000, "group proc must live in flash"
    s = p.screen
    assert (s["parent"], s["sid"], s["type"]) == (GROUP_ID, SCREEN_ID, 0)
    assert s["exit"] & 1 and s["entry"] & 1 and s["entry"] > ctx, "screen fns must be relocated"
    assert len(p.keys) == 49 and all(t == 1 for (_, t) in p.keys), "49 KEY_EVENT_UP handlers"
    assert p.timers[TIMER_P0][0] == 10000
    assert ("blt", 0, 0, 239, 319) in p.log
    # ctx contents
    assert p.r32(ctx) == CTX_MAGIC and p.r32(ctx + 4) & 1
    assert p.wstr(ctx + 32) == VIDEO_PATH
    assert p.r32(ctx + CTX_ON_DEINIT) == 0 and p.r32(ctx + CTX_LDR_PRIVATE) == 0, \
        "on_deinit starts 0, the launch record is unhooked after the entry call"
    image_addr = p.r32(ctx + 12)
    assert p.r32(image_addr + 4) == 0x50454341
    if ppm:
        p.ppm(ppm)
    # top-left pixel red, background navy
    assert struct.unpack_from("<H", p.fb, 0)[0] == 0xF800
    assert struct.unpack_from("<H", p.fb, 2 * (290 * 240 + 120))[0] == ((96 >> 3))
    # the player registers an on_deinit (its screen exit fn stands in for one)
    p.w32(ctx + CTX_ON_DEINIT, s["exit"])
    p.watch(s["exit"], "exit")
    # any key -> deferred close, nothing freed yet
    close_cb = exit_via_key(p)
    assert TIMER_P0 not in p.timers
    assert not p.frees
    # close: the group still exists afterwards (de-init is asynchronous here),
    # so the loader re-arms the close timer
    p.call(close_cb)
    assert p.log[-2:] == [("group_close", GROUP_ID), ("start_timer", TIMER_CLOSE, 200)], p.log[-2:]
    ms, retry = p.timers[TIMER_CLOSE]
    assert ms == 200 and retry != close_cb and 0x1008F800 <= retry < 0x10090000, "close retry"
    p.deinit_group()
    assert p.frees == [ctx], "DEINIT must free the block"
    assert p.r32(ctx) == 0, "magic cleared before free"
    assert not p.timers, "DEINIT stops every ACE timer (including the close retry)"
    # framework's screen exit, then on_deinit from the group proc, both before the free
    assert p.on_deinit_calls == [("exit", []), ("exit", [])], p.on_deinit_calls
    # a second DEINIT (or a foreign one) must not double free
    p.call(p.group["proc"], EVT_BUF)
    assert p.frees == [ctx]
    print(f"happy path ok: block 0x{ctx:08x} ({size} bytes), image at 0x{image_addr:08x}; "
          "on_deinit before free; close retried while the group exists")


def test_sync_close(image, player):
    """group_close de-inits synchronously (the proc runs inside it)."""
    p = Phone(image, player, sync_deinit=True)
    p.launch()
    ctx = ctx_of(p)
    p.call(exit_via_key(p))
    assert p.deinits == 1 and p.frees == [ctx], "synchronous DEINIT frees the block"
    assert not p.timers, "no close retry once the group is gone"
    print("sync close ok: DEINIT inside group_close frees once, no retry")


def test_close_bounded(image, player):
    """A group that never closes: one try + 3 retries, then the loader gives up."""
    p = Phone(image, player, close_ignored=True)
    p.launch()
    exit_via_key(p)
    for _ in range(4):
        p.fire(TIMER_CLOSE)
    assert TIMER_CLOSE not in p.timers, "close retries must be bounded"
    assert sum(1 for e in p.log if e[:2] == ("group_close", GROUP_ID)) == 4
    assert not p.frees
    print("close retry ok: 4 attempts, then stops")


def test_ui_failures(image, player):
    # group_create fails: nothing references ctx, stock runs, block freed
    p = Phone(image, player, create_fails=True)
    p.launch()
    expect_stock(p, "group_create fails", 0x101)
    assert ("group_enter",) not in p.log
    print("ui ok: group_create 0 -> stock, freed")

    # group_enter fails, firmware's own close de-inits synchronously inside it:
    # the proc must not free while the player's code is still on the stack
    p = Phone(image, player, enter_fails=True, sync_deinit=True)
    p.launch()
    assert p.deinits == 1
    expect_stock(p, "group_enter fails (sync DEINIT)", 0x101)
    assert len(p.frees) == 1
    print("ui ok: group_enter 0 + synchronous DEINIT -> freed after the entry returns, stock")

    # group_enter fails, DEINIT comes later: the group owns ctx until then
    p = Phone(image, player, enter_fails=True)
    p.launch()
    ctx = ctx_of(p)
    assert p.stock_calls == [(PLAY_MENU, p.video, INFO_BUF)], "player declined: stock"
    assert not p.frees, "the pending DEINIT owns the block"
    assert p.r32(ctx + CTX_LDR_PRIVATE) == 0, "launch record must not outlive run_ace"
    p.deinit_group()
    assert p.frees == [ctx]
    print("ui ok: group_enter 0 + deferred DEINIT -> stock now, freed by the DEINIT")

    # ui_begin succeeded, then the player returns nonzero: ignored
    p = Phone(image, player, player_rc=7)
    p.launch()
    assert p.shimmed and not p.stock_calls, "nonzero after ui_begin must not run stock"
    assert not any(e[0] == "group_close" for e in p.log) and not p.frees
    p.call(exit_via_key(p))
    p.deinit_group()
    assert p.frees == [ctx_of(p)]
    print("ui ok: player rc 7 after ui_begin ignored, normal exit")


def bad_players(player):
    magic, abi, image_size, bss, reloc_off, count, _ = player_hdr(player)
    out = []
    data = bytearray(player)
    struct.pack_into("<I", data, reloc_off, image_size)          # just past the image
    out.append(("reloc past image", with_checksum(data), ERR_RELOC))
    data = bytearray(player)
    struct.pack_into("<I", data, reloc_off, HDR_OFF + 12)         # hdr.reloc_off
    out.append(("reloc into header", with_checksum(data), ERR_RELOC))
    data = bytearray(player)
    data[HDR_END + 8] ^= 0x40
    out.append(("bad checksum", bytes(data), ERR_CHECKSUM))
    data = bytearray(player)
    struct.pack_into("<I", data, HDR_OFF + 4, 1)                  # an ABI 1 player
    out.append(("old ABI 1 header", with_checksum(data), ERR_HEADER))
    data = bytearray(player)
    data[4] ^= 0xFF
    out.append(("bad magic", bytes(data), ERR_HEADER))
    out.append(("truncated", player[:-4], ERR_HEADER))
    return out


def test_fallbacks(image, player):
    cases = [
        ("no file", dict(files={}), ERR_OPEN),
        ("pool too small", dict(max_free=64), ERR_POOL),
        ("alloc fails", dict(alloc_fails=True), ERR_ALLOC),
        ("no ASM pool", dict(no_pool=True), ERR_POOL),
        ("short read", dict(short_read=True), ERR_READ),
        ("ids in use", dict(node_exists=True), 0x101),
        ("no drive letter", dict(drive=None, files={}), ERR_OPEN),
    ] + [(why, dict(files={"E:\\aceplayer.bin": data}), reason)
         for why, data, reason in bad_players(player)]
    for why, kw, reason in cases:
        p = Phone(image, player, **kw)
        p.launch()
        expect_stock(p, why, reason)
        assert p.group is None, f"{why}: group created"
        print(f"fallback ok: {why}")

    # the video's own drive is tried first, so a wrong card letter costs nothing
    p = Phone(image, player, drive="D")
    p.launch()
    opens = [e[1] for e in p.log if e[0] == "open"]
    assert opens == ["E:\\aceplayer.bin"], opens
    assert not p.stock_calls
    print("drive ok: video drive first")

    # video on C:, card reported as D:, player only on E: -> C, D, then E
    p = Phone(image, player, drive="D", video="c:\\clip.avi")
    p.launch()
    opens = [e[1] for e in p.log if e[0] == "open"]
    assert opens == ["C:\\aceplayer.bin", "D:\\aceplayer.bin", "E:\\aceplayer.bin"], opens
    assert not p.stock_calls
    print("drive ok: C: then D: then E:")

    # scrn_enter returns 0 = entry deferred by the framework: the player still
    # owns the UI (no stock), and its timeout closes the group if it never shows
    p = Phone(image, player, scrn_ok=False)
    p.launch()
    assert not p.stock_calls and ("group_close", GROUP_ID) not in p.log
    ms, cb = p.timers[TIMER_P0]
    assert ms == 10000
    p.call(cb)
    p.call(p.timers[TIMER_CLOSE][1])
    assert ("group_close", GROUP_ID) in p.log
    p.screen = None
    p.deinit_group()
    assert p.frees == [p.allocs[0][0]]
    print("deferred ok: scrn_enter 0 -> player keeps the UI, timeout closes it")


def test_mode_check(image, player):
    """The CPU-mode assert must catch a single flipped Thumb bit in the loader."""
    loader = image[0x8F800:0x90000]
    for target, flipped in ((0x10338A10, 0x10338A11), (0x100405DD, 0x100405DC)):
        off = loader.find(struct.pack("<I", target))
        assert off >= 0 and off % 4 == 0, hex(target)
        bad = bytearray(image)
        struct.pack_into("<I", bad, 0x8F800 + off, flipped)
        p = Phone(bytes(bad), player)
        try:
            p.launch()
        except AssertionError as e:
            assert "CPU mode" in str(e), e
            print(f"mode check ok: 0x{target:08x} -> 0x{flipped:08x} caught ({e})")
            continue
        raise AssertionError(f"flipped literal 0x{flipped:08x} not caught")


def test_diag_log(image, player):
    """ACE_LDR_LOG build: the lines the device log is read against (README, "Diagnostics")."""
    p = Phone(image, player)
    p.launch()
    log = p.acelog("E")
    if not log:
        assert not any(n.endswith("acelog.txt") for n in p.files), "normal loader must not log"
        return False
    assert "C:\\acelog.txt" not in p.files, "no C: mirror"
    tags = [l[0] for l in log]
    assert tags == ["entry", "open", "pool", "call", "ui", "ret"], tags
    assert log[0][1:3] == (VIDEO_PATH, (PLAY_MENU << 16) | CUR_APP), log[0]
    assert STACK_TOP - 0x100 < log[0][3] < STACK_TOP and log[0][3] % 4 == 0, f"SP {log[0][3]:x}"
    assert log[1][1:] == ("E:\\aceplayer.bin", 0x100, (ord("E") << 8) | 0)
    assert log[2][2] == 0x80000 - 32 and log[2][3] == p.allocs[0][1]
    assert log[3][3] == ctx_of(p)
    assert log[4][2:] == (0x100, GROUP_ID), log[4]      # no ids busy | created << 8, entered
    assert log[-1][2:] == (0, 1), log[-1]

    # 16 KB cap: a full log is left alone, one just under the cap gets one more line
    for pre, lines in ((LOG_MAX, 0), (LOG_MAX - 10, 1)):
        p = Phone(image, player, files={"E:\\aceplayer.bin": player, "E:\\acelog.txt": bytearray(pre)})
        p.launch()
        grown = bytes(p.files["E:\\acelog.txt"][pre:])
        assert grown.count(b"\r\n") == lines, (pre, grown)
    print("diag log ok: no C: mirror, stops at 16 KB")
    return True


def test_diag_player(image, player):
    """aceplayer_diag.bin: its log lines, the direct buffer write, ticks and exit."""
    p = Phone(image, player)
    p.launch()
    assert not p.stock_calls, "diag player must take over"
    tags = [l[0] for l in p.acelog("E") if l[0].startswith("p_")]
    assert tags[:4] == ["p_main", "p_ctx", "p_ui", "p_tmr"], tags
    assert "p_scrn" in tags and tags[-1] == "p_keys", tags
    log = {l[0]: l[2:] for l in p.acelog("E")}
    assert log["p_ui"] == (0, GROUP_ID) and log["p_tmr"] == (1, 0)
    assert log["p_layer"] == (LAYER, FRAMEBUF) and log["p_lwh"] == ((240 << 16) | 320, 16)
    assert log["p_px"] == (1, 0) and log["p_keys"] == (3, 0)
    assert log["p_color"][0] == 0xF800
    px = struct.unpack("<H", p.uc.mem_read(FRAMEBUF + 2 * (300 * 240 + 10), 2))[0]
    assert px == 0x07E0, "direct write must land in the layer buffer"
    # deferred screen entry still takes over; ten 1 s ticks then exit
    for n in range(1, 11):
        ms, cb = p.timers[TIMER_P0]
        assert ms == 1000
        p.call(cb)
    assert p.acelog("E")[-1][0] == "p_exit" and p.acelog("E")[-1][2:] == (10, 2)
    assert TIMER_CLOSE in p.timers
    # a key-up leaves immediately
    p = Phone(image, player)
    p.launch()
    p.call(p.keys[(10, 1)])
    assert p.acelog("E")[-1][0] == "p_exit" and p.acelog("E")[-1][3] == 1
    print("diag player ok: " + " | ".join(tags))


def main():
    global ALICE_PATH
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("player")
    ap.add_argument("--ppm")
    ap.add_argument("--image", dest="more", action="append", default=[])
    ap.add_argument("--diag-player")
    ap.add_argument("--alice", default=ALICE_PATH, help="unpacked ALICE, for the CPU-mode check")
    a = ap.parse_args()
    ALICE_PATH = a.alice
    player = open(a.player, "rb").read()
    for i, path in enumerate([a.image] + a.more):
        print(f"== {path}")
        image = open(path, "rb").read()
        test_happy(image, player, a.ppm if i == 0 else None)
        test_sync_close(image, player)
        test_close_bounded(image, player)
        test_ui_failures(image, player)
        test_fallbacks(image, player)
        test_mode_check(image, player)
        if test_diag_log(image, player):
            print("diag log checked")
            if a.diag_player:
                test_diag_player(image, open(a.diag_player, "rb").read())
        else:
            print("no acelog.txt (non-diag build)")
    print("all emulation tests passed")


if __name__ == "__main__":
    main()
