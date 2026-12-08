#!/usr/bin/env bash
# Write small patch blobs to the Ace MT6261D NOR flash and verify them.
#
# Usage: ace_flash_patch.sh [--connect] OFFSET:FILE [OFFSET:FILE ...]
#
# For every region: reads the current flash bytes into backups/ (timestamped),
# writes FILE at OFFSET, reads it back and compares. Stops at the first mismatch.
# Revert = run again with the backup files.
#
# Needs ilyakurdyukov/mediatek_flash built (MTK_DUMP, MTK_PAYLOAD). Phone: battery
# out, USB in. --connect loads the payload first (omit if it is still resident).
set -euo pipefail

MF=${MF:-$(dirname "$0")/../third_party/mediatek_flash}
MTK_DUMP=${MTK_DUMP:-$MF/mtk_dump}
MTK_PAYLOAD=${MTK_PAYLOAD:-$MF/payload/payload.bin}
BACKUPS=${BACKUPS:-$(dirname "$0")/../dump/patch-backups}

pre=()
if [[ ${1:-} == --connect ]]; then
    pre=(connect simple_da "$MTK_PAYLOAD" 0x70008000)
    shift
fi
(($#)) || { sed -n '2,11p' "$0"; exit 2; }

# A booted phone in USB "COM port" mode enumerates with the same 0e8d:0003 ID
# as BROM; only BROM leaves the product string empty. Refuse the booted phone.
for d in /sys/bus/usb/devices/*; do
    [[ $(cat "$d/idVendor" 2>/dev/null) == 0e8d && $(cat "$d/idProduct" 2>/dev/null) == 0003 ]] || continue
    if [[ -e $d/product ]]; then
        echo "phone is booted in COM-port mode ($d), not BROM: take the battery out, then replug USB" >&2
        exit 3
    fi
done

mkdir -p "$BACKUPS"
stamp=$(date +%Y%m%d-%H%M%S)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

for spec in "$@"; do
    off=${spec%%:*} file=${spec#*:}
    size=$(stat -c %s "$file")
    bak="$BACKUPS/$(printf '%06x' $((off)))-$size-$stamp.bin"
    "$MTK_DUMP" "${pre[@]}" read_flash "$off" "$size" "$bak" >"$work/log" 2>&1 \
        || { cat "$work/log"; echo "read failed at $off"; exit 1; }
    pre=()
    echo "backup  $off +$size -> $bak"
    if cmp -s "$bak" "$file"; then echo "same    $off (already written)"; continue; fi
    "$MTK_DUMP" write_flash "$off" 0 0 "$file" read_flash "$off" "$size" "$work/rb" \
        >"$work/log" 2>&1 || { cat "$work/log"; echo "write failed at $off"; exit 1; }
    cmp "$work/rb" "$file" || { echo "VERIFY FAILED at $off; restore with: $0 $off:$bak"; exit 1; }
    echo "written $off +$size verified"
done
