# ace-mt6261

**A modern video player for the Ace MT6261D keypad phone: zoom, landscape, subtitles, H.263 and sidecar audio, loaded into the stock firmware.**

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
![Language: C](https://img.shields.io/badge/language-C99-blue.svg)
![Target: ARM7EJ-S](https://img.shields.io/badge/target-MT6261D%20ARM7EJ--S-lightgrey.svg)

Native ARM7EJ-S media player and flash hook for the **Ace keypad phone**
(`MediaTek MT6261D`, `GC9305` 240×320 LCD, 4 MB NOR flash, MAUI 11C `ACE_FE_4_V14_20231219`).

> **No firmware in this repo.** This project ships only its own code. It contains no MediaTek
> firmware, SDK headers or decompiled code. The flash hook and boot-art tools work on
> **your own phone's dump** (`dump/ace-mt6261-flash-4mb.bin`, read with
> [mediatek_flash](https://github.com/ilyakurdyukov/mediatek_flash)); the dump never leaves
> your machine (`dump/` and `unpacked/` are git-ignored, and the dump holds your IMEI).

## Support

| Item | Status |
| --- | --- |
| Ace MT6261D, firmware `ACE_FE_4_V14_20231219` | supported, tested on the phone |
| Other MT6261 phones / firmware builds | not supported (hook addresses are build-specific) |
| MJPEG in MP4/MOV/AVI, H.263 baseline in 3GP/MP4/AVI | yes |
| MPEG-4 Part 2, H.264 | no: convert with `tools/ace_convert.py` |
| Sidecar audio at 1× | tested on the phone |
| Sidecar audio at 0.5×/1.5×/2× | host and emulator only |

## Architecture

```mermaid
flowchart LR
  conv[tools/ace_convert.py<br/>ffmpeg] -->|clip.mp4 + clip.mp3| card[(SD card)]
  card --> demux[mp4_demux / avi_demux]
  demux --> dec[ace_jpeg TJpgDec / h263_dec + vid_seq]
  dec --> blit[zoom_blit: YUV/RGB565, zoom, landscape, OSD, SRT]
  blit --> lcd[GC9305 LCD]
  card --> sync[av_sync: sidecar audio clock]
  sync --> core[player_core]
  core --> demux
  hook[hook/ loader in stock firmware] -->|File manager > Play| core
```

## Features
- **MP4 container demuxer (`src/mp4_demux.c`):** Full ISO-BMFF (`ftyp`/`moov`/`trak`/`mdia`/`minf`/`stbl`/`stsd`/`stts`/`stsc`/`stsz`/`stco`/`co64`/`mdat`) parser for MJPEG-in-MP4 + MP3/AAC/PCM audio with millisecond seeking.
- **AVI demuxer (`src/avi_demux.c`):** Full `RIFF`/`AVI `/`hdrl`/`movi` parser with seeking.
- **H.263 decoder (`src/h263_dec.c`, `src/vid_seq.c`):** Clean-room H.263 baseline (sub-QCIF/QCIF/CIF, I/P pictures, GOB headers) for 3GP (`s263`), MP4 and AVI (`H263`) — the format camera phones record. Decodes in order from the last keyframe (seek = back to the I picture, catch-up when late) and converts YUV 4:2:0 to RGB565 inside the zoom/landscape blit, with H.263's 12:11 pixel aspect (CIF/QCIF show as 4:3). Matches ffmpeg's decode at > 60 dB PSNR.
- **Video Zoom & Pan (`src/zoom_blit.c`):** Fast fixed-point RGB565 zoom (**1.0× / 1.5× / 2.0× / 3.0× / 4.0×**) + clamped D-pad panning + **90° Landscape fullscreen**.
- **Rich OSD & Subtitles (`src/zoom_blit.c`, `src/srt_parser.c`):** Progress bar, `MM:SS` timestamps (`H:MM:SS` for clips of 100 minutes or more), zoom/speed/volume/A–B loop badges, and `.srt` subtitle rendering (LF, CRLF or CR line ends, `{\an8}`-style tags dropped).
- **Sidecar audio (`src/av_sync.c`, `src/ace_audio.h`):** `<video>.mp3` or `<video>.amr` next to the clip plays through the firmware's MDI audio API and is the master clock (see below).
- **Companion converter (`tools/ace_convert.py`):** Converts any H.264/HEVC/MKV/MP4/3GP video to Ace-native MJPEG-in-MP4 plus the sidecar audio via `ffmpeg`, one file or a whole directory.

## Keypad Controls
| Key | Action |
| --- | --- |
| `OK` | Play / Pause |
| `#` | Cycle Zoom (`1.0×` → `1.5×` → `2.0×` → `3.0×` → `4.0×`) |
| `D-Pad` (zoomed) | Pan across zoomed video |
| `Left` / `Right` (1×) | Seek `±10s` (`7` / `9` for `±60s`) |
| `Up` / `Down` (1×), side keys | Volume up / down (level 0–15, 0 mutes; remembered) |
| `*` | Toggle 90° Landscape Fullscreen |
| `1` | Cycle Playback Speed (`0.5×` / `1.0×` / `1.5×` / `2.0×`) |
| `2` | Set / Clear A–B Loop |
| `3` | Toggle OSD |
| `0` | Reset Zoom & Pan to `1.0×` |

## On the phone (OS-hosted module)
`build/aceplayer.bin` runs inside the stock MMI, started by the flash loader in
`hook/` (File manager -> Options -> Play). It plays **Motion-JPEG** video in MP4/MOV
or AVI and **H.263 baseline** video in 3GP/MP4/AVI with the features above.
Anything else (MPEG-4/XviD, H.263 with PLUSPTYPE or Annexes D-G, pictures
larger than CIF) is handed back to the stock player. A `<video>.srt` next to the clip is
shown as subtitles; positions and the volume are remembered in `<card>:\aceplayer.res`.
RSK/Clear exits; so does the player itself after 10 failed card reads in a row
(card removed). An MP4 whose `stts`/`stsc` table does not fit the player's
(`ACE_MP4_MAX_STTS`/`ACE_MP4_MAX_STSC` in `src/mp4_demux.h`) goes to the stock
player. JPEG decoding is software (vendored TJpgDec, `src/vendor/tjpgd`).
With `PLAYER_LOG=1` (default) the player appends one line per refused clip or
card failure to `<card>:\acelog.txt` (capped at 16 KiB, `hook/include/ace_log.h`);
`make module PLAYER_LOG=0` drops the log.

**Audio.** The firmware cannot play the audio track inside an `.mp4`/`.3gp`
(re/audio/README.md), so the audio is a sidecar file in the same folder with the
same name: `clip.mp4` + `clip.mp3` (or `clip.amr`); `tools/ace_convert.py` writes
it. The player suspends background music while it is on screen, plays the
sidecar from the current position and follows the audio clock (polled every
300 ms, interpolated with the 32 kHz counter). Seek, A–B loop and replay restart
the audio at the new position. Without a sidecar, or when the audio is refused (call
in progress, recording) or fails, the video plays silently on its own clock and
no audio call is made. A call or closing the player stops the audio and gives
the audio back to background players. The 1× sidecar path has been verified on
the phone.

**Audio at other speeds.** The firmware has no rate control, so the converter
also writes a pitch-preserving time-stretched sidecar (ffmpeg `atempo`) for each
other speed: `clip.s050.<ext>`, `clip.s150.<ext>`, `clip.s200.<ext>` (AMR if
the source is AMR-NB and ffmpeg has `libopencore_amrnb`, else MP3). At speed s
the player plays that file from `video_ms / s` and reads its clock as
`audio_ms × s`; changing speed stops the audio and plays the other file at the
mapped position. Seek, A–B loop and pause work the same at every speed. A
speed without its sidecar is silent (video on the wall clock). This speed path
is tested on the host and in the emulator only, not yet on the phone.

```bash
nix develop $ARM_SHELL -c make module      # -> build/aceplayer.bin + size/RAM report
nix develop $ARM_SHELL -c make emu-module \
    EMU_PYTHON=/path/to/python-with-unicorn                            # real binary via the loader, emulated
```

## Build & Test
```bash
# Host unit tests (MP4 + AVI + SRT + Zoom/Pan/Rotate + audio sync + PPM previews,
# H.263 decode vs ffmpeg's reference in tests/data, see tools/make_h263_fixtures.sh,
# and tests/test_edge_cases.c: crafted index/resume/SRT/aspect corner cases)
make test

# Cross-compile ARM7EJ-S Thumb binary (ARM_SHELL = any flake providing arm-none-eabi-gcc)
nix develop $ARM_SHELL -c make arm

# Convert any video for the Ace phone: output-ace.mp4 + output-ace.mp3 (or .amr
# when the source is a 3GP with AMR-NB audio, copied without re-encoding),
# plus output-ace.s050/.s150/.s200.mp3 (time-stretched audio for 0.5x/1.5x/2x)
python3 tools/ace_convert.py input.mp4 output-ace.mp4
# Batch: every video in a directory, ffmpeg quiet; 15 fps by default (--fps)
python3 tools/ace_convert.py --quiet ~/Videos/ ace-out/
```

## Safe RAM-Only Testing (Zero Flash Writes)
```bash
python3 tools/mtk_ram_run.py build/aceplayer-mt6261.bin --addr 0x70007000 --no-jump
```

## Flashing patches (battery out, USB in)

`tools/ace_flash_patch.sh [--connect] OFFSET:FILE ...` backs every region up to
`dump/patch-backups/`, writes it with [mediatek_flash](https://github.com/ilyakurdyukov/mediatek_flash)
(`third_party/mediatek_flash`, not tracked: clone it there and build `mtk_dump` and
`payload/payload.bin`; the payload needs `-fno-jump-tables`), and verifies by read-back.

- The phone runs on USB power alone in BROM mode; large writes (~150 KB) sometimes drop
  the connection mid-erase. Split them into 16 KB pieces; already-matching pieces are skipped.
- A booted phone in USB "COM port" mode has the same `0e8d:0003` ID as BROM (it is the
  AT-command modem port). The script refuses it: BROM has no USB product string.

## Boot artwork

`tools/boot_art.py DUMP OUTDIR --gif art/boot/boot_anim.gif --logo art/boot/boot_still.png`
builds patches for the power-on animation (GIF resource at 0xB55EC, at most 18465 B,
240x320) and the raw boot logo (RGB565 LE pixels from 0x6AAB9, stopping
before the hook loader at 0x8F800), plus `revert/` copies of the original bytes. The current
art is the material-mascot "greet" animation and "idle" face.

Untracked third-party checkouts: `third_party/mediatek_flash`
(github.com/ilyakurdyukov/mediatek_flash) and `tools/mtk_fw_tools` (github.com/donnm/mtk_fw_tools).
`dump/` (the phone's flash, including its NVRAM) and `unpacked/` (extracted firmware) stay local only.

## Roadmap

- Speed-changed sidecar audio verified on the phone.
- MPEG-4 Part 2 (simple profile) decoding.
- A firmware-version check in the hook loader that refuses unknown builds.

## Licence

MIT, see [LICENSE](LICENSE). `src/vendor/tjpgd` is TJpgDec by ChaN (BSD-style, see
`src/vendor/tjpgd/VENDORED.txt`). The boot art in `art/boot/` is rendered from
[material-mascot](https://github.com/maxmaster55/material-mascot) (MIT, same author);
the H.263 test clips are synthetic (ffmpeg `testsrc2`, `tools/make_h263_fixtures.sh`).
