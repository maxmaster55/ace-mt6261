"""LZMA1 codec matching the MT6261 MAUI ROM decoder (sub_10049840/sub_10061BCC).

MTK specifics (verified by emulating the ROM code with unicorn):
  * optional external "preset" dictionary (ZIMAGE type 3 uses the ALICE window
    0x10212000..0x1045C860 as seen at runtime, i.e. unalice's alice-py.bin);
  * the first literal uses context byte 0 (processedPos==0 && checkDicSize==0),
    NOT the last dictionary byte as liblzma's preset_dict would;
  * no end marker; decoding stops when destLen bytes are produced.

decode() returns (data, ops, bytes_consumed). encode(ops, ...) re-encodes an op
list with the identical adaptive model, so encode(decode(x).ops) == x byte-exactly.
parse() produces a (greedy) op list for arbitrary new data; patch_ops() keeps the
original parse outside a modified window, so small edits cost few bytes.
"""

LIT, MATCH, REP, SHORTREP = 0, 1, 2, 3


class _Model:
    def __init__(s, lc, lp, pb):
        s.lc, s.lp, s.pb = lc, lp, pb
        s.lit = [1024] * (0x300 << (lc + lp))
        s.isM = [1024] * 192; s.isR = [1024] * 12; s.isG0 = [1024] * 12
        s.isG1 = [1024] * 12; s.isG2 = [1024] * 12; s.isR0L = [1024] * 192
        s.pslot = [1024] * 256; s.pspec = [1024] * 115; s.align = [1024] * 16
        s.ln = [[1024] * 2, [1024] * 128, [1024] * 128, [1024] * 256]
        s.rl = [[1024] * 2, [1024] * 128, [1024] * 128, [1024] * 256]


class _RD:
    def __init__(s, b):
        s.b = b; s.p = 5; s.range = 0xFFFFFFFF; s.code = int.from_bytes(b[1:5], 'big')

    def bit(s, pr, i):
        if s.range < 0x1000000:
            s.range = (s.range << 8) & 0xFFFFFFFF; s.code = ((s.code << 8) | s.b[s.p]) & 0xFFFFFFFF; s.p += 1
        bound = (s.range >> 11) * pr[i]
        if s.code < bound:
            s.range = bound; pr[i] += (2048 - pr[i]) >> 5; return 0
        s.range -= bound; s.code -= bound; pr[i] -= pr[i] >> 5; return 1

    def direct(s, n):
        r = 0
        for _ in range(n):
            if s.range < 0x1000000:
                s.range = (s.range << 8) & 0xFFFFFFFF; s.code = ((s.code << 8) | s.b[s.p]) & 0xFFFFFFFF; s.p += 1
            s.range >>= 1
            t = 1 if s.code >= s.range else 0
            if t: s.code -= s.range
            r = (r << 1) | t
        return r


class _RE:
    def __init__(s):
        s.low = 0; s.range = 0xFFFFFFFF; s.cache = 0; s.csize = 1; s.out = bytearray()

    def _shift(s):
        if s.low < 0xFF000000 or s.low >= 1 << 32:
            carry = s.low >> 32; t = s.cache
            while True:
                s.out.append((t + carry) & 0xFF); t = 0xFF
                s.csize -= 1
                if s.csize == 0: break
            s.cache = (s.low >> 24) & 0xFF
        s.csize += 1
        s.low = (s.low & 0x00FFFFFF) << 8

    def bit(s, pr, i, b):
        bound = (s.range >> 11) * pr[i]
        if b == 0:
            s.range = bound; pr[i] += (2048 - pr[i]) >> 5
        else:
            s.low += bound; s.range -= bound; pr[i] -= pr[i] >> 5
        while s.range < 0x1000000:
            s.range = (s.range << 8) & 0xFFFFFFFF; s._shift()

    def direct(s, v, n):
        for k in range(n - 1, -1, -1):
            s.range >>= 1
            if (v >> k) & 1: s.low += s.range
            while s.range < 0x1000000:
                s.range = (s.range << 8) & 0xFFFFFFFF; s._shift()

    def flush(s):
        for _ in range(5): s._shift()
        return bytes(s.out)


# --- symbol coders shared by decoder (rc=_RD) and encoder (rc=_RE) ---
def _tree_d(rc, pr, base, nb):
    m = 1
    for _ in range(nb): m = (m << 1) | rc.bit(pr, base + m)
    return m - (1 << nb)

def _tree_e(rc, pr, base, nb, v):
    m = 1
    for k in range(nb - 1, -1, -1):
        b = (v >> k) & 1; rc.bit(pr, base + m, b); m = (m << 1) | b

def _rtree_d(rc, pr, base, nb):
    m = 1; r = 0
    for i in range(nb):
        b = rc.bit(pr, base + m); m = (m << 1) | b; r |= b << i
    return r

def _rtree_e(rc, pr, base, nb, v):
    m = 1
    for i in range(nb):
        b = (v >> i) & 1; rc.bit(pr, base + m, b); m = (m << 1) | b

def _len_d(rc, L, ps):
    if rc.bit(L[0], 0) == 0: return _tree_d(rc, L[1], ps * 8, 3)
    if rc.bit(L[0], 1) == 0: return 8 + _tree_d(rc, L[2], ps * 8, 3)
    return 16 + _tree_d(rc, L[3], 0, 8)

def _len_e(rc, L, ps, v):
    if v < 8: rc.bit(L[0], 0, 0); _tree_e(rc, L[1], ps * 8, 3, v)
    elif v < 16: rc.bit(L[0], 0, 1); rc.bit(L[0], 1, 0); _tree_e(rc, L[2], ps * 8, 3, v - 8)
    else: rc.bit(L[0], 0, 1); rc.bit(L[0], 1, 1); _tree_e(rc, L[3], 0, 8, v - 16)

def _slot_of(d):
    if d < 4: return d
    n = d.bit_length() - 1
    return (n << 1) | ((d >> (n - 1)) & 1)


def _byte_at(out, ext, dist):
    i = len(out) - dist
    if i >= 0: return out[i]
    return ext[len(ext) + i]


def decode(stream, outsize, props=0x5C, ext=b''):
    """stream starts at the first range-coder byte (after the 13-byte header)."""
    m = _Model(props % 9, (props // 9) % 5, props // 45)
    rc = _RD(stream); out = bytearray(); ops = []
    st = 0; reps = [0, 0, 0, 0]
    pbm = (1 << m.pb) - 1; lpm = (1 << m.lp) - 1
    while len(out) < outsize:
        pos = len(out); ps = pos & pbm
        if rc.bit(m.isM, (st << 4) + ps) == 0:
            prev = out[-1] if out else 0
            base = 0x300 * (((pos & lpm) << m.lc) + (prev >> (8 - m.lc)))
            s = 1
            if st >= 7:
                mb = _byte_at(out, ext, reps[0] + 1)
                while s < 0x100:
                    mbit = (mb >> 7) & 1; mb <<= 1
                    b = rc.bit(m.lit, base + 0x100 * (1 + mbit) + s); s = (s << 1) | b
                    if mbit != b: break
            while s < 0x100: s = (s << 1) | rc.bit(m.lit, base + s)
            out.append(s & 0xFF); ops.append((LIT, s & 0xFF))
            st = 0 if st < 4 else (st - 3 if st < 10 else st - 6)
            continue
        if rc.bit(m.isR, st):
            if rc.bit(m.isG0, st) == 0:
                if rc.bit(m.isR0L, (st << 4) + ps) == 0:
                    st = 9 if st < 7 else 11
                    out.append(_byte_at(out, ext, reps[0] + 1)); ops.append((SHORTREP,)); continue
                idx = 0
            else:
                if rc.bit(m.isG1, st) == 0: idx = 1
                elif rc.bit(m.isG2, st) == 0: idx = 2
                else: idx = 3
                d = reps.pop(idx); reps.insert(0, d)
            L = _len_d(rc, m.rl, ps); st = 8 if st < 7 else 11
            ops.append((REP, idx, L + 2, reps[0] + 1))
        else:
            L = _len_d(rc, m.ln, ps); st = 7 if st < 7 else 10
            slot = _tree_d(rc, m.pslot, min(L, 3) * 64, 6)
            if slot < 4: d = slot
            else:
                nd = (slot >> 1) - 1; d = (2 | (slot & 1)) << nd
                if slot < 14: d += _rtree_d(rc, m.pspec, d - slot, nd)
                else: d += rc.direct(nd - 4) << 4; d += _rtree_d(rc, m.align, 0, 4)
            reps = [d] + reps[:3]
            ops.append((MATCH, d + 1, L + 2))
        for _ in range(ops[-1][2]):
            if len(out) >= outsize: break
            out.append(_byte_at(out, ext, reps[0] + 1))
    return bytes(out), ops, rc.p


def encode(ops, props=0x5C, ext=b''):
    """Encode an op list; returns the range-coder stream (no 13-byte header)."""
    m = _Model(props % 9, (props // 9) % 5, props // 45)
    rc = _RE(); out = bytearray(); st = 0; reps = [0, 0, 0, 0]
    pbm = (1 << m.pb) - 1; lpm = (1 << m.lp) - 1
    for op in ops:
        pos = len(out); ps = pos & pbm
        if op[0] == LIT:
            rc.bit(m.isM, (st << 4) + ps, 0)
            prev = out[-1] if out else 0
            base = 0x300 * (((pos & lpm) << m.lc) + (prev >> (8 - m.lc)))
            v = op[1]; s = 1; k = 7
            if st >= 7:
                mb = _byte_at(out, ext, reps[0] + 1)
                while k >= 0:
                    mbit = (mb >> k) & 1; b = (v >> k) & 1; k -= 1
                    rc.bit(m.lit, base + 0x100 * (1 + mbit) + s, b); s = (s << 1) | b
                    if mbit != b: break
            while k >= 0:
                b = (v >> k) & 1; k -= 1; rc.bit(m.lit, base + s, b); s = (s << 1) | b
            out.append(v); st = 0 if st < 4 else (st - 3 if st < 10 else st - 6)
            continue
        rc.bit(m.isM, (st << 4) + ps, 1)
        if op[0] == SHORTREP:
            rc.bit(m.isR, st, 1); rc.bit(m.isG0, st, 0); rc.bit(m.isR0L, (st << 4) + ps, 0)
            st = 9 if st < 7 else 11; out.append(_byte_at(out, ext, reps[0] + 1)); continue
        if op[0] == REP:
            idx, L = op[1], op[2]
            rc.bit(m.isR, st, 1)
            if idx == 0:
                rc.bit(m.isG0, st, 0); rc.bit(m.isR0L, (st << 4) + ps, 1)
            else:
                rc.bit(m.isG0, st, 1)
                if idx == 1: rc.bit(m.isG1, st, 0)
                else:
                    rc.bit(m.isG1, st, 1); rc.bit(m.isG2, st, 0 if idx == 2 else 1)
                d = reps.pop(idx); reps.insert(0, d)
            _len_e(rc, m.rl, ps, L - 2); st = 8 if st < 7 else 11
        else:
            _, dist, L = op
            rc.bit(m.isR, st, 0)
            _len_e(rc, m.ln, ps, L - 2); st = 7 if st < 7 else 10
            d = dist - 1; slot = _slot_of(d)
            _tree_e(rc, m.pslot, min(L - 2, 3) * 64, 6, slot)
            if slot >= 4:
                nd = (slot >> 1) - 1; base = (2 | (slot & 1)) << nd; rem = d - base
                if slot < 14: _rtree_e(rc, m.pspec, base - slot, nd, rem)
                else: rc.direct(rem >> 4, nd - 4); _rtree_e(rc, m.align, 0, 4, rem & 15)
            reps = [d] + reps[:3]
        for _ in range(L):
            out.append(_byte_at(out, ext, reps[0] + 1))
    return rc.flush()


def parse(data, ext=b'', start_out=b'', max_chain=48, min_len=3):
    """Greedy hash-chain parse of `data` (appended after start_out, with ext before it)."""
    buf = bytes(ext) + bytes(start_out) + bytes(data)
    base = len(ext) + len(start_out)
    heads = {}
    def ins(i):
        k = buf[i:i + 3]
        heads.setdefault(k, []).append(i)
    for i in range(max(0, base - 0x400000), base - 2): ins(i)
    ops = []; i = base; n = len(buf)
    while i < n:
        best_l = 0; best_d = 0
        if i + 3 <= n:
            cands = heads.get(buf[i:i + 3], [])
            for j in reversed(cands[-max_chain:]):
                d = i - j
                if d > 0x400000: break
                l = 3
                while i + l < n and l < 273 and buf[j + l] == buf[i + l]: l += 1
                if l > best_l: best_l, best_d = l, d
                if l >= 273: break
        if best_l >= min_len:
            ops.append((MATCH, best_d, best_l))
            for k in range(best_l):
                if i + k + 3 <= n: ins(i + k)
            i += best_l
        else:
            ops.append((LIT, buf[i]))
            if i + 3 <= n: ins(i)
            i += 1
    return ops


def patch_ops(ops, ext, new_data, lo, hi):
    """Re-parse only around a modification: original ops are kept before `lo`;
    bytes in [lo,hi) become literals; after `hi` each original op is kept if it
    still reproduces new_data (REP ops are rewritten as explicit matches while the
    rep history differs from the original). Result decodes to new_data exactly."""
    res = []; out = bytearray(); reps_new = [0, 0, 0, 0]; reps_old = [0, 0, 0, 0]
    E = len(ext)
    def src(dist, k):
        i = len(out) - dist + k
        if i >= len(out): return new_data[i]
        return out[i] if i >= 0 else (ext[E + i] if E + i >= 0 else None)
    for op in ops:
        # original rep-state bookkeeping
        if op[0] == MATCH: odist = op[1]
        elif op[0] == REP: odist = op[3]
        elif op[0] == SHORTREP: odist = reps_old[0]
        else: odist = None
        L = 1 if op[0] in (LIT, SHORTREP) else op[2]
        pos = len(out)
        ok = not (pos < hi and pos + L > lo)
        if ok and odist is not None:
            for k in range(L):
                if pos + k >= len(new_data) or src(odist, k) != new_data[pos + k]: ok = False; break
        if ok and op[0] == LIT and new_data[pos] != op[1]: ok = False
        if ok:
            if op[0] in (REP, SHORTREP) and reps_new != reps_old:
                emit = (MATCH, odist, L) if L >= 2 else (LIT, new_data[pos])
            else:
                emit = op if op[0] != REP else op
            res.append(emit)
            for k in range(L): out.append(new_data[pos + k])
        else:
            for k in range(L):
                if pos + k < len(new_data):
                    res.append((LIT, new_data[pos + k])); out.append(new_data[pos + k])
            emit = None
        # update rep histories
        if op[0] == MATCH: reps_old = [op[1]] + reps_old[:3]
        elif op[0] == REP:
            i = op[1]; d = reps_old.pop(i); reps_old.insert(0, d)
        if emit is not None:
            if emit[0] == MATCH: reps_new = [emit[1]] + reps_new[:3]
            elif emit[0] == REP:
                i = emit[1]; d = reps_new.pop(i); reps_new.insert(0, d)
    while len(out) < len(new_data):
        res.append((LIT, new_data[len(out)])); out.append(new_data[len(out)])
    return res
