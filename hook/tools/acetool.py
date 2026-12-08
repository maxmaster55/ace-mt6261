#!/usr/bin/env python3
"""acetool.py - build helpers for the Ace MT6261D player hook (stdlib only, runs under -I).

  mkplayer ELF OUT.bin [--dump DUMP] [--alice ALICE]
      Packs a player linked at 0 with -q (--emit-relocs) into aceplayer.bin:
      image (text+rodata+data) + table of image offsets that hold absolute
      addresses (R_ARM_ABS32/TARGET1). Fills ace_player_hdr at offset 4
      (including its checksum) and runs the ARM/Thumb lint on the ELF.

  lint ELF [--dump DUMP] [--alice ALICE] [--selftest]
      ARM/Thumb interworking lint (see lint()). --selftest also flips bit 0
      of one ARM-stub literal and one Thumb literal and requires the lint to
      fail on each.

  mkpatch --dump DUMP --loader-elf ELF --loader-bin BIN --out DIR
      Checks the target regions of the original dump, then writes
        DIR/table_entry.bin    12 bytes for flash 0x100ABC
        DIR/loader.bin         2048 bytes for flash 0x8F800
        DIR/revert/*.bin       original bytes of both regions
        DIR/<dump>-ace.bin     full patched 4 MB image (for diffing)
        DIR/manifest.txt       offsets, sizes, sha256 of everything
"""
import argparse
import hashlib
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_DUMP = os.path.join(HERE, "..", "..", "dump", "ace-mt6261-flash-4mb-20261207-mtkclient.bin")
DEFAULT_ALICE = os.path.join(HERE, "..", "..", "unpacked", "alice-py.bin")

FLASH_SIZE = 4 * 1024 * 1024
ROM_BASE = 0x10000000
ROM_PLAIN_END = 0x212000          # flash offsets below this map 1:1 to 0x10000000+off
ALICE_BASE = ROM_BASE + ROM_PLAIN_END
ALICE_END = 0x1045C860            # unpacked/alice-py.bin covers ALICE_BASE..ALICE_END
ARM_LDR_PC_STUB = bytes.fromhex("04f01fe5")     # LDR PC, [PC, #-4]: ARM state, even address

TABLE_ADDR = 0x10100A44           # fmgr option table {u32 menu, exec_fn, hide_fn} x 19
TABLE_COUNT_ADDR = 0x10100B28     # u32 19, read by 0x103162D0 / 0x103B3C7C
TABLE_COUNT = 19
SACRIFICE_INDEX = 10              # {0x8577, 0, 0x103BB2AD}: see README "Sacrificed entry"
SACRIFICE_ORIG = (0x00008577, 0x00000000, 0x103BB2AD)
PLAY_MENU_ID = 0x02E5

LOADER_ADDR = 0x1008F800
LOADER_SIZE = 2048

ACE_PLAYER_MAGIC = 0x50454341
ACE_ABI_VERSION = 2
ACE_PLAYER_HDR_OFF = 4
ACE_PLAYER_HDR_FMT = "<7I"        # magic abi image_size bss_size reloc_off reloc_count checksum
ACE_PLAYER_HDR_END = ACE_PLAYER_HDR_OFF + struct.calcsize(ACE_PLAYER_HDR_FMT)
ACE_SUM_SEED, ACE_SUM_PRIME = 0x811C9DC5, 0x01000193
ACE_SUM_WORD = (ACE_PLAYER_HDR_OFF + 24) // 4
ACE_MAX_FILE = 1024 * 1024

# ---------------------------------------------------------------- ELF32 ARM

SHT_SYMTAB, SHT_REL, SHT_RELA, SHT_NOBITS = 2, 9, 4, 8
SHF_ALLOC = 0x2
SHN_UNDEF, SHN_ABS = 0, 0xFFF1
R_ARM_ABS32, R_ARM_TARGET1 = 2, 38
R_ARM_NONE, R_ARM_V4BX = 0, 40         # carry no symbol
# Linker-generated interworking/long-branch stubs (elf32-arm.c naming).
VENEER_RE = re.compile(r"^__.+_(veneer|from_arm|from_thumb|change_to_arm|change_to_thumb)$")
# Relocations that are PC-relative (or no-ops) once the image is linked.
PC_RELATIVE = {
    0,    # R_ARM_NONE
    3,    # R_ARM_REL32
    10,   # R_ARM_THM_CALL
    11,   # R_ARM_THM_PC8
    28,   # R_ARM_CALL
    29,   # R_ARM_JUMP24
    30,   # R_ARM_THM_JUMP24
    40,   # R_ARM_V4BX
    42,   # R_ARM_PREL31
    51,   # R_ARM_THM_JUMP19
    102,  # R_ARM_THM_JUMP11
    103,  # R_ARM_THM_JUMP8
}


class Elf:
    def __init__(self, path, data=None):
        if data is None:
            with open(path, "rb") as f:
                data = f.read()
        self.path = path
        self.data = d = data
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
            sys.exit(f"{path}: not a little-endian ELF32 file")
        (_, machine, _, _, _, shoff, _, _, _, _, shentsize, shnum, shstrndx) = \
            struct.unpack_from("<HHIIIIIHHHHHH", d, 16)
        if machine != 40:
            sys.exit(f"{path}: not an ARM ELF")
        self.sections = []
        for i in range(shnum):
            name, typ, flags, addr, off, size, link, info, align, entsize = \
                struct.unpack_from("<10I", d, shoff + i * shentsize)
            self.sections.append(dict(name_off=name, type=typ, flags=flags, addr=addr,
                                      off=off, size=size, link=link, info=info, entsize=entsize))
        strtab = self.sections[shstrndx]
        for s in self.sections:
            s["name"] = self._cstr(strtab["off"] + s["name_off"])

    def _cstr(self, off):
        return self.data[off:self.data.index(b"\0", off)].decode()

    def contents(self, s):
        return self.data[s["off"]:s["off"] + s["size"]]

    def symbols(self):
        """Yields (name, value, shndx) for every symbol in .symtab."""
        for s in self.sections:
            if s["type"] != SHT_SYMTAB:
                continue
            strtab = self.sections[s["link"]]
            for i in range(s["size"] // 16):
                name, value, _, _, _, shndx = struct.unpack_from("<IIIBBH", self.data, s["off"] + i * 16)
                yield self._cstr(strtab["off"] + name), value, shndx

    def objects(self):
        """Sorted (start, end) of every sized STT_OBJECT symbol (data tables, structs)."""
        out = set()
        for s in self.sections:
            if s["type"] != SHT_SYMTAB:
                continue
            for i in range(s["size"] // 16):
                _, value, size, info, _, shndx = struct.unpack_from("<IIIBBH", self.data, s["off"] + i * 16)
                if info & 15 == 1 and size and shndx not in (SHN_UNDEF, SHN_ABS):     # STT_OBJECT
                    out.add((value, value + size))
        return sorted(out)

    def file_offset(self, addr):
        """File offset of a loaded address (allocated PROGBITS sections only)."""
        for s in self.sections:
            if s["flags"] & SHF_ALLOC and s["type"] != SHT_NOBITS and s["addr"] <= addr < s["addr"] + s["size"]:
                return s["off"] + addr - s["addr"]
        raise KeyError(hex(addr))

    def mapping_symbols(self):
        """Sorted (addr, kind) of the ARM mapping symbols: kind 'a', 't' or 'd'."""
        out = set()
        for name, value, shndx in self.symbols():
            if shndx not in (SHN_UNDEF, SHN_ABS) and name[:2] in ("$a", "$t", "$d") and \
                    (len(name) == 2 or name[2] == "."):
                out.add((value, name[1]))
        return sorted(out)

    def data_regions(self):
        """(start, end) of every $d (data / literal pool) span of an allocated PROGBITS section."""
        maps = self.mapping_symbols()
        out = []
        for s in self.sections:
            if not s["flags"] & SHF_ALLOC or s["type"] == SHT_NOBITS or not s["size"]:
                continue
            lo, hi = s["addr"], s["addr"] + s["size"]
            inside = [(a, k) for a, k in maps if lo <= a < hi]
            for i, (a, k) in enumerate(inside):
                if k == "d":
                    out.append((a, inside[i + 1][0] if i + 1 < len(inside) else hi))
        return out

    def symbol(self, wanted):
        for name, value, shndx in self.symbols():
            if name == wanted and shndx != SHN_UNDEF:
                return value
        sys.exit(f"symbol {wanted} not found")


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def write(path, data):
    with open(path, "wb") as f:
        f.write(data)


def ace_checksum(data):
    """ace_abi.h checksum: FNV-1a over u32 words, the checksum word taken as 0."""
    assert len(data) % 4 == 0
    c = ACE_SUM_SEED
    for i, (w,) in enumerate(struct.iter_unpack("<I", data)):
        c = ((c ^ (0 if i == ACE_SUM_WORD else w)) * ACE_SUM_PRIME) & 0xFFFFFFFF
    return c


# --------------------------------------------------------- ARM/Thumb lint

class Firmware:
    """Read-only view of the code a hook literal can point at: plain NOR from
    the flash dump, ALICE from its unpacked image."""

    def __init__(self, dump_path, alice_path):
        for p in (dump_path, alice_path):
            if not os.path.isfile(p):
                sys.exit(f"{p}: missing (the ARM/Thumb lint needs the firmware; pass --dump/--alice)")
        with open(dump_path, "rb") as f:
            self.rom = f.read()[:ROM_PLAIN_END]
        with open(alice_path, "rb") as f:
            self.alice = f.read()
        if len(self.rom) != ROM_PLAIN_END or ALICE_BASE + len(self.alice) != ALICE_END:
            sys.exit("firmware images have unexpected sizes")

    def read(self, addr, n):
        if ROM_BASE <= addr and addr + n <= ALICE_BASE:
            return self.rom[addr - ROM_BASE:addr - ROM_BASE + n]
        if ALICE_BASE <= addr and addr + n <= ALICE_END:
            return self.alice[addr - ALICE_BASE:addr - ALICE_BASE + n]
        return b""


def firmware_from(args):
    return Firmware(args.dump or DEFAULT_DUMP, args.alice or DEFAULT_ALICE)


def fw_target(value):
    """The firmware code address a literal may call, or None."""
    t = value & ~1
    if not ROM_BASE <= t < ALICE_END or LOADER_ADDR <= t < LOADER_ADDR + LOADER_SIZE:
        return None     # not firmware, or the loader itself (zero in the dump)
    return t


def thumb_push(halfword):
    return halfword & 0xFE00 == 0xB400          # PUSH {rlist[, lr]}: a Thumb function entry


def lint(elf, fw):
    """ARM/Thumb interworking lint over every word in a data span ($d) whose
    value (bit 0 cleared) lies in firmware code 0x10000000..ALICE_END outside
    the loader. If the target holds the ARM stub 'LDR PC,[PC,#-4]'
    (04 F0 1F E5) it must be called in ARM state (bit 0 = 0); anything else
    is Thumb (bit 0 = 1). A wrong bit 0 reboots the phone.

    Literal-pool words (not inside an STT_OBJECT) get exactly that rule.
    Words inside data objects can be plain numbers (byte tables such as a
    JPEG zigzag order read as words), so there a word only counts as a call
    target when it points at unmistakable code - the ARM stub or a Thumb
    PUSH - and is otherwise ignored as data. Blind spot: a function pointer
    stored in a data object (not a literal pool) whose Thumb target does not
    start with PUSH is not checked.
    Returns (errors, checked, ignored); checked holds (addr, value, arm, strict)."""
    objects = elf.objects()
    errors, checked, ignored = [], [], []
    for lo, hi in elf.data_regions():
        for addr in range((lo + 3) & ~3, hi - 3, 4):
            value = struct.unpack_from("<I", elf.data, elf.file_offset(addr))[0]
            t = fw_target(value)
            if t is None:
                continue
            code = fw.read(t, 4)
            arm = code == ARM_LDR_PC_STUB
            strict = not any(a <= addr < b for a, b in objects)
            if not strict and not arm and not thumb_push(code[0] | code[1] << 8):
                ignored.append((addr, value))
                continue
            checked.append((addr, value, arm, strict))
            if arm != (value & 1 == 0):
                errors.append(f"0x{addr:08x}: literal 0x{value:08x} -> 0x{t:08x} is "
                              f"{'an ARM LDR-PC stub: needs bit 0 = 0' if arm else 'Thumb code: needs bit 0 = 1'}")
    return errors, checked, ignored


def lint_or_die(elf, fw):
    errors, checked, ignored = lint(elf, fw)
    if errors:
        sys.exit(f"{elf.path}: ARM/Thumb lint failed:\n  " + "\n  ".join(errors))
    arm = sum(1 for c in checked if c[2])
    print(f"{elf.path}: ARM/Thumb lint ok ({len(checked)} firmware call targets: {arm} ARM stubs, "
          f"{len(checked) - arm} Thumb; {len(ignored)} data-table words in the range ignored)")
    return checked


def lint_selftest(elf, fw):
    """Flips bit 0 of the first ARM-stub literal and of the first Thumb literal
    and requires the lint to reject each mutated ELF."""
    checked = lint_or_die(elf, fw)
    picks = [next((c for c in checked if c[2] == kind and c[3]), None) for kind in (True, False)]
    if None in picks:
        sys.exit(f"{elf.path}: lint self-test needs at least one ARM and one Thumb literal")
    for addr, value, arm, _ in picks:
        off = elf.file_offset(addr)
        data = bytearray(elf.data)
        struct.pack_into("<I", data, off, value ^ 1)
        errors = lint(Elf(elf.path, bytes(data)), fw)[0]
        if not any(e.startswith(f"0x{addr:08x}:") for e in errors):
            sys.exit(f"lint self-test: flipping bit 0 at 0x{addr:08x} was not caught")
        print(f"lint self-test ok: 0x{value:08x} -> 0x{value ^ 1:08x} at 0x{addr:08x} rejected "
              f"({'ARM stub' if arm else 'Thumb'})")


def check_veneers(elf):
    """Linker veneers carry their target as an unrelocated literal. Only the
    --pic-veneer forms (target computed from PC) survive relocation."""
    maps = elf.mapping_symbols()
    bad = []
    for name, value, shndx in elf.symbols():
        if shndx in (SHN_UNDEF, SHN_ABS) or not VENEER_RE.match(name):
            continue
        start = value & ~1
        end = next((a for a, k in maps if k == "d" and a > start), start + 16)
        body = elf.data[elf.file_offset(start):elf.file_offset(start) + (end - start)]
        pic = False
        for i in range(0, len(body) - 3, 2):        # ARM: ADD with Rn or Rm = PC
            w = struct.unpack_from("<I", body, i)[0]
            if (start + i) % 4 == 0 and w & 0x0FE00010 == 0x00800000 and \
                    ((w >> 16) & 15 == 15 or w & 15 == 15):
                pic = True
        for i in range(0, len(body) - 1, 2):        # Thumb: ADD Rd, PC (hi-reg form)
            if struct.unpack_from("<H", body, i)[0] & 0xFF78 == 0x4478:
                pic = True
        if not pic:
            bad.append(f"{name} @0x{start:x}")
    if bad:
        sys.exit("absolute (non-PIC) veneers, not relocatable - link with -Wl,--pic-veneer: " + ", ".join(bad))


def lint_cmd(args):
    elf = Elf(args.elf)
    fw = firmware_from(args)
    if args.selftest:
        lint_selftest(elf, fw)
    else:
        lint_or_die(elf, fw)


# ----------------------------------------------------------------- mkplayer

def mkplayer(args):
    elf = Elf(args.elf)
    alloc = [s for s in elf.sections if s["flags"] & SHF_ALLOC and s["size"]]
    progbits = [s for s in alloc if s["type"] != SHT_NOBITS]
    nobits = [s for s in alloc if s["type"] == SHT_NOBITS]
    allowed = {".text", ".data", ".bss"}
    unexpected = sorted({s["name"] for s in alloc} - allowed)
    if unexpected:
        sys.exit(f"unexpected allocated sections {unexpected} (GOT/PLT or a missing linker rule)")

    image_size = max(s["addr"] + s["size"] for s in progbits)
    if image_size & 3:
        sys.exit("image size is not word aligned")
    image = bytearray(image_size)
    for s in progbits:
        image[s["addr"]:s["addr"] + s["size"]] = elf.contents(s)
    bss_end = max((s["addr"] + s["size"] for s in nobits), default=image_size)
    bss_size = bss_end - image_size
    if any(s["addr"] < image_size for s in nobits):
        sys.exit(".bss must follow the image")

    # Collect absolute relocations against sections that end up in the image.
    syms = []
    for s in elf.sections:
        if s["type"] == SHT_SYMTAB:
            for i in range(s["size"] // 16):
                syms.append(struct.unpack_from("<IIIBBH", elf.data, s["off"] + i * 16))
    relocs = set()
    for rs in elf.sections:
        if rs["type"] == SHT_RELA:
            sys.exit(f"{rs['name']}: RELA relocations are not supported")
        if rs["type"] != SHT_REL:
            continue
        target = elf.sections[rs["info"]]
        if not target["flags"] & SHF_ALLOC:
            continue
        for i in range(rs["size"] // 8):
            r_off, r_info = struct.unpack_from("<II", elf.data, rs["off"] + i * 8)
            rtype, symidx = r_info & 0xFF, r_info >> 8
            where = target["addr"] + r_off
            shndx = syms[symidx][5]
            if rtype in (R_ARM_NONE, R_ARM_V4BX):
                continue
            if rtype in PC_RELATIVE:
                # resolved PC-relatively at link time: only right if the target
                # moves with the image (a fixed address would be off by the load address)
                if shndx in (SHN_ABS, SHN_UNDEF):
                    sys.exit(f"PC-relative relocation type {rtype} at 0x{where:x} against an "
                             f"{'absolute' if shndx == SHN_ABS else 'undefined'} symbol")
                continue
            if rtype not in (R_ARM_ABS32, R_ARM_TARGET1):
                sys.exit(f"unsupported relocation type {rtype} at 0x{where:x}")
            if shndx == SHN_ABS:
                continue            # absolute (firmware) address: leave as is
            if shndx == SHN_UNDEF:
                sys.exit(f"undefined symbol in relocation at 0x{where:x}")
            if where & 3 or where < ACE_PLAYER_HDR_END or where + 4 > image_size:
                sys.exit(f"relocation at 0x{where:x} unaligned, inside the header or outside the image")
            relocs.add(where)
    relocs = sorted(relocs)
    check_veneers(elf)
    lint_or_die(elf, firmware_from(args))

    if image_size < ACE_PLAYER_HDR_END:
        sys.exit("image smaller than its header")
    off = ACE_PLAYER_HDR_OFF
    magic, version = struct.unpack_from("<2I", image, off)
    if (magic, version) != (ACE_PLAYER_MAGIC, ACE_ABI_VERSION):
        sys.exit(f"image does not start with start.S for ABI {ACE_ABI_VERSION} "
                 f"(header magic/version at offset 4: 0x{magic:x}/{version})")
    hdr = struct.pack(ACE_PLAYER_HDR_FMT, ACE_PLAYER_MAGIC, ACE_ABI_VERSION, image_size,
                      bss_size, image_size, len(relocs), 0)
    image[off:off + len(hdr)] = hdr
    out = bytearray(image + struct.pack(f"<{len(relocs)}I", *relocs))
    struct.pack_into("<I", out, 4 * ACE_SUM_WORD, ace_checksum(out))
    out = bytes(out)
    if len(out) > ACE_MAX_FILE:
        sys.exit(f"player is {len(out)} bytes, loader limit is {ACE_MAX_FILE}")
    write(args.out, out)
    print(f"{args.out}: {len(out)} bytes (image {image_size}, bss {bss_size}, "
          f"{len(relocs)} relocations, load span {max(len(out), image_size + bss_size)}, "
          f"checksum 0x{struct.unpack_from('<I', out, 4 * ACE_SUM_WORD)[0]:08x})")


# ------------------------------------------------------------------ mkpatch

def flash_off(addr):
    off = addr - ROM_BASE
    assert 0 <= off < ROM_PLAIN_END, hex(addr)
    return off


def mkpatch(args):
    with open(args.dump, "rb") as f:
        dump = f.read()
    if len(dump) != FLASH_SIZE:
        sys.exit(f"{args.dump}: expected {FLASH_SIZE} bytes, got {len(dump)}")

    entry_off = flash_off(TABLE_ADDR) + 12 * SACRIFICE_INDEX
    loader_off = flash_off(LOADER_ADDR)

    # The original dump must look exactly as analysed.
    count = struct.unpack_from("<I", dump, flash_off(TABLE_COUNT_ADDR))[0]
    if count != TABLE_COUNT:
        sys.exit(f"table count is {count}, expected {TABLE_COUNT}")
    table = [struct.unpack_from("<3I", dump, flash_off(TABLE_ADDR) + 12 * i) for i in range(count)]
    if table[SACRIFICE_INDEX] != SACRIFICE_ORIG:
        sys.exit("table entry %d is %s, expected %s" % (
            SACRIFICE_INDEX, [hex(v) for v in table[SACRIFICE_INDEX]], [hex(v) for v in SACRIFICE_ORIG]))
    if any(e[0] & 0xFFFF == PLAY_MENU_ID for e in table):
        sys.exit("menu 0x2E5 already has a table entry (already patched?)")
    if dump[loader_off:loader_off + LOADER_SIZE] != bytes(LOADER_SIZE):
        sys.exit("flash 0x8F800..0x8FFFF is not all zero (already patched or wrong dump)")

    elf = Elf(args.loader_elf)
    exec_addr = elf.symbol("ace_loader_exec") & ~1     # st_value carries the Thumb bit
    if exec_addr != LOADER_ADDR:
        sys.exit(f"ace_loader_exec is at 0x{exec_addr:x}, expected 0x{LOADER_ADDR:x}")
    with open(args.loader_bin, "rb") as f:
        loader = f.read()
    if not loader or len(loader) > LOADER_SIZE:
        sys.exit(f"loader.bin is {len(loader)} bytes, must be 1..{LOADER_SIZE}")
    loader_blob = loader + bytes(LOADER_SIZE - len(loader))     # zero = black logo pixels

    # hide_fn 0: 0x2E5 keeps using the global hide handler 0x102F1AF8, exactly as
    # before it had a table entry (0x103B8E2C falls back to it on 0).
    entry = struct.pack("<3I", PLAY_MENU_ID, exec_addr | 1, 0)

    patched = bytearray(dump)
    patched[entry_off:entry_off + 12] = entry
    patched[loader_off:loader_off + LOADER_SIZE] = loader_blob
    diff = [i for i in range(FLASH_SIZE) if patched[i] != dump[i]]
    assert all(entry_off <= i < entry_off + 12 or loader_off <= i < loader_off + LOADER_SIZE
               for i in diff)

    os.makedirs(os.path.join(args.out, "revert"), exist_ok=True)
    base = os.path.splitext(os.path.basename(args.dump))[0]
    files = [
        ("table_entry.bin", entry_off, entry),
        ("loader.bin", loader_off, loader_blob),
        ("revert/table_entry.orig.bin", entry_off, dump[entry_off:entry_off + 12]),
        ("revert/loader.orig.bin", loader_off, dump[loader_off:loader_off + LOADER_SIZE]),
    ]
    for name, _, data in files:
        write(os.path.join(args.out, name), data)
    image_name = f"{base}-ace.bin"
    write(os.path.join(args.out, image_name), bytes(patched))

    lines = [
        "# Ace MT6261D player hook stage 1 - generated by tools/acetool.py mkpatch",
        f"dump          {os.path.basename(args.dump)} sha256 {sha256(dump)}",
        f"patched image {image_name} sha256 {sha256(bytes(patched))}",
        f"bytes changed {len(diff)} (loader {len(loader)} B used of {LOADER_SIZE})",
        "",
        "# file                          flash_off  size  sha256",
    ]
    for name, off, data in files:
        lines.append(f"{name:31s} 0x{off:06x}  {len(data):5d} {sha256(data)}")
    lines += [
        "",
        f"table entry {SACRIFICE_INDEX} @0x{TABLE_ADDR + 12 * SACRIFICE_INDEX:08x}: "
        f"{{0x{SACRIFICE_ORIG[0]:x}, 0x{SACRIFICE_ORIG[1]:x}, 0x{SACRIFICE_ORIG[2]:x}}} -> "
        f"{{0x{PLAY_MENU_ID:x}, 0x{exec_addr | 1:x}, 0x0}}",
        "Both regions sit inside 4 KB erase sectors 0x100000 and 0x8F000: write the whole",
        "sector (read-modify-write) or flash the full patched image.",
    ]
    write(os.path.join(args.out, "manifest.txt"), ("\n".join(lines) + "\n").encode())
    print("\n".join(lines))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("mkplayer")
    p.add_argument("elf")
    p.add_argument("out")
    p.add_argument("--dump", help=f"flash dump for the lint (default {DEFAULT_DUMP})")
    p.add_argument("--alice", help=f"unpacked ALICE for the lint (default {DEFAULT_ALICE})")
    p.set_defaults(func=mkplayer)
    p = sub.add_parser("lint")
    p.add_argument("elf")
    p.add_argument("--dump")
    p.add_argument("--alice")
    p.add_argument("--selftest", action="store_true")
    p.set_defaults(func=lint_cmd)
    p = sub.add_parser("mkpatch")
    p.add_argument("--dump", required=True)
    p.add_argument("--loader-elf", required=True)
    p.add_argument("--loader-bin", required=True)
    p.add_argument("--out", required=True)
    p.set_defaults(func=mkpatch)
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
