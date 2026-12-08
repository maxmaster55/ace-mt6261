#!/usr/bin/env python3
"""Unpack / byte-exact repack of the compressed regions of the Ace MT6261D flash.

  python3 -I mtk_compressed.py unpack <flash.bin> <outdir>
  python3 -I mtk_compressed.py verify <flash.bin>            # unpack + repack unmodified, compare bytes
  python3 -I mtk_compressed.py repack-zimage <flash.bin> <new_zimage_runtime.bin> <out_flash.bin>
  python3 -I mtk_compressed.py repack-dcm <flash.bin> <index> <new_dcm_runtime.bin> <out_flash.bin>

Needs alice-py.bin (unalice output WITH BL/BLX untranslation) next to this dir's parent:
it is the preset LZMA dictionary of ZIMAGE (ROM sub_100103EC case 3 -> sub_100494FE).
Container layout: see manifest.json written by `unpack`.
"""
import os, sys, struct, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lzma_mtk as Z
from bcj import bcj_decode, bcj_encode

HERE = os.path.dirname(os.path.abspath(__file__))
ALICE = os.path.join(HERE, '..', 'alice-py.bin')
FLASH_BASE = 0x10000000
ZIMG_DESC = 0x119a9c          # VIVA -> ZIMAGE descriptor (pointer at flash 0x119a8c)
ZIMG_DEST = 0xF0310000        # sub_1000DCE8 passes 0xF0310000 as dest base
DCM_BASE = 0x17b200           # "DCMGBODY" (VIVA pointer at flash 0x119a94)
DCM_TABLE = 0x17b288          # u32 count, then count * 20-byte entries


def zimage_layout(f):
    cnt = struct.unpack_from('<I', f, ZIMG_DESC)[0]
    ents = []
    for i in range(cnt):
        typ, off, csz13, dst, usz = struct.unpack_from('<5I', f, ZIMG_DESC + 4 + 20 * i)
        p = ZIMG_DESC + off
        ents.append(dict(type=typ, data_off=off, flash_off=p, comp_len_incl_hdr=csz13,
                         dest=ZIMG_DEST + dst, usize=usz, props=f[p], dict_size=struct.unpack_from('<I', f, p + 1)[0],
                         hdr_usize=struct.unpack_from('<Q', f, p + 5)[0]))
    return cnt, ents


def dcm_layout(f):
    cnt = struct.unpack_from('<I', f, DCM_TABLE)[0]
    ents = []
    for i in range(cnt):
        o = DCM_TABLE + 4 + 20 * i
        tag = f[o:o + 4]; addr, us, cs, off = struct.unpack_from('<4I', f, o + 4)
        p = DCM_BASE + off
        one, us2, cs2 = struct.unpack_from('<3I', f, p)
        ents.append(dict(index=i, tag=tag.hex(), exec_addr=addr, usize=us, comp_len_incl_hdr=cs,
                         blob_off=off, flash_off=p, blob_hdr=[one, us2, cs2], lzma_hdr_off=p + 12))
    return cnt, ents


def unpack(f, outdir=None):
    alice = open(ALICE, 'rb').read()
    res = {}
    cnt, zents = zimage_layout(f)
    zimgs = []
    for e in zents:
        assert e['type'] == 3, 'only type 3 (preset dict + BCJ) seen in this firmware'
        p = e['flash_off'] + 13
        raw, ops, used = Z.decode(f[p:p + e['comp_len_incl_hdr'] - 13], e['usize'], e['props'], alice)
        zimgs.append((e, raw, ops))
    dimgs = []
    dcnt, dents = dcm_layout(f)
    for e in dents:
        p = e['lzma_hdr_off'] + 13
        raw, ops, used = Z.decode(f[p:p + e['comp_len_incl_hdr'] - 13], e['usize'], f[e['lzma_hdr_off']])
        dimgs.append((e, raw, ops))
    if outdir:
        os.makedirs(outdir, exist_ok=True)
        def w(name, data):
            path = os.path.join(outdir, name)
            if os.path.exists(path): raise SystemExit('refusing to overwrite ' + path)
            open(path, 'wb').write(data)
        for e, raw, _ in zimgs:
            w('zimage_0x%08X.bin' % e['dest'], bcj_decode(raw))
            w('zimage_0x%08X_preBCJ.bin' % e['dest'], raw)
        for e, raw, _ in dimgs:
            w('dcm_%02d_%s_0x%08X.bin' % (e['index'], e['tag'], e['exec_addr']), bcj_decode(raw))
            w('dcm_%02d_%s_0x%08X_preBCJ.bin' % (e['index'], e['tag'], e['exec_addr']), raw)
        man = dict(
            zimage=dict(descriptor_flash_off=ZIMG_DESC, count=cnt, entries=zents,
                        notes='entry: u32 type,u32 data_off(from descriptor),u32 comp_len(13-byte LZMA hdr + stream),'
                              'u32 dest_off(added to 0xF0310000),u32 usize. type3 = LZMA lc2/lp0/pb2 with preset dictionary '
                              '= runtime ALICE window 0x10212000..0x1045C860 (alice-py.bin), first literal context 0, '
                              'then ARM-Thumb BL BCJ (sub_10048998) on output.'),
            dcmgbody=dict(base_flash_off=DCM_BASE, table_flash_off=DCM_TABLE, count=dcnt, entries=dents,
                          notes='table entry (20B): tag[4] (id,1,pool,id-1), u32 exec_addr, u32 usize, u32 comp_len '
                                '(13-byte LZMA hdr + stream), u32 blob_off (from 0x17b200). blob: u32 1,u32 usize,'
                                'u32 comp_len, LZMA hdr(13), stream; blobs 4-byte aligned. Plain LZMA (no dict) then BCJ. '
                                'Decoded blob starts with 0x2C-byte "DCM_COMPRESS_CANDIDATE_HDR_V01" header.'),
            alice=dict(flash_off=0x1aa300, window=[0x10212000, 0x1045C860], unpacked='alice-py.bin'),
            gfh='MMM FILE_INFO at flash 0x119a50: load 0x10119a50 len 0x267ea8 sig_len 0 -> no hash/signature over this area.')
        w('manifest.json', json.dumps(man, indent=1, default=lambda x: x).encode())
    return zimgs, dimgs


def verify(f):
    alice = open(ALICE, 'rb').read()
    zimgs, dimgs = unpack(f)
    ok = True
    for e, raw, ops in zimgs:
        p = e['flash_off'] + 13; orig = f[p:p + e['comp_len_incl_hdr'] - 13]
        enc = Z.encode(ops, e['props'], alice)
        print('ZIMAGE  re-encode %s (%#x bytes)' % ('IDENTICAL' if enc == orig else 'DIFFERS', len(enc))); ok &= enc == orig
    for e, raw, ops in dimgs:
        p = e['lzma_hdr_off'] + 13; orig = f[p:p + e['comp_len_incl_hdr'] - 13]
        enc = Z.encode(ops, f[e['lzma_hdr_off']])
        ok &= enc == orig
    print('DCM %d blobs re-encode %s' % (len(dimgs), 'IDENTICAL' if ok else 'DIFF'))
    return ok


def repack_zimage(f, new_runtime):
    """Minimal-delta repack: keeps the original LZMA parse outside changed ranges."""
    alice = open(ALICE, 'rb').read()
    (e, raw, ops), = unpack(f)[0]
    new_raw = bcj_encode(new_runtime)
    assert len(new_raw) == e['usize'], 'size change not supported by this helper'
    diff = [i for i in range(len(raw)) if raw[i] != new_raw[i]]
    if not diff: lo = hi = 0
    else: lo, hi = diff[0], diff[-1] + 1
    nops = Z.patch_ops(ops, alice, new_raw, lo, hi)
    stream = Z.encode(nops, e['props'], alice)
    chk, _, _ = Z.decode(stream + b'\0' * 8, len(new_raw), e['props'], alice)
    assert chk == new_raw
    room = 0x17b200 - (e['flash_off'] + 13)   # DCMGBODY follows
    if len(stream) > room: raise SystemExit('does not fit: %#x > %#x' % (len(stream), room))
    out = bytearray(f)
    p = e['flash_off']
    out[p + 13:p + 13 + len(stream)] = stream
    for i in range(p + 13 + len(stream), 0x17b200): out[i] = 0x00   # original pad is 00
    struct.pack_into('<I', out, ZIMG_DESC + 4 + 8, len(stream) + 13)   # comp_len of entry 0
    return bytes(out)


def repack_dcm(f, index, new_runtime):
    """Minimal-delta repack of DCM overlay `index` (same usize).
    Blobs are re-laid out back to back (4-byte aligned, 00 padding, table offsets updated), so growth
    can use the pooled slack of the whole DCM area (~40 bytes in stock firmware) up to ALICE_2 at 0x1aa300.
    Tip: when replacing a function with a short veneer, zero-fill the rest of its body; the stream shrinks."""
    _, dimgs = unpack(f)
    e, raw, ops = dimgs[index]
    new_raw = bcj_encode(new_runtime)
    assert len(new_raw) == e['usize'], 'size change not supported by this helper'
    diff = [i for i in range(len(raw)) if raw[i] != new_raw[i]]
    lo, hi = (diff[0], diff[-1] + 1) if diff else (0, 0)
    props = f[e['lzma_hdr_off']]
    stream = Z.encode(Z.patch_ops(ops, b'', new_raw, lo, hi), props)
    chk, _, _ = Z.decode(stream + b'\0' * 8, len(new_raw), props)
    assert chk == new_raw
    # collect blobs (header 12 + LZMA hdr 13 + stream) in their original flash order
    blobs = {}
    for x, _, _ in dimgs:
        p = x['flash_off']; blob = bytearray(f[p:p + 12 + x['comp_len_incl_hdr']])
        if x['index'] == index:
            blob = bytearray(blob[:25]) + stream
            struct.pack_into('<I', blob, 8, len(stream) + 13)
        blobs[x['index']] = blob
    order = sorted(blobs, key=lambda k: dimgs[k][0]['flash_off'])
    out = bytearray(f)
    cur = dimgs[order[0]][0]['flash_off']
    for k in order:
        blob = blobs[k]
        if cur + len(blob) > 0x1aa300: raise SystemExit('DCM area overflow by %#x bytes' % (cur + len(blob) - 0x1aa300))
        out[cur:cur + len(blob)] = blob
        o = DCM_TABLE + 4 + 20 * k
        struct.pack_into('<I', out, o + 12, len(blob) - 12)          # comp_len
        struct.pack_into('<I', out, o + 16, cur - DCM_BASE)          # blob_off
        cur += len(blob)
        pad = (-cur) % 4
        out[cur:cur + pad] = b'\0' * pad; cur += pad
    out[cur:0x1aa300] = b'\0' * (0x1aa300 - cur)
    return bytes(out)


def dimgs_entries(f):
    return dcm_layout(f)[1]


if __name__ == '__main__':
    cmd = sys.argv[1]; f = open(sys.argv[2], 'rb').read()
    if cmd == 'unpack': unpack(f, sys.argv[3])
    elif cmd == 'verify': sys.exit(0 if verify(f) else 1)
    elif cmd == 'repack-zimage':
        open(sys.argv[4], 'wb').write(repack_zimage(f, open(sys.argv[3], 'rb').read()))
    elif cmd == 'repack-dcm':
        open(sys.argv[5], 'wb').write(repack_dcm(f, int(sys.argv[3]), open(sys.argv[4], 'rb').read()))
    else: raise SystemExit(__doc__)
