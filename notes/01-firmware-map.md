# Ace MT6261D — Firmware & Media Player RE Map

## Device & Dump
- **SoC:** MediaTek MT6261D (`HW_CODE=0x6261`, `HW_SUB=0x8000`, `HW_VER=0xcb01`, `SW_VER=0x0001`)
- **LCD:** GC9305 (240x320 QVGA)
- **Flash:** 4 MB Serial NOR (`ace-mt6261-flash-4mb.bin`, SHA-256 `6c3c3a8b3ad29cb87374e604fe676a441752d38e49224e6f25bd4460eeaabf65`)
- **Firmware:** `YRCT61D_11C_PCB01_GPRS_MT6261_S00.ACE_FE_4_V14_20231219.BIN` (MAUI 11C `11CW1352MP`, unsigned `sig_len=0x0`)

## Flash & Execution Map
| Region | Flash Offset | Exec Base | Size | Notes |
| --- | --- | --- | --- | --- |
| `ARM_BL` | `0x000800` | `0x70006000` | `0x1eac` | Internal SRAM bootloader |
| `ARM_EXT_BL` | `0x002800` | `0x10002800` | `0x7a48` | External bootloader |
| `ROM` | `0x00b000` | `0x1000b000` | `0x10e650` | Uncompressed kernel, HAL, G2D, GDI, HW JPEG, Audio |
| `VIVA` | `0x119a50` | — | `0x267ea8` | Contains `ZIMAGE` (`0x119a9c`), `DCMGBODY` (`0x17b200`), `ALICE_2` (`0x1aa300`) |
| `ALICE_2` (unpacked) | `0x1aa300` | `0x10212000` | `0x24a860` | Unpacked via `unalice.py` (verified: 590/800 ROM Thumb ptrs align to `PUSH {..., lr}` at `0x10212000`) |
| FAT / NVRAM | `0x3818f8` | — | `0x7e708` | ~505 KB user/NVRAM |

## Key Confirmed Code Landmarks (Combined Image at `0x10000000`)
- `GC9305 LCD_id check`: string `0x10023f98`, ref `0x10023f5e` (`ADR r1`)
- `g2d_common_api.c`: string `0x10012608`, ref `0x100125e4` (`ADR r1`)
- `gdi_image_hwjpg_v2.c`: string `0x1004c034`, ref `0x1004bdce` (`ADR r1`)
- `gdi_layer.c`: string `0x10055614`, refs `0x100555ba`, `0x100555f4` (`ADR r1`)
- `aud_player_media.c`: string `0x10264d04`, ref `0x10264cc4` (`ADR r2`)
- `daf_seek.c` (MP3 seek): string `0x102c2cf4`, refs `0x102c2c50`, `0x102c2c82`, `0x102c2ce0`
- `mdi_common.c`: string `0x103bffa0`, ref `0x103bff6a` (`ADR r2`)
- `MJPEG_DEC_EVEVT`: string `0x1041f260`, ref `0x1041f242` (`ADR r0`)
- File extension table (`.avi`, `.3gp`, `.mp4`, `.jpg`, ...): `0x1006a5e8..0x1006a68c`
- MIME type table (`video/avi`, `video/3gp`, `video/mp4`, `video/mpeg4`, ...): `0x100c6bc0..0x100c6c24`

## Video Codec Findings
- Stock firmware has **AVI (`RIFF`/`movi`) + MJPEG (`MJPEG_DEC_EVEVT` + HW JPEG `gdi_image_hwjpg_v2.c`)** compiled in.
- Stock firmware does **NOT** include an MP4 box parser (`ftyp`/`moov`/`mdat`/`stsz`/`stco` absent) — which explains why `.mp4` files don't play out of the box.
- MRE (`.vxp`) is not compiled in (`Z:\@mre\` is only a residual path string).
