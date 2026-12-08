#!/bin/sh
# Regenerate the H.263 test fixtures in tests/data (needs ffmpeg, e.g.
# `nix shell nixpkgs#ffmpeg -c sh tools/make_h263_fixtures.sh <sample.3gp>`).
#
#   h263_cif_sample13.3gp   13 frames (I + 11 P + I) of CIF H.263 at 15 fps,
#                           encoded from ffmpeg's synthetic testsrc2 pattern
#                           (no third-party footage); pass a phone-recorded
#                           .3gp as $1 to test against a real clip locally
#   h263_qcif_pan.3gp/.avi  synthetic panning QCIF clip (half-pel motion,
#                           GOB headers, coarse and fine quantisers), the AVI
#                           holds the same bitstream as fourcc H263
#   *.yuv.xz                ffmpeg's decode of each (yuv420p), the reference
#                           tests/test_h263.c compares against (PSNR)
set -eu
sample=${1:-}
out=$(dirname "$0")/../tests/data
ff="ffmpeg -v error -y"

if [ -n "$sample" ]; then
    $ff -i "$sample" -map 0:v -c copy -frames:v 13 -f 3gp "$out/h263_cif_sample13.3gp"
else
    $ff -f lavfi -i "testsrc2=s=352x288:rate=15" -frames:v 13 -c:v h263 -g 12 -q:v 4 \
        -an -f 3gp "$out/h263_cif_sample13.3gp"
fi
$ff -f lavfi -i "testsrc2=s=400x300:rate=15,crop=176:144:mod(t*45\,224):mod(t*20\,156)" \
    -frames:v 10 -c:v h263 -g 6 -q:v 10 -ps 200 -an -f 3gp "$out/h263_qcif_pan.3gp"
$ff -i "$out/h263_qcif_pan.3gp" -c copy -bsf:v "setts=ts=N:time_base=1/15" -time_base 1/15 \
    -f avi "$out/h263_qcif_pan.avi"
for f in h263_cif_sample13 h263_qcif_pan; do
    $ff -i "$out/$f.3gp" -f rawvideo -pix_fmt yuv420p - | xz -9 > "$out/$f.yuv.xz"
done
