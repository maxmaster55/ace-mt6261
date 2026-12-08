# Fuzz and stress harnesses

Standalone drivers from the player review, built against `src/` with ASan+UBSan:

```bash
SRCS=$(sed -n '/^CORE_SRCS/,/^$/p' Makefile | tr -d '\\' | sed 's/CORE_SRCS :=//')
gcc -std=c11 -O1 -g -fsanitize=address,undefined -fwrapv -Isrc -Isrc/vendor/tjpgd \
    tests/fuzz/fuzz.c $SRCS -o tests/fuzz/fuzz
cd tests/fuzz && ASAN_OPTIONS=detect_leaks=0 python3 mut.py SEED ITERATIONS
```

| file | drives |
| --- | --- |
| `fuzz.c` / `fuzzp.c` | MP4/AVI open, index walk and frame reads (`fuzzp`: production table sizes) |
| `mut.py` | header-biased mutator over `tests/fixtures` and `tests/data`; saves `bad_N.bin` per new crash signature |
| `blit.c` | zoom/rotate blit on extreme sizes |
| `sf.c` | SRT parser and resume store |
| `jf.c` | JPEG decode of corrupt frames |
| `st.c` | stts/stsc table limits |
| `wrap.mp4` | box-size wrap repro (must be refused, not hang) |

Run with `detect_leaks=0`: the drivers keep their input buffers. `-fwrapv` silences
UBSan's signed-overflow reports inside the vendored TJpgDec on corrupt JPEGs (no memory errors).
