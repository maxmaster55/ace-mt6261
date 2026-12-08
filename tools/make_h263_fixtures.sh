#!/bin/sh
# Regenerate the H.263 test fixtures in tests/data (needs ffmpeg, e.g.
# `nix shell nixpkgs#ffmpeg -c sh tools/make_h263_fixtures.sh <sample.3gp>`).
#
#   h263_cif_sample13.3gp   first 13 video frames (I + 11 P + I) of a real
#                           3GP clip (CIF, 15 fps, ~320 kbit/s), stream copied
#   h263_qcif_pan.3gp/.avi  synthetic panning QCIF clip (half-pel motion,
#                           GOB headers, coarse and fine quantisers), the AVI
#                           holds the same bitstream as fourcc H263
#   *.yuv.xz                ffmpeg's decode of each (yuv420p), the reference
#                           tests/test_h263.c compares against (PSNR)
set -eu
sample=${1:?usage: $0 sample.3gp}
out=$(dirname "$0")/../tests/data
ff="ffmpeg -v error -y"

$ff -i "$sample" -map 0:v -c copy -frames:v 13 -f 3gp "$out/h263_cif_sample13.3gp"
$ff -f lavfi -i "testsrc2=s=400x300:rate=15,crop=176:144:mod(t*45\,224):mod(t*20\,156)" \
    -frames:v 10 -c:v h263 -g 6 -q:v 10 -ps 200 -an -f 3gp "$out/h263_qcif_pan.3gp"
$ff -i "$out/h263_qcif_pan.3gp" -c copy -bsf:v "setts=ts=N:time_base=1/15" -time_base 1/15 \
    -f avi "$out/h263_qcif_pan.avi"
for f in h263_cif_sample13 h263_qcif_pan; do
    $ff -i "$out/$f.3gp" -f rawvideo -pix_fmt yuv420p - | xz -9 > "$out/$f.yuv.xz"
done
