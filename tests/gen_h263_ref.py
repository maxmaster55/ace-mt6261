#!/usr/bin/env python3
"""Unpack the ffmpeg reference decodes of the H.263 fixtures (tests/data/*.yuv.xz,
made by tools/make_h263_fixtures.sh) into tests/fixtures for tests/test_h263.c."""

import glob
import lzma
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "fixtures")


def main() -> None:
    os.makedirs(OUT, exist_ok=True)
    for src in sorted(glob.glob(os.path.join(HERE, "data", "*.yuv.xz"))):
        dst = os.path.join(OUT, os.path.basename(src)[:-3])
        if not os.path.exists(dst) or os.path.getmtime(dst) < os.path.getmtime(src):
            with lzma.open(src) as f, open(dst, "wb") as o:
                o.write(f.read())
    print(f"Unpacked H.263 reference decodes in {OUT}")


if __name__ == "__main__":
    main()
