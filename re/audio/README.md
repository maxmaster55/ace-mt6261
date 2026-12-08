# Audio for the player module: MDI audio API (static RE)

This page is static analysis of `unpacked/ace-mt6261-runtime.elf.i64`. Nothing here has been run on the phone yet. Markers: **V** means read from the code; **I** means inferred from call sites, MAUI numbering, or arithmetic in callers.

All the functions below are Thumb code in ALICE, so their IDB addresses are their runtime addresses. The only ZIMAGE code involved is the extension→format map: it is at IDB 0xF033F54C, which is runtime 0xF033C04C (the ROM thunk 0x10337F38 jumps to 0xF033C04C).

- Header: [`src/ace_audio.h`](../../src/ace_audio.h), used by the player (`src/main_ace_os.c`, sync logic in `src/av_sync.c`).
- Helpers: `ida/` (`run.sh script.py`, `lib.py`, `sw.py`). `med_dispatch.py` decodes MED's message switch tables. The tables use the switch8 helper at 0x1005BBA0, which jumps to TCM 0x70008BAC. Hex-Rays shows every such call as a garbled `sub_1005BBA0()`.

## Recommendation

1. **Ship the audio as a sidecar file next to the video** and play it with `mdi_audio_play_file_portion_with_vol_path` (0x103652EC), using `start_ms` as the seek.
   - For the user's 3GP files, copy the AMR-NB track out without re-encoding to `<name>.amr` (`ffmpeg -i x.3gp -vn -c:a copy x.amr`). MED maps `.AMR` to format 3.
   - For everything else, write `<name>.mp3` (CBR). MED maps `.MP3` to DAF, format 5.
2. **Audio is the master clock.** Poll `mdi_audio_get_progress_time` (0x10421B6C) every 250-500 ms. In between, interpolate with the 32 kHz tick (`ACE_GetTicks32k`).
3. **Seek** = `stop_file`, then play again with the new `start_ms`. **Pause/resume** use the MDI pause/resume calls.
4. **Speed ≠ 1×:** there is no time-stretch, so the PC converter writes one time-stretched sidecar per speed (`<name>.s150.mp3` etc.). The player stops the current file and plays that speed's file at `video_ms / speed`, and reads its clock as `audio_ms × speed`. A speed without a sidecar is silent.

You **cannot** point the audio API at the `.mp4`/`.3gp` itself. The extension map has no MP4, 3GP or M4A entry (V, see §2). The stock player plays MP4 audio inside the MED *video* engine, not through MDI audio (§3).

## 1. API (MMI side, ALICE)

MDI audio state block: base 0xF0149CEC.

| Offset | Address | Meaning | |
|---|---|---|---|
| +3 | 0xF0149CEF | state: 0 idle, 1 play, 2 paused, 3 rec, 4 rec-paused | V |
| +4 | 0xF0149CF0 | kind: 3 memory, 4 file, 5/6 record, 7 background/FM | V |
| +5 | 0xF0149CF1 | sequence number, incremented on every play | V |
| +8 | 0xF0149CF4 | background-play-allowed flag | V |
| +0x14 | 0xF0149D00 | handler | V |
| +0x24 | 0xF0149D10 | user_data | V |
| +0x34 | 0xF0149D20 | "duration update" callback, set by 0x10421BA0 | V |

MOD_MMI = 145 and MOD_MED = 192 (V). They come from `sub_1037D398(dest, msg, local, peer)`, the ILM send used by every wrapper.

| Function (MAUI name, I) | Addr | Prototype | MED msg | Evidence |
|---|---|---|---|---|
| play_file_portion_with_vol_path | 0x103652EC | `(path, start_ms, end_ms, style, cache, cb, user, vol, path_out)` | 17782, blocking (event 1) | V: disasm; request builder 0x1039F2FC copies 512 B of path to msg+28; MED handler 0x1022AC98 |
| play_string_portion_with_vol_path | 0x103A88A0 | `(data, len, fmt, start_ms, end_ms, style, cb, user, vol, path_out, blocking)` | 17778 | V: disasm; builder 0x103B97E8; MED 0x1022ABDC; wrapper 0x10372FBC = the same call with start=end=0, blocking=1 |
| stop_file | 0x103680F0 | `void` | 17784, blocking (event 2) | V: acts only if state 1/2 and kind 4; calls cb(-9006) itself |
| stop_string | 0x10373AC0 | `void` | 17780 | V: kind 3 |
| pause | 0x10431838 | `(cb, user)` | 20558, blocking (event 8) | V: state 1→2; re-stores cb/user; MED 0x1022AACC calls player vtbl[4] |
| resume | 0x10431890 | `(cb, user)` | 20560, blocking (event 16) | V: state 2→1; MED 0x1022AE34 calls vtbl[5] |
| get_progress_time | 0x10421B6C | `(u32 *ms)` | 20579, blocking (event 0x8000) | V: needs state 1/2 and kind 3/4; MED 0x1022AA4C calls `player->get_param(2,&v)`; result in 0xF012E6D0/D4 |
| get_duration | 0x1033537C | `(path, u32 *ms)` | 20578, blocking (event 0x1000) | V: MED 0x1022A974 opens a player on the file |
| set_volume | 0x10378816 | `(type, vol)` | 17767, blocking (event 0x4000) | V: builder 0x103AFF30 {+8 level, +16 type, +19/+20 = 1} |
| set_mute | 0x1034F460 | `(type, mute)` | 20570 | V: 0x103CEF0C |
| suspend_background_play | 0x1037A614 | `void` | (none) | V: flag=0; stop-all 0x1037692C unless a call is active |
| resume_background_play | 0x1037A11C | `void` | (none) | V: flag=1; timer 7607/3 s → 0x102F15C0 → background owner cb(-9014) |
| (stop all) | 0x1037692C | `void` | (none) | V |
| set "duration update" cb | 0x10421BA0 | `(void (*)(u32 ms))` | ind 20565 | V: stores 0xF0149D20 |

### Notes on the arguments

- **play_file arguments (V, disasm 0x103652EC..0x10365372).**
  - The request struct passed to 0x1039A848 is `+4 path, +8 style, +16/+20 = sub_1035CB84(6, vol, style), +24 path_out, +26 seq, +28 start, +32 end, +36 cache`.
  - MED (0x1022AC98 → 0x1030AA88) forwards start as flag 1 → `set_param(2, start)` and end as flag 2 → `set_param(3, end)`. Each flag is set only if the value is non-zero.
  - The cache goes as flag 0x10 → `set_param(0, {cache, 2048})` (0x1033CDC0). MED also starts building the cache in the background (`sub_1026D768(.., file, cache, 2048, 0, 0)`).
- **Unit = ms (I).** The music player plays with `start = *(u32*)0xF0130F04` (0x1041CE6C). It fills that same variable from get_progress_time (0x10421D54) and steps it with `+= 1000` and `> 500` comparisons. get_progress_time reads the same `get_param(2)` that play writes with `set_param(2)`.
- **Busy rules (V, 0x1036775C mode 0, called first by both play functions).**
  - Recording (state 3/4/6), or a call or "blocked" flag (0x1036CF1E), returns **-9002**.
  - Otherwise any current file/memory play is terminated: its cb gets -9006, synchronously.
  - There is **no app id and no audio-manager registration** in this MDI. Arbitration is only this state check plus the background flag.
  - MED itself refuses with result 2 → -9001 when its state is 1/33/34/39 or `ctx+8 == 1` (0x1030AA88).
- **Completion (V).**
  - play_file registers protocol event **17786** → 0x1039A53C.
  - That handler checks `msg+4 == seq` and state 1/2, sets the state to 0, clears the handler slot, and calls `cb(map(msg+6), user)`.
  - The map (0x10376D70) is: 0→0, 3→-9003, 5→**-9005 end of file**, 6→**-9006 terminated**, 32→-9032, 117→-9117, anything else → -9001.
  - Protocol event 20565 → 0x1039A584 calls the 0xF0149D20 callback with a ms value. MED sends it from 0x10261D28 on player event 16, for formats 3/4/5/6/13/16/30/32/101, with `get_param(3)`.
  - The music player stores that value into its *duration* variable (0x10421C68 → 0xF01308BC). So it is a duration refresh (useful for VBR), **not** a progress tick (I).
  - Because the callbacks come through the MMI queue, the player must keep returning to the MMI loop, which its tick timer already does.
- **Volume byte (V, 0x1035DCE0).**
  - Bits 0-5 are the level.
  - 0x80 means use the level directly (0..15).
  - 0x40 means level-1, where 0 is mute.
  - With neither flag, the level is a 0..6 index into a table.
  - With a level byte below 0x80 and style 0, `sub_1035CB84` starts a crescendo timer (7609).
  - Stock video player: `set_volume(6, v|0x80)` with v in 0..15, mute via `set_mute(6,1)`. Music player: `vol|0xC0`.
- **Pause/resume quirk (V).** They overwrite the stored cb/user. A return of -9024 means MED answered 24 (cannot pause). Then the music player shows a message and keeps playing.

## 2. Formats (V: 0xF033F54C, runtime 0xF033C04C)

MED derives the play-file format from the last characters of the extension, upper-cased:

| Extension | Format |
|---|---|
| VM | 2 |
| IMY | 18 |
| MID | 17 |
| WAV | 13 |
| PCM | 7 |
| DVI | 11 |
| MP3 | **5 (DAF)** |
| MP2 | 32 |
| AMR | **3** |
| AAC | 6 |
| JPG | 110 |
| MIDI | 17 |
| anything else | **-1** |

So `.mp4`, `.3gp` and `.m4a` are not playable through MDI audio (V).

- MED codec parsers present: `DafParser.c`, `AacParser.c`, `AmrParser.c`, `WavDecoder.c`, `daf_seek.c`, `aud_build_cache.c` (V, strings). DAF seeking has dedicated code; a mid-file start on MP3 is supported by design (I).
- Memory play takes an explicit format (msg+35). It plays from a buffer that must hold the whole stream, read in place (I: source mode 3 in 0x1027B498).
- AMR-NB is about 1.5 KB/s at 12.2 kbit/s, so a 10-minute clip is about 0.9 MB. That makes RAM-resident AMR an option when no sidecar exists:
  - Prefix the frames with `#!AMR\n`.
  - Play with `play_string_portion(buf, len, 3, start_ms, ...)`.
  - Stop with `stop_string`.
  - This depends on finding that much contiguous memory. It is unverified.

## 3. What the stock video player does (dcm_17, `scratchpad/dcm17_named.c`)

- **Entry** (0xF03E6F94 in the IDB):
  - `0x1037A200()`, purpose unknown: it sets the hook 0xF00F47A0 = 0x1039A478.
  - `0x1036759E(66)`, which goes to 0x10375384 and stops a profile tone that is playing.
  - `0x1037D114(8)` stores 8 to 0xF00989DC. Its meaning is unknown; it may be the keypad-tone state.
  - **`0x1037A614()` suspend_background_play.**
  - `0x1037D22C(0)`, purpose unknown: a timer/backlight helper with 53 callers.
  - Then `set_mute(6,1)` or `set_volume(6, v|0x80)` (v saved at 0xF0132799, 0..15).
- **Volume keys:** `set_volume(6, v|0x80)` (0xF03E58F0/0xF03E5942).
- **Play:** the MDI *video* API `0x1039A6F4(.., 1, 1, 1, 4 /*audio path*/, .., 100 /*speed %*/, cb, 0)`. The MED video engine demuxes and decodes the MP4 audio itself. dcm_17 makes **no** MDI-audio play calls (V: the import list in dcm17.c).
- **Exit** (0xF03E716C):
  - `set_mute(6,0)`
  - **`0x1037A11C()` resume_background_play**
- **Keypad tones** go through `0x10363334` (play-id, msg 17774, MED 0x1022AB30). This is a separate path that does not call the busy/terminate logic 0x1036775C, so a key tone does not stop file playback (I). Whether MED mixes or drops it is untested.

Rejected alternative: driving `mdi_video` for audio only. It would also open the HW/MED MJPEG decode and the renderer, which our module already owns.

## 4. Seek, speed, sync

- **Arbitrary start:** use `start_ms` in play_file_portion (V: plumbing to `set_param(2)`; I: unit ms).
  - Passing a 2048-byte `cache` speeds up DAF seeks. Keep the buffer alive until stop, and reuse it only for the same file.
  - `NULL` is allowed: the flag is set only if the cache is non-null (V).
- **Seek while playing:** `stop_file()`, ignore the synchronous `-9006`, then play with the new start.
  - Calling play directly would also pre-empt the old play (V), but the explicit stop is clearer.
- **Seek while paused:** stop, remember the target, and play at that offset on resume.
- **Speed:** no time-stretch or rate API exists (V: no rate parameter anywhere in MDI/MED audio; I: no time-stretch strings). At ≠1× use `stop_file`, not mute: muted audio keeps running at 1× and drifts. The player therefore switches to a sidecar stretched on the PC for that speed (`tools/ace_convert.py`, ffmpeg `atempo`), started at `video_ms / speed` (`src/av_sync.c`).
- **Sync clock:** after play returns 0, poll get_progress_time until it advances, then lock the video clock as `video_ms = audio_ms + (ticks_now - ticks_at_query)`. Re-anchor every 250-500 ms. Each poll is one blocking MED round trip.
  - Startup latency after play and the polling cost are untested. Measure both on the device.

## 5. Call sequence for the module

```c
#include "ace_audio.h"

/* open (on player start, MMI task) */
ACE_MDI_SuspendBackground();                       /* stops the music player/FM, like the stock video player */
ACE_MDI_SetVolume(ACE_AUD_VOL_TYPE_MEDIA, ACE_AUD_VOL_EX(vol));   /* vol 0..15 */
/* optional: ACE_MDI_GetDuration(side_path, &dur_ms); */

/* play at offset */
static void on_audio(int res, void *u) {          /* runs on the MMI task */
    if (res == ACE_MDI_AUDIO_TERMINATED) return;    /* our own stop/seek */
    /* -9005 = audio reached its end; any other code is an error: run video-clocked */
}
int r = ACE_MDI_PlayFilePortion(side_path, pos_ms, 0, ACE_AUD_PLAY_ONCE, NULL /*or cache[2048]*/,
                                on_audio, 0, ACE_AUD_VOL_EX(vol), ACE_AUD_PATH_DEFAULT);
/* r: 0 ok; -9002 busy (call/recording); -9001 fail (no file, bad format) -> play silently */

/* position for A/V sync */
uint32_t a_ms; if (ACE_MDI_GetProgressTime(&a_ms) == 0) { /* re-anchor the clock */ }

/* pause / resume */
ACE_MDI_Pause(on_audio, 0);
ACE_MDI_Resume(on_audio, 0);

/* seek, or leaving 1x speed */
ACE_MDI_StopFile();                                 /* on_audio(-9006) fires synchronously */
ACE_MDI_PlayFilePortion(side_path, new_ms, 0, ACE_AUD_PLAY_ONCE, NULL, on_audio, 0,
                        ACE_AUD_VOL_EX(vol), ACE_AUD_PATH_DEFAULT);

/* volume keys */
ACE_MDI_SetVolume(ACE_AUD_VOL_TYPE_MEDIA, ACE_AUD_VOL_EX(vol));

/* stop + close */
ACE_MDI_StopFile();
ACE_MDI_ResumeBackground();
```

### Practical notes

- **Sidecar lookup:** replace the video extension in the UCS-2 path with `.mp3`, then `.amr`. Check with FS_Open/FS_Close before calling play. The path copied into the message is limited to 512 bytes (V).
- **Concurrent file access:** MED opens its file itself. Its MMA file path, for example, uses `0x102FFF54(path, 0x40000500)`, which is READ_ONLY|NO_DIR|NOBUSY_CHECK with no FS_OPEN_SHARED. A sidecar avoids any sharing question with the video file the module is reading.
- **CPU:** MP3 is decoded on the MCU in the MED task (`daf_comp_drv.c`) while the module decodes MJPEG on the MMI task. AMR is cheaper. Measure frame drops on the device.

## 6. MED message map (V, `ida/med_dispatch.py`)

The dispatcher is at 0x1021D448 (`msg = ilm+6`).

| Message | Handler | Meaning |
|---|---|---|
| 17767 | 0x1022A37C | set volume |
| 17774 | 0x1022AB30 | play id/tone |
| 17778 | 0x1022ABDC | play memory |
| 17780 | 0x1022AF78 | stop memory |
| 17782 | 0x1022AC98 | play file |
| 17784 | 0x1022AFD8 | stop file |
| 20558 | 0x1022AACC | pause |
| 20560 | 0x1022AE34 | resume |
| 20569 | 0x1022ADB8 | play file, variant flag=1 |
| 20570 | 0x1022B26C | mute |
| 20578 | 0x1022A974 | get duration |
| 20579 | 0x1022AA4C | get progress |
| 20581 | 0x1022AD24 | file check |

MED → MMI indications:

| Message | Meaning |
|---|---|
| 17786 | play finished |
| 20565 | duration update, sent by 0x1027D400 |
| 20564 | record |
