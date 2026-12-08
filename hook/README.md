# Ace MT6261D player hook — stage 1

Choosing **Options → Play** on a video in the file manager now runs
`aceplayer.bin` from the memory card instead of the stock video player. If
anything goes wrong (no card, no file, bad file, not enough memory, ids in
use, player declines), the stock player runs exactly as before.

Stage 1 ships a **test player** only. It paints a pattern and some diagnostics,
then returns to the file manager on any key release or after 10 s.

Everything here was worked out statically. Nothing has run on the phone yet.
Facts marked **V** were read from the code. Facts marked **I** were inferred
from call sites. The emulation test checks the loader and player logic
against stubs; it does not check the firmware.

## Build

```bash
nix develop /home/maxmaster/data/proj/itel#kernel -c make -C hook          # loader, player, patch
nix develop /home/maxmaster/data/proj/itel#kernel -c make -C hook emu-test \
    EMU_PYTHON="/path/to/venv-with-unicorn/bin/python -I"                  # optional
```

| Output | What it is |
|---|---|
| `build/loader.bin` | The XIP loader (currently 1516 of 2048 bytes; the diagnostic build is 2044) |
| `build/aceplayer.bin` | The test player. Copy it to the memory card root as `aceplayer.bin` |
| `build/patch/table_entry.bin` | 12 bytes for flash offset `0x100ABC` |
| `build/patch/loader.bin` | 2048 bytes for flash offset `0x08F800` (the loader, zero padded) |
| `build/patch/revert/*.orig.bin` | The original bytes of both regions |
| `build/patch/<dump>-ace.bin` | The full patched 4 MB image, for diffing |
| `build/patch/manifest.txt` | Offsets, sizes and sha256 of everything above |

`tools/acetool.py mkpatch` refuses to run unless all of these hold in the dump:
- The table count is 19.
- Entry 10 is `{0x8577, 0, 0x103BB2AD}`.
- No entry has id `0x2E5`.
- Flash `0x8F800..0x8FFFF` is all zero.

It also asserts that only those 2060 bytes change. Both regions sit inside
4 KB erase sectors (`0x100000` and `0x08F000`). Write the full sector with a
read-modify-write, or flash the whole patched image.

**Side effect:** the loader overwrites pixel rows 314–318 of the raw boot and
power-off logo (`0x1006AAAC`). Those rows were black, so the loader's 1.3 KB
shows up as a thin noise band at the bottom of that logo.

## How it works

```
fmgr option execute 0x103B0F38 / 0x103B4D08
  -> 0x103162D0(path, 0x2E5) scans table 0x10100A44 (exact u16 match, first hit)
     -> ace_loader_exec(0x2E5, path_ucs2, &info24)        [flash 0x1008F800]
          open <card>:\aceplayer.bin, read the 32-byte head (branch + header), validate
          read the rest, check the checksum
          allocate ctx+image+bss from app-based screen memory (ASM)
          close, apply relocations (from the stack copy of the header), zero bss
          entry(ctx->path, &api, ctx)                     [image offset 0, Thumb]
            player: api->ui_begin(ctx)  -> group 0x8578 under root, proc in flash
                    scrn_enter(0x8579, exit_fn, entry_fn, 0), draw, keys, timer
          any failure -> run_stock(): identical to 0x103162D0's no-entry path
```

Exiting works like this:
1. The player calls `api->request_exit()`.
2. That starts a 10 ms timer, `0x8578`. Its callback lives in flash and closes the group. If the group still exists afterwards (the framework was mid-transition), it re-arms the timer at 200 ms, at most 3 more times.
3. The framework then calls the screen's exit function and sends the group de-init event (15) to the flash group proc.
4. The group proc calls the player's `ctx->on_deinit` (if set and inside the block), stops the ACE timers and frees the block.

No code runs from the block after it is freed. If the history is wiped instead
(for example, End goes to idle), the same de-init path frees the block.

While the player's entry call runs, `ctx->ldr_private` points at a launch
record on `run_ace()`'s stack. A de-init during that call (for example the
firmware's own `group_close` inside a failed `group_enter`, ZIMAGE
`0xF036464E`) only marks the record; `run_ace()` frees the block after the
entry returns. After a successful `ui_begin` the player's return value is
ignored. If the group was created but not entered and no de-init came yet,
the pending de-init owns the block and the stock player runs.

### Player file format (`include/ace_abi.h`)

`aceplayer.bin` is linked at address 0 with `-q`. `acetool.py mkplayer` builds it like this:
- It appends the offsets of every `R_ARM_ABS32` word to the image.
- It fills `ace_player_hdr` at offset 4: magic `ACEP`, ABI version (2), image size, bss size, relocation table offset and count, and a checksum (FNV-1a over the file's u32 words, the checksum word read as 0).
- It rejects GOT, PLT and RELA sections, unknown relocation types, relocations against undefined symbols, relocations inside the 32-byte head, PC-relative relocations against absolute or undefined symbols, and non-PIC linker veneers.
- It runs the ARM/Thumb lint (below).

Players link with `$(ACE_PLAYER_LDFLAGS)` from `player_common/player.mk` (`-q`, `--pic-veneer`, `player.ld`).

The loader refuses (stock player) any header whose version is not 2, so an ABI 1 player on the card is rejected cleanly.

Offset 0 holds a Thumb `b` over the header, which leads to a trampoline into `ace_main`.

The loader then:
1. Checks the checksum, then adds the load address to each listed word. Every offset must be 4-aligned, at least 32 (past the header) and inside the image.
2. Zero-fills the bss. This overwrites the relocation table, which is no longer needed.
3. Calls `image|1`.

This is position independence by load-time relocation. Thumb-1 `-fPIE` would still need a GOT patched at load time, so it would not avoid this step.

The `ace_api` table gives the player services instead of hard-coded addresses:
- **File system:** open, close, read, file size.
- **Memory:** alloc, free and max-free on ASM (app-based screen memory).
- **UI:** `ui_begin` and `request_exit`.
- **Screen, keys, timers:** screen enter, key handler, start and stop timer.
- **GDI:** solid rect, `blt_previous`, ARGB colour.
- **Ids:** the group, screen and timer ids.

## Evidence

### Sacrificed table entry: index 10, menu `0x8577`, with no behaviour change

Table `0x10100A44` has 19 entries of `{u32 menu, exec_fn, hide_fn}`. Two functions read it **(V)**:
- `0x103162D0` (exec) returns the first exact u16 match. If `exec_fn` is non-zero, it calls `exec_fn(menu, path, &info)`. Otherwise it calls the global handler `*(0xF017AE30)` = `0x102F1A80`.
- `0x103B3C7C` (hide lookup) is used by `0x103B8E2C`, which builds option menus. If the table gives no function or a zero function, it falls back to the global hide handler `*(0xF017AE34)` = `0x102F1AF8`.

`0x102F1AF8` only acts on ids listed in the ROM tables at `0x100D3FFC` (`0x2D4`) and `0x100D400C` (`0x2DF`, `0x2D8`, `0xB24B`, `0xB24C`). For any other id it does nothing.

The third column is a *hide* callback, not a highlight handler. Its functions call `0x10338908(id)`, which hides an item. For example, `0x103BB2C4` hides `0x9860` and `0x9861` under `0x9851`, and hides `0x985C` and `0x985D` depending on the file type. The globals at `0xF017AE30` and `0xF017AE34` are written only once, at boot, by `0x102E9068` → `0x102F52EC` **(V)**.

Entry 10 is `{0x8577, exec 0, hide 0x103BB2AD}`. Its hide function is `BX LR`, which does nothing. The same is true of entry 16 (`0x86C8`). With such an entry removed:
- **exec:** before, the entry was found with `exec_fn` 0, so the global handler ran. After, the entry is not found, so the global handler runs. This is identical.
- **hide:** before, the `BX LR` stub ran. After, `0x102F1AF8` runs, and `0x8577` is in neither of its tables, so it does nothing. This is identical.

So losing entry 10 changes no behaviour **(V)**. I picked `0x8577` over `0x86C8`:
- Its only code reference is a literal in dcm_04, which passes it as a menu id to `0x10374280`.
- It appears in no ROM menu child list. `0x86C8` is the parent in ROM menu records.

The rejected candidates:
- `0x97A2..0x97A6` would lose their hide function `0x103BC6EC`. That function always hides `0x97A2`, `0x97A5` and `0x97A6`. Their exec `0x103BC734` only acts on `0x97A3` and `0x97A4`. So these three are dead image "use as" options, but removing an entry would make them visible.
- `0x9851`, `0x985C` and `0x985D` share hide function `0x103BB2C4`, which hides send and use-as style options depending on the file type.
- `0x2DF` is listed in the global hide table, so removing it would change behaviour.

"Forwarding" from the loader is impossible. The lookup matches the id exactly, so the loader is only ever called with `0x2E5`. A no-op entry gives the same zero loss.

The new entry is `{0x2E5, 0x1008F801, 0}`. With hide 0, `0x2E5` keeps the global hide path, which does nothing for it, exactly as before.

Before the table lookup, two functions intercept some ids:
- `0x103B0F38` handles `0x8575`, `0x984D`, `0x984E`, `0x9850`, `0x9853` and `0x9854`, and switches on ids above `0x9854` **(V)**.
- Its pre-filter `0x103B6E98` switches on `id - 0x985C` with 8 cases **(I: inline switch8 table)**.

`0x2E5` is below all of these, so it reaches `0x103162D0`. Nothing else in ROM, ALICE, ZIMAGE or the 21 DCMs references the table (literal scan **V**).

### Memory card path

The player file is opened as `<L>:\aceplayer.bin`, read-only (flag `0x100`). The drive letter `L` comes from:
1. `FS_GetDrive(0x10 /*V_REMOVABLE*/, 1, 1 /*NO_ALT*/)` via `0x1005BCE0` → `0x10041FF8`. The file manager makes the same call in `0x103BB36C` **(V)**. `0x10041FF8` validates the type with the mask `0x7C` and the alt flags `1`/`2` **(V)**.
2. Then `'E'`, if that differs.

Evidence for `E:` being the card:
- At boot, `0x1001DE50` gives the internal drives the letters `'C'+j` **(V)**.
- `0x10316DC4` gives the root `E:\` one string id (128) and `C:\`/`D:\` another (158) **(I: E is the card, C and D are phone partitions)**.

Not verified: what `FS_GetDrive` returns when no card is present. Either way, `FS_Open` fails and the stock player runs.

### Allocator

**Not the med ext pool.** The first loader used the KAL ADM pool `*(0xF016F768)`, which is MED's pool (`med_ext_smalloc`, `0x103F8014` / `0x104043BC`). The on-device diagnostic log showed that the pointer is **0** while the file manager is in front. It is created only while a media app holds it. Its creator is not reachable by literal from ROM, ALICE or ZIMAGE.

**ASM (applib_mem_ap): what the stock apps use for big buffers.** ZIMAGE addresses below are real addresses, i.e. the IDB address − `0x3500`.
- **Alloc** `0x10338A10(app_id, size, flags, 0, line)` is an ALICE thunk to `0xF0355E60` **(V)**:
  - `app_id` 0 means the current app, `*(u16 *)0xF00D9D28`.
  - The app must resolve to a node in the screen tree (`0xF035E854`; it refuses ids 5, 72 and 74), otherwise the call returns 0.
  - The call takes the ASM mutex. The core `0xF0355D20` allocates size+32 from the ADM pool `*(0xF00DABB8)` and links the block into a per-app list. It returns block+32, or 0 on failure. There is no user prompt on this path.
- **Free** `0x103387E8(app_id, ptr, 0, line)` goes through `0xF034F72C` to `0xF0385590`, which unlinks the block and frees it to the ADM. A pointer that is not in the list would crash the list walk, so the loader frees exactly once: on group de-init, or on its own fallback paths.
- **Max alloc** is `kal_adm` max-free of `*(0xF00DABB8)` − 32 (`applib_mem_ap_get_max_alloc_size`, `0xF0391D34`). The loader reads it with ROM `0x1005B130` after checking the magic `0x20101027`, because `0x1005B130` asserts on a bad pool.
- **Stock users:**
  - The video player's file-open path `0x1039A86C` (reached from `0x10396BA2`) uses `(38122, 30720, 0, 0, 4565)` and then `kal_adm_create` on the block.
  - The camera self-test `0x102BD5F4` uses `(app, size, 1, 0, 7168)`.
  - Apps such as `0x102F1D98` and `0x1043AE58` free with the `0x10338640` variant after `kal_adm_delete` `0x1005E28C`.
- The loader charges the block to the current app (the file manager). It cannot use its own group id: that group is created after the block exists, because the group proc's `user_data` is the block.
- ASM is MMI-side and mutex-protected, so there is **no** IRQ masking. Taking a KAL mutex with IRQs off would be wrong. `irq.S` has been removed.
- Whether ~300 KB is free while the file manager runs is still unknown. The `pool` line of the diagnostic log reports it.

Rejected allocators:
- `0x1004435A` is a ctrl-buffer allocator, too small. Its free path `0x10371254` shows the MMI heap is `0xF017C100..0xF0190A88` (84 KB).
- The med ext pool is absent in this context (see above).

### MMI, timers, keys and GDI

| API | Address | Basis |
|---|---|---|
| group create `(parent, gid, proc, user)` | `0x10338970` | **I**: fmgr `0x10316DC4` creates a group with an allocated user block and frees it in its proc on event 15 |
| group enter `(gid, 1)` | `0x10338978` | **I**: stock player `0x103957AC`, fmgr |
| group close `(gid)` | `0x103389D8` | **I**: `0x1033DA98` closes group `0xB257`; called from procs |
| node exists `(id)` | `0x103389F8` | **I**: fmgr's free-gid search loop `0x10316DC4` |
| screen enter `(parent, scrn, exit, entry, type)` | `0x10338A98` | **I**: 53+ call sites of the pattern `if (!enter(..., self)) return;`. Type 0 is used by the EntryNewScreen-style callers |
| group de-init event = 15, user_data at evt+4 | — | **I**: procs `0x102A3DEC`, `0x103B4F24` and `0x102B6DFC` |
| SetKeyHandler `(fn, key, type)`; 49 keys; UP = 1 | `0x103766A0` → `0x1035EC44` | **V**: table `0xF0140428`, 49×4 slots (`0x10377AA0` bound `0x31`); types 4 and 5 ignored; END-down never null |
| StartTimer `(id, ms, cb)` | `0x1037CA00` | **I**: `0x102A3BF4` |
| StopTimer `(id)` | `0x102F73F4` | **I**: 187 callers, for example `0x102B75CC` |
| timer exists `(id)` | `0x1037A530` | **V**: scans the timer list |
| gdi_draw_solid_rect `(x1, y1, x2, y2, c)` | `0x10035A04` | **I**: `0x10392BF8` background fill; clips to the active layer |
| colour fn `*(0xF00E3AE4)(a, r, g, b)` | — | **I**: (255,0,0,0) is the player's black; (0,0,0,255) is the usual blue source key |
| gdi_layer_blt_previous | `0x1003A380` | **V** |

The ids are `0x8578` (group, close timer), `0x8579` (screen, player timer 0) and `0x857A` (player timer 1). No 32-bit literal with these values exists in ROM, ALICE, ZIMAGE or any DCM. The loader also checks at run time that none of them exists.

### Fallback

`run_stock()` repeats `0x103162D0`'s no-entry path instruction for instruction (`0x10316326..0x10316342`):
1. `*(0xF017AE38) = path`
2. `*(0xF017AE3C) = info`
3. Call `*(0xF017AE30)(0x2E5, path, info)`, the global handler `0x102F1A80`.
4. Clear `0xF017AE3C`, then `0xF017AE38`.

The global handler runs `0x2E5`'s highlight handler `0x10389CF4` and the LSK function `0x1038E41E`, which is `0x10396C0C(path, 0, 0)`, the stock player. This is the same context and the same arguments the firmware would have used. Calling `0x10396C0C` directly would skip the highlight and LSK bookkeeping (`0x102FCB84`, the softkey save and restore), so the loader does not do that.

## Verified vs. not verified

Verified:
- **By build:** the loader is 1516 bytes (diagnostic build 2044) with no `.data` or `.bss` (linker asserts), and `ace_loader_exec` is at `0x1008F800`. The test player is 952 bytes with 19 relocations.
- **ARM/Thumb lint** (`tools/acetool.py lint`, run on every loader build with a bit-flip self-test, and by `mkplayer` on every player): each literal-pool word that points into firmware code (`0x10000000..0x1045C860`, outside the loader) must have bit 0 clear if the target is an ARM `LDR PC,[PC,#-4]` stub (`04 F0 1F E5`) and set otherwise. Words inside data objects count only when they point at the stub or a Thumb `PUSH` (byte tables such as JPEG zigzag orders contain look-alike values). Blind spot: a function pointer stored in a data object whose Thumb target does not start with `PUSH`.
- **By emulation** (`tests/emu_test.py`, Unicorn, patched image):
  - Every stub asserts the CPU state it is entered in against the real firmware bytes (ARM stub or Thumb). Flipping bit 0 of one ARM-stub literal and one Thumb literal in the loader is caught.
  - Every call must return to the trap address.
  - The table hook is reached, the file is loaded, relocated and run.
  - Group, screen, 49 key-up handlers and the 10 s timer are set up.
  - The screen renders (`build/emu_screen.ppm`).
  - A key press defers the close, de-init frees the block exactly once, and ASM calls run with IRQs enabled.
  - Each of the following runs the stock player with the globals set and cleared, and without leaks:
    - no file
    - bad header
    - truncated file
    - pool too small
    - alloc failure
    - no ASM pool
    - ids in use
    - no drive letter
    - short read, bad checksum, ABI 1 header, a relocation past the image, a relocation into the header
    - group create failing, group enter failing (with a synchronous or a deferred de-init)
  - The video's own drive is tried first, then `FS_GetDrive`, then `E:`.
  - A player returning nonzero after `ui_begin` keeps the UI. `on_deinit` runs before the free. A synchronous de-init inside `group_close` frees once and does not re-arm. A group that never closes gets 4 close attempts.
  - `scrn_enter` returning 0 (deferred) keeps the UI with the player. Its timeout still closes the group.

Open risks (static analysis could not settle these):
1. The MMI ALICE-to-ZIMAGE thunks (`0x103389xx`) were first identified only from call sites. The mismatch is now explained: ZIMAGE runs at `0xF030CB00`, so an IDB address is the real address + `0x3500`. With that shift, `group_create`, `group_enter`, `group_close`, `node_exists` and `scrn_enter` read as expected. However, `group_enter` (IDB `0xF0367B00` → `0xF03820A4`) and `scrn_enter` (IDB `0xF03672EC` → `0xF03824A4`) can **defer** the entry when the framework is mid-transition. In that case `scrn_enter` returns 0, and the framework calls the entry function again later.
2. The group de-init event id (15) and `user_data` at +4 are inferred. If either is wrong, the block leaks on exit (magic check), or it is freed early (crash).
3. Draw target: the player draws on whatever GDI layer is active after `scrn_enter` and calls `blt_previous`. If the file manager leaves extra blt layers or a clip rectangle in place, the picture may be partial. This is cosmetic.
4. The ASM free size is unknown, and it is unknown whether code may execute from that RAM. No MPU was seen, ZIMAGE runs from `0xF03xxxxx`, and ARM7EJ-S has no caches.
5. ASM blocks are charged to the file manager's app id. If an ASM "stop apps to free memory" flow ever lists the file manager, the player's block shows up under it.
6. The screen type 0 semantics and `FS_GetDrive` with no card are untested.

## Diagnostics (after the first on-device run)

On the device the stock player ran (audio, normal HUD) and the test player drew nothing.
`make diag` builds two drop-in replacements that log every step:
- `build/patch/loader_diag.bin`: 2048 bytes for flash `0x08F800` (the table entry stays the same). The full image is in `build/patch_diag/`.
- `build/aceplayer_diag.bin`: copy it to the card as `aceplayer.bin`.

Both use `include/ace_log.h`. Each step appends `tag [text] aaaaaaaa bbbbbbbb` to `<drive>:\acelog.txt` (the video's drive; after the player is found, the player's drive). Every line is its own open (`FS_CREATE` `0x10000`), size check, seek to end, write and close. Once the file reaches 16 KB nothing more is written; delete it to start over. The normal loader logs nothing.

Loader lines:

| Tag | a | b |
| --- | --- | --- |
| `entry <path>` | menu id << 16 \| current app id (`*(u16 *)0xF00D9D28`) | SP on entry |
| `open <name>` | handle (negative = error) | `FS_GetDrive << 8` \| try index |
| `bad_hdr` | file size | magic |
| `pool` | max alloc (0 = no pool or bad magic) | size needed |
| `call` | entry | ctx |
| `ui` | ids in use (bit 0 group, 1 screen, 2..4 timers) \| group created << 8 | `group_enter` result (gid, 0 = failed) |
| `ret` | player rc | ctx flags (bit 0 UI active) \| de-init during the call << 8 |
| `stock` | reason: 1 no path, 2 no file, 3 header, 4 pool, 5 alloc, 6 read, 7 reloc, 8 checksum, `0x1xx` player rc | info |

The `p_*` lines of the diagnostic player are documented at the top of `player_diag/diag_player.c`.

The production loader now also tries the video's own drive first. `run_ace` returns these reason codes.

## Reverting

Write `build/patch/revert/table_entry.orig.bin` at `0x100ABC` and
`build/patch/revert/loader.orig.bin` at `0x08F800`, or reflash the original
dump. Deleting `aceplayer.bin` from the card also restores stock behaviour,
because the loader falls back on its own.
