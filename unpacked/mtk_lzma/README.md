# MTK compressed regions: unpack and byte-exact repack

Ace MT6261D flash (4 MB dump `dump/ace-mt6261-flash-4mb.bin`), all offsets are flash offsets (mapped at 0x10000000).

## Container layout
- `0x119a50` GFH FILE_INFO "MMM\x01" (size 0x38): load 0x10119a50, file_len 0x267ea8, **sig_len 0** (no hash or signature over this image; nothing to fix up after repacking).
- `0x119a84` pointer table: {3, 0x10119a50, 0x10119a9c ZIMAGE, 0 BOOT_ZIMAGE, 0x1017b200 DCMGBODY, 0x101aa300 ALICE_2, 1}.
- **ZIMAGE** `0x119a9c`: u32 count=1, then 20-byte entries {type, data_off (from 0x119a9c), comp_len (13-byte LZMA header + stream), dest_off (+0xF0310000), usize}.
  The only entry is type 3, data at `0x119ab4`, comp_len 0x6174a, usize 0xAAD2C, loaded by ROM `sub_1000DCE8 -> sub_1000EAB4 -> sub_100103EC` to **0xF0310000**.
  Type 3 means LZMA (props 0x5C = lc2 lp0 pb2, dict 4 MB, no end marker). It uses a **preset dictionary** = the runtime ALICE window 0x10212000..0x1045C860 (`../alice-py.bin`), the first literal uses context byte 0, and an ARM-Thumb BL/BLX BCJ filter (`sub_10048998`) runs on the output.
  The stream ends at 0x17b1fe, and the 2 pad bytes (00) are the only slack before DCMGBODY.
- **DCMGBODY** `0x17b200`: "DCMGBODY" + version, u32 count=21 at 0x17b288, then 20-byte entries {tag[4] (tag[0] = DCM id - 0x100), exec_addr, usize, comp_len, blob_off (from 0x17b200)}.
  Each blob is {u32 1, u32 usize, u32 comp_len} + 13-byte LZMA header + stream (plain LZMA, no dictionary). The blob output is BCJ-filtered as for ZIMAGE, which is proven by intra-overlay BL targets: 0-3 of 300-700 land on PUSH raw, versus 184-344 after BCJ.
  Blobs are packed back to back, 4-byte aligned, with 00 padding. The last one ends at 0x1aa2fd; ALICE_2 starts at 0x1aa300.
  The decoded overlay starts with a 0x2C-byte "DCM_COMPRESS_CANDIDATE_HDR_V01" header. ROM `sub_10212168` finds the body by scanning for "DCMG","BODY" from 0x10170000, and the RAM descriptor table is at 0xF0095A78 (RW-init).
- Neither ZIMAGE nor DCM has a checksum.

## Files (in `../decompressed/`)
- `zimage_0xF0310000.bin` is the runtime image after BCJ (identical to a unicorn emulation of the ROM decoder). `*_preBCJ.bin` is the raw LZMA output.
- `dcm_NN_<tag>_0x<exec>.bin` is each overlay at its exec address, with `*_preBCJ.bin` variants.
- `manifest.json` records every header field.
- `../ace-mt6261-runtime.elf` (with `.i64`) contains ROM + runtime ALICE at 0x10000000, RW data at 0xF00959E0 and ZIMAGE at 0xF0310000, all with correct (relative) BLs. `../ace-mt6261-runtime-0x10000000.bin` is ROM + alice-py.

## Re-pack
```
python3 -I mtk_compressed.py verify  <flash.bin>     # re-encodes ZIMAGE + 21 DCM streams, byte-identical
python3 -I mtk_compressed.py unpack  <flash.bin> <outdir>
python3 -I mtk_compressed.py repack-zimage <flash.bin> <new zimage runtime .bin> <out.bin>
python3 -I mtk_compressed.py repack-dcm    <flash.bin> <index> <new overlay runtime .bin> <out.bin>
python3 -I test_repack.py                             # identity repack == original, patched round trips
```
`lzma_mtk.py` is a bit-exact re-implementation of this LZMA variant. `decode` returns the op list (literal/match/rep), and `encode(ops)` reproduces the original range-coder bytes exactly.
`patch_ops` keeps the original parse outside the modified window, so a patch costs only its own bytes.

**Size budget.** ZIMAGE has 2 bytes of slack, and the DCM area has 3 bytes (padding is re-flowed automatically). Patch by replacing whole functions with a short veneer (`LDR R3,[PC,#4]; BX R3; .word target`) and zero-filling the rest of the body: such patches *shrink* the stream (see test_repack.py). Inserting high-entropy bytes grows it by about one byte per byte changed.
