#!/usr/bin/env python3
"""emu_module.py - run the real build/aceplayer.bin through the flashed loader
under Unicorn, reusing hook/tests/emu_test.py's Phone (firmware stubs at their
real addresses). Adds the services only this player uses: FS_Seek, FS_Write,
the 32 kHz counter, the active GDI layer and the MDI audio API (a small fake
audio engine that records every call). Checks playback, keys, screen
exit/re-entry, exit-without-leaks, the stock fallback for non-MJPEG files and
the audio call sequence with a sidecar, and estimates ARM instructions per
decoded 320x240 frame.

    make module && <python-with-unicorn> -I tests/emu_module.py \
        hook/build/patch/<dump>-ace.bin build/aceplayer.bin tests/fixtures
"""
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "hook", "tests"))
sys.path.insert(0, HERE)
import emu_test as E  # noqa: E402
from gen_test_media import build_mjpeg_avi  # noqa: E402
from unicorn import UC_HOOK_BLOCK  # noqa: E402

LAYER = 0xF0580000      # fake gdi_layer_struct
FB = 0xF0590000         # its 240x320 RGB565 buffer
TICKS_PER_MS = 32.768
SIDE_PATH = E.VIDEO_PATH[:-3] + "mp3"
S150_PATH = E.VIDEO_PATH[:-3] + "s150.mp3"     # time-stretched sidecars (ace_av_sidecar_ext)
S200_PATH = E.VIDEO_PATH[:-3] + "s200.amr"
RES_PATH = "E:\\aceplayer.res"
RES_SIZE = 4 + 4 + 3 * 4 * 32 + 4      # ace_resume_db_t (RES2: + volume)
MDI_TERMINATED, MDI_EOF, MDI_BUSY, MDI_FAIL = -9006, -9005, -9002, -9001
U32 = 0xFFFFFFFF
FS_READ = 0x1003FFA4    # FS_Read stub address (hook/tests/emu_test.py)


class PlayerPhone(E.Phone):
    EMU_BUDGET = 400_000_000    # decoding needs more than the loader test's budget

    def __init__(self, image, player, files, **kw):
        super().__init__(image, player, files=files, **kw)
        self.ticks = 0
        self.written = {}
        self.counter = [0]

        def blk(u, a, size, d):
            t = u.reg_read(E.UC_ARM_REG_CPSR) & 0x20
            self.counter[0] += size // (2 if t else 4)
        self.uc.hook_add(UC_HOOK_BLOCK, blk)
        uc = self.uc
        uc.mem_write(LAYER, bytes(400))
        struct.pack_into("<HH", bytearray(4), 0, 240, 320)
        uc.mem_write(LAYER + 4, struct.pack("<HH", 240, 320))
        uc.mem_write(LAYER + 10, bytes([16]))
        self.w32(LAYER + 32, FB)
        self.w32(0xF00E3AE0, LAYER)
        # MDI audio (src/ace_audio.h): the fake engine plays one file at a time
        self.audio = []          # every call, in order
        self.aplay = None        # current play: cb, user, pos, t (ticks), paused
        self.pending = []        # completion callbacks to deliver on the MMI task
        self.play_ret = 0
        extra = {0x10059F98: self.fs_seek, 0x1003DBCC: self.fs_write, 0x1004545C: self.get_ticks,
                 0x103652EC: self.a_play, 0x103680F0: self.a_stop, 0x10431838: self.a_pause,
                 0x10431890: self.a_resume, 0x10421B6C: self.a_progress,
                 0x10378816: self.a_volume, 0x1034F460: self.a_mute,
                 0x1037A614: self.a_suspend_bg, 0x1037A11C: self.a_resume_bg}
        for a, fn in extra.items():
            if a not in self.stubs:     # Phone already hooks FS_Seek/FS_Write: a second
                uc.hook_add(E.UC_HOOK_CODE, self._dispatch, begin=a, end=a)  # hook would run twice
            self.stubs[a] = fn

    def fs_open(self):
        name, flags = self.wstr(self.arg(0)), self.arg(1)
        self.log.append(("open", name, flags))
        if flags == 0x20000:                    # FS_CREATE_ALWAYS
            self.files[name] = b""
            self.written[name] = bytearray()
        elif flags != 0x100 or name not in self.files:
            return -1
        h = 0x100 + len(self.log)
        self.handles[h] = [self.files[name], 0, name]
        return h

    def launch(self):  # the player keeps the clip open while its screen is up
        self.uc.mem_write(E.PATH_BUF, E.u16s(E.VIDEO_PATH))
        self.call(E.LOADER_EXEC, E.PLAY_MENU, E.PATH_BUF, E.INFO_BUF)
        if self.stock_calls:
            assert not self.handles, "file handle leaked on fallback"

    def fs_read(self):
        h, buf, n, rd = (self.arg(i) for i in range(4))
        data, pos = self.handles[h][0], self.handles[h][1]
        chunk = data[pos:pos + n]
        self.uc.mem_write(buf, bytes(chunk))
        self.handles[h][1] = pos + len(chunk)
        self.w32(rd, len(chunk))
        return 0

    def fs_seek(self):
        h, off, whence = self.arg(0), self.arg(1), self.arg(2)
        assert h in self.handles and whence in (0, 1, 2)  # begin/current/end (0x1003F7B0)
        size = len(self.handles[h][0])
        pos = off + (0, self.handles[h][1], size)[whence]
        if not 0 <= pos <= size:
            return -1
        self.handles[h][1] = pos
        return pos

    def fs_write(self):
        h, buf, n, wr = (self.arg(i) for i in range(4))
        self.written[self.handles[h][2]] += self.uc.mem_read(buf, n)
        self.w32(wr, n)
        return 0

    # -- MDI audio fake. The firmware calls the callback of a play it stops or
    # pre-empts with -9006 synchronously; here it is delivered right after the
    # player's handler returns, which the player must treat the same way
    # (stale tag: ignored).
    def call(self, fn, *args):
        r = super().call(fn, *args)
        while self.pending:
            cb, res, user = self.pending.pop(0)
            super().call(cb, res & U32, user)
        return r

    def a_pos(self):
        a = self.aplay
        return a["pos"] + (0 if a["paused"] else int((self.ticks - a["t"]) / TICKS_PER_MS))

    def a_play(self):
        path, start, end, style = self.wstr(self.arg(0)), self.arg(1), self.arg(2), self.arg(3) & 0xFF
        cache, cb, user, vol, out = (self.arg(i) for i in range(4, 9))
        self.audio.append(("play", path, start, end, style, cache, vol & 0xFF, out & 0xFF))
        if self.play_ret:
            return self.play_ret
        if self.aplay:
            self.pending.append((self.aplay["cb"], MDI_TERMINATED, self.aplay["user"]))
        self.aplay = dict(cb=cb, user=user, pos=start, t=self.ticks, paused=False)
        return 0

    def a_stop(self):
        self.audio.append(("stop",))
        if self.aplay:
            self.pending.append((self.aplay["cb"], MDI_TERMINATED, self.aplay["user"]))
        self.aplay = None
        return 0

    def a_pause(self):
        self.audio.append(("pause", self.arg(0), self.arg(1)))
        a = self.aplay
        assert a and not a["paused"] and (a["cb"], a["user"]) == (self.arg(0), self.arg(1))
        a["pos"], a["paused"] = self.a_pos(), True
        return 0

    def a_resume(self):
        self.audio.append(("resume", self.arg(0), self.arg(1)))
        a = self.aplay
        assert a and a["paused"] and (a["cb"], a["user"]) == (self.arg(0), self.arg(1))
        a["t"], a["paused"] = self.ticks, False
        return 0

    def a_progress(self):
        self.audio.append(("progress",))
        if not self.aplay:
            self.w32(self.arg(0), 0)
            return MDI_FAIL
        self.w32(self.arg(0), self.a_pos())
        return 0

    def a_finish(self, res):
        """MED reports the end of the current play (PLAY_FINISH_IND)."""
        a, self.aplay = self.aplay, None
        self.call(a["cb"], res & U32, a["user"])

    def a_volume(self):
        self.audio.append(("volume", self.arg(0) & 0xFF, self.arg(1) & 0xFF))

    def a_mute(self):
        self.audio.append(("mute", self.arg(0) & 0xFF, self.arg(1) & 0xFF))

    def a_suspend_bg(self):
        self.audio.append(("suspend_bg",))

    def a_resume_bg(self):
        self.audio.append(("resume_bg",))

    def take_audio(self, kinds=None):
        """Audio calls since the last take (optionally only these kinds)."""
        out, self.audio = self.audio, []
        return [c for c in out if kinds is None or c[0] in kinds]

    def get_ticks(self):
        return int(self.ticks) & 0xFFFFFFFF

    def fb_px(self, x, y):
        return struct.unpack("<H", self.uc.mem_read(FB + 2 * (y * 240 + x), 2))[0]

    def tick(self, ms):
        self.ticks += ms * TICKS_PER_MS
        delay, cb = self.timers.pop(E.TIMER_P0)
        self.call(cb)
        return delay


def jpeg(path_dir, color, w=320, h=240, label="x"):
    out = os.path.join(path_dir, f"f_{color.strip('#')}.jpg")
    subprocess.run(["magick", "-size", f"{w}x{h}", f"gradient:{color}-black", "-fill", "white",
                    "-pointsize", "40", "-annotate", "+20+120", label, "-strip",
                    "-sampling-factor", "2x2", "-quality", "75", out], check=True)
    return open(out, "rb").read()


def ucs2_hash(path):
    """ace_ucs2_hash (src/ace_path.c): FNV-1a over UCS-2 units, ASCII lower-cased."""
    h = 2166136261
    for ch in path:
        c = ord(ch) + 32 if "A" <= ch <= "Z" else ord(ch)
        h = ((h ^ (c & 0xFF)) * 16777619) & U32
        h = ((h ^ (c >> 8)) * 16777619) & U32
    return h


def resume_db(path, pos_ms, volume):
    """aceplayer.res (ace_resume_db_t, RES2) holding one position and the volume."""
    z = [0] * 31
    return (struct.pack("<II", 0x32534552, 1) + struct.pack("<32I", ucs2_hash(path), *z) +
            struct.pack("<32I", pos_ms, *z) + struct.pack("<32I", 1, *z) + struct.pack("<I", volume))


def near(c, r, g, b, tol=48):
    return (abs(((c >> 11) << 3) - r) < tol and abs((((c >> 5) & 63) << 2) - g) < tol
            and abs(((c & 31) << 3) - b) < tol)


def test_audio(image, player, clip):
    """Sidecar clip.mp3: the MDI audio call sequence over a whole session."""
    long_clip = bytearray(clip)
    i = long_clip.find(b"avih")
    struct.pack_into("<I", long_clip, i + 8, 15_000_000)    # 15 s per frame: 60 s clip
    files = {"E:\\aceplayer.bin": player, E.VIDEO_PATH: bytes(long_clip), SIDE_PATH: b"ID3",
             S150_PATH: b"ID3", S200_PATH: b"#!AMR\n",            # no 0.5x sidecar
             RES_PATH: resume_db(E.VIDEO_PATH, 10000, 5)}
    vol5, vol6 = 0x85, 0x86                                  # ACE_AUD_VOL_EX(level)
    p = PlayerPhone(image, player, dict(files))
    p.launch()
    assert not p.stock_calls and E.TIMER_P0 in p.timers
    assert ("open", SIDE_PATH, 0x100) in p.log, "sidecar not looked up"
    # entry: take over from background play, apply the saved volume, then play
    # at the resume offset (stored 10 s, rewound 2 s), once, default path
    calls = p.take_audio()
    assert calls == [("suspend_bg",), ("mute", 6, 0), ("volume", 6, vol5),
                     ("play", SIDE_PATH, 8000, 0, 2, 0, vol5, 4)], calls
    cb, user = p.aplay["cb"], p.aplay["user"]

    # the audio clock: polled while locking, then every ~300 ms
    for _ in range(10):
        p.tick(100)
    polls = len(p.take_audio(("progress",)))
    assert 3 <= polls <= 6, polls
    assert not p.take_audio(), "unexpected audio calls while playing"

    # pause / resume through the API with the same cb/user
    p.call(p.keys[(12, 0)])
    assert p.take_audio() == [("pause", cb, user)]
    p.tick(250)
    p.tick(250)
    assert not p.take_audio(("progress", "play", "stop")), "audio polled while paused"
    p.call(p.keys[(12, 0)])
    assert p.take_audio() == [("resume", cb, user)]
    for _ in range(3):
        p.tick(100)
    pos = p.a_pos()
    p.take_audio()

    # seek +10 s: stop, play at the new position; the -9006 of our stop is ignored
    p.call(p.keys[(16, 0)])
    calls = p.take_audio(("play", "stop", "pause", "resume"))
    assert [c[0] for c in calls] == ["stop", "play"], calls
    assert pos + 10000 - 200 <= calls[1][2] <= pos + 10000 + 200, (pos, calls)
    p.tick(100)
    assert not p.take_audio(("play", "stop")), "our own -9006 restarted the audio"
    cb, user = p.aplay["cb"], p.aplay["user"]

    # speed: stop + play that speed's stretched sidecar at video / speed; the
    # clock is file position x speed (checked through the seek target)
    def switch_speed(path, speed):
        vpos = p.a_pos()                                     # at 1x: file ms = video ms
        p.call(p.keys[(1, 0)])
        calls = p.take_audio(("play", "stop"))
        assert [c[:2] for c in calls] == [("stop",), ("play", path)], calls
        assert abs(calls[1][2] - vpos / speed) <= 200, (vpos, calls)
    for _ in range(3):
        p.tick(100)
    switch_speed(S150_PATH, 1.5)                             # 1.5x
    for _ in range(5):
        p.tick(100)
    vpos = p.a_pos() * 1.5
    p.call(p.keys[(16, 0)])                                  # seek +10 s at 1.5x
    calls = p.take_audio(("play", "stop"))
    assert [c[:2] for c in calls] == [("stop",), ("play", S150_PATH)], calls
    assert abs(calls[1][2] - (vpos + 10000) / 1.5) <= 200, (vpos, calls)
    p.tick(100)
    p.call(p.keys[(12, 0)])                                  # pause / resume at speed
    p.call(p.keys[(12, 0)])
    cb, user = p.aplay["cb"], p.aplay["user"]
    assert p.take_audio(("pause", "resume", "play", "stop")) == [("pause", cb, user), ("resume", cb, user)]
    p.tick(100)
    vpos = p.a_pos() * 1.5
    p.call(p.keys[(1, 0)])                                   # 2x: the .amr one
    calls = p.take_audio(("play", "stop"))
    assert [c[:2] for c in calls] == [("stop",), ("play", S200_PATH)], calls
    assert abs(calls[1][2] - vpos / 2) <= 200, (vpos, calls)
    p.tick(100)
    p.call(p.keys[(1, 0)])                                   # 0.5x: no sidecar, silent
    assert p.take_audio(("play", "stop")) == [("stop",)] and p.aplay is None
    for _ in range(3):
        p.tick(100)
    assert not p.take_audio(("play", "stop", "progress")), "audio at a speed without a sidecar"
    p.call(p.keys[(1, 0)])                                   # 1x: the 1x file again
    calls = p.take_audio(("play", "stop"))
    assert len(calls) == 1 and calls[0][:2] == ("play", SIDE_PATH), calls

    # volume keys: set_volume(6, 0x80 | level)
    p.call(p.keys[(22, 0)])
    assert p.take_audio(("volume", "mute")) == [("volume", 6, vol6)]

    # screen covered (call): stop, unmute, background back; re-entry restarts
    # at the saved position
    p.tick(100)
    p.take_audio()
    pos = p.a_pos()
    p.call(p.screen["exit"])
    assert p.take_audio() == [("stop",), ("mute", 6, 0), ("resume_bg",)]
    assert p.aplay is None
    p.call(p.screen["entry"])
    calls = p.take_audio()
    assert calls[:3] == [("suspend_bg",), ("mute", 6, 0), ("volume", 6, vol6)], calls
    assert len(calls) == 4 and calls[3][0] == "play" and abs(calls[3][2] - pos) <= 200, (pos, calls)

    # audio EOF (-9005): no restart, the video keeps going on its own clock
    p.tick(100)
    p.a_finish(MDI_EOF)
    for _ in range(3):
        p.tick(100)
    assert not p.take_audio(("play", "stop")), "audio restarted after EOF"
    assert E.TIMER_P0 in p.timers

    # RSK: unmute + resume background (nothing playing to stop), no play left
    # running into the freed image, settings saved
    p.call(p.keys[(11, 0)])
    ms, close_cb = p.timers[E.TIMER_CLOSE]
    p.call(close_cb)
    p.deinit_group()
    assert p.take_audio() == [("mute", 6, 0), ("resume_bg",)]
    assert p.aplay is None and not p.pending
    assert sorted(p.frees) == sorted(a for a, _ in p.allocs), "heap leak"
    res = p.written.get(RES_PATH)
    assert res is not None and len(res) == RES_SIZE and struct.unpack_from("<I", res, RES_SIZE - 4)[0] == 6
    print("audio ok: suspend/volume/play at resume offset, pause/resume, seek, speed "
          "sidecars (switch, mapped position, seek/pause at speed, missing = silent), "
          "volume, exit/re-entry, EOF, exit; volume persisted")

    # busy (in a call / recording): one refused play, then silent video
    p = PlayerPhone(image, player, dict(files))
    p.play_ret = MDI_BUSY & U32
    p.launch()
    for _ in range(5):
        p.tick(100)
    plays = p.take_audio(("play",))
    assert len(plays) == 1 and p.aplay is None, plays
    assert E.TIMER_P0 in p.timers
    p.call(p.keys[(11, 0)])
    print("audio busy ok: play refused once, video keeps playing silently")

    # only a 1.5x sidecar: silent at 1x (no play), plays at 1.5x
    files = {k: v for k, v in files.items() if k not in (SIDE_PATH, S200_PATH)}
    p = PlayerPhone(image, player, files)
    p.launch()
    for _ in range(3):
        p.tick(100)
    assert p.take_audio(("play", "stop", "progress")) == [], "audio at 1x without a 1x sidecar"
    p.call(p.keys[(1, 0)])                                   # 1.5x
    calls = p.take_audio(("play", "stop"))
    assert len(calls) == 1 and calls[0][:2] == ("play", S150_PATH), calls
    p.call(p.keys[(1, 0)])                                   # 2x: none
    p.call(p.keys[(1, 0)])                                   # 0.5x: none
    p.call(p.keys[(1, 0)])                                   # 1x: none
    p.tick(100)
    assert p.take_audio(("play", "stop")) == [("stop",)]
    p.call(p.keys[(11, 0)])
    print("audio speed-only sidecar ok: silent where missing, plays where present")


def main():
    image = open(sys.argv[1], "rb").read()
    player = open(sys.argv[2], "rb").read()
    tmp = tempfile.mkdtemp()
    frames = [jpeg(tmp, c, label=str(i)) for i, c in enumerate(["#ff0000", "#00ff00", "#0000ff", "#ff0000"])]
    avi = os.path.join(tmp, "clip.avi")
    build_mjpeg_avi(avi, frames)
    clip = bytearray(open(avi, "rb").read())
    # the fixture builder writes 64x48 headers; patch avih/strf size to 320x240
    i = clip.find(b"avih")
    struct.pack_into("<II", clip, i + 8 + 32, 320, 240)
    files = {"E:\\aceplayer.bin": player, E.VIDEO_PATH: bytes(clip)}

    # --- happy path -------------------------------------------------------
    p = PlayerPhone(image, player, dict(files))
    p.launch()
    assert not p.stock_calls, "player declined the MJPEG clip"
    assert (p.screen["parent"], p.screen["sid"]) == (E.GROUP_ID, E.SCREEN_ID)
    assert (12, 0) in p.keys and (15, 3) in p.keys and (11, 0) in p.keys and (18, 0) not in p.keys
    assert E.TIMER_P0 in p.timers, "tick timer not armed"
    assert ("blt", 0, 0, 239, 319) in p.log
    # frame 0 (red gradient, 4:3 fitted into 240x320 -> rows 70..249)
    assert near(p.fb_px(10, 100), 255, 0, 0, 90), hex(p.fb_px(10, 100))
    assert p.fb_px(120, 20) == 0, "letterbox not black"

    # instructions for one tick that decodes + renders a 320x240 frame
    # (block hook installed at construction; Thumb blocks counted at 2 B/insn,
    # ARM at 4 B/insn, by the CPSR T bit at block entry)
    count = p.counter
    count[0] = 0
    delay = p.tick(60)                   # 60 ms -> frame 1 (green)
    print(f"tick with decode+render of a 320x240 frame: {count[0] / 1e6:.2f} M instructions")
    assert near(p.fb_px(10, 100), 0, 255, 0, 90), hex(p.fb_px(10, 100))
    assert 5 <= delay <= 100, delay
    p.tick(110)                          # late: 170 ms -> frame 3 (skips 2)
    assert near(p.fb_px(10, 100), 255, 0, 0, 90)

    # keys: zoom, rotate, pause, seek back; all must keep rendering
    for key in (21, 21, 20, 13, 15, 12, 7, 12, 3, 1, 0):
        p.call(p.keys[(key, 0)])
    assert E.TIMER_P0 in p.timers
    # screen covered (incoming call) and back: session released and re-acquired
    nallocs = len(p.allocs)
    p.call(p.screen["exit"])
    assert E.TIMER_P0 not in p.timers
    assert len(p.frees) == nallocs - 1, "session heap not released on screen exit"
    assert not [h for h in p.handles.values() if h[2] == E.VIDEO_PATH], "clip handle kept open"
    p.call(p.screen["entry"])
    assert E.TIMER_P0 in p.timers and len(p.allocs) > nallocs
    p.tick(60)                           # play on, so there is a position to save
    # RSK -> deferred close -> exit -> group de-init frees the block, nothing leaks
    p.call(p.keys[(11, 0)])
    ms, close_cb = p.timers[E.TIMER_CLOSE]
    p.call(close_cb)
    p.deinit_group()
    assert sorted(p.frees) == sorted(a for a, _ in p.allocs), "heap leak"
    assert not p.handles, f"file handles leaked: {p.handles}"
    res = p.written.get("E:\\aceplayer.res")
    assert res is not None and len(res) == RES_SIZE, "resume file not written"
    assert not p.audio, f"audio calls without a sidecar: {p.audio}"
    print(f"happy path ok: {len(p.allocs)} allocs (block {p.allocs[0][1]} B), all freed; "
          "resume saved; no audio calls without a sidecar")

    # --- entry deferred by the framework (scrn_enter 0) and never run, then
    # the group is de-initialised: there is no screen_exit, so ctx->on_deinit
    # must close the clip and free the session before the loader frees us
    p = PlayerPhone(image, player, dict(files), scrn_ok=False)
    p.launch()
    assert not p.stock_calls and p.handles, "deferred entry: session not kept"
    p.screen = None
    p.deinit_group()
    assert sorted(p.frees) == sorted(a for a, _ in p.allocs), "deferred entry: heap leak"
    assert not p.handles, f"deferred entry: file handles leaked: {p.handles}"
    print("on_deinit ok: deferred entry never shown, group de-init releases the session")

    # --- card pulled while playing: every read fails; after ACE_IO_ERRORS_MAX
    # failed frame reads in a row the player exits by itself, nothing leaks
    p = PlayerPhone(image, player, dict(files))
    p.launch()
    p.tick(60)
    p.stubs[FS_READ] = lambda: -1
    seeks = 0
    while E.TIMER_CLOSE not in p.timers and seeks < 30:
        p.call(p.keys[(16 if seeks % 2 == 0 else 15, 0)])  # RIGHT/LEFT: seek, decode the frame now
        seeks += 1
    assert E.TIMER_CLOSE in p.timers and seeks == 10, f"no exit after {seeks} failed reads"
    assert E.TIMER_P0 not in p.timers
    p.call(p.timers[E.TIMER_CLOSE][1])
    p.deinit_group()
    assert sorted(p.frees) == sorted(a for a, _ in p.allocs), "card error exit: heap leak"
    assert not p.handles, f"card error exit: file handles leaked: {p.handles}"
    print(f"card error ok: exit after {seeks} failed frame reads, everything released")

    test_audio(image, player, clip)

    # --- non-MJPEG AVI: stock player, nothing leaked -----------------------
    xvid = bytes(clip).replace(b"MJPG", b"XVID")
    p = PlayerPhone(image, player, {"E:\\aceplayer.bin": player, E.VIDEO_PATH: xvid})
    p.launch()
    E.expect_stock(p, "xvid avi")
    # --- unreadable/garbage file: stock player -----------------------------
    p = PlayerPhone(image, player, {"E:\\aceplayer.bin": player, E.VIDEO_PATH: b"\0" * 200})
    p.launch()
    E.expect_stock(p, "garbage")
    print("fallbacks ok: XVID AVI and garbage go to the stock player without leaks")
    print("ALL MODULE EMULATION TESTS PASSED")


if __name__ == "__main__":
    main()
