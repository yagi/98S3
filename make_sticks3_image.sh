#!/usr/bin/env bash
# One image to write at 0x0 of an M5StickS3: the firmware and a disk volume holding the given files.
#   ./make_sticks3_image.sh BUILD_DIR OUT.bin [FILE=NAME.EXT ...]
# Needs dosfstools and mtools, and esptool on the path (ESP-IDF's export.sh). FREEDOS.HDM is mounted as FDD1 on the first run.
set -e
build=$1; out=$2; shift 2
root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
line=$(grep '^disk,' "$root/partitions_sticks3.csv" | tr -d ' ')
off=$(cut -d, -f4 <<<"$line"); size=$(cut -d, -f5 <<<"$line")
vol=$(mktemp); trap 'rm -f "$vol"' EXIT
truncate -s $((size)) "$vol"
# FAT12, 4KB clusters on erase blocks: 1 boot sector + 5 FAT + 32 root directory sectors, padded to 40.
mkfs.fat -F 12 -f 1 -s 8 -S 512 -r 512 -R 3 -n PC98DISKS "$vol" >/dev/null
for f in "$@"; do mcopy -i "$vol" "${f%%=*}" "::${f##*=}"; done
mdir -i "$vol" ::
python -m esptool --chip esp32s3 merge_bin -o "$out" --flash_mode dio --flash_freq 80m --flash_size 8MB \
  0x0 "$build/bootloader/bootloader.bin" 0x8000 "$build/partition_table/partition-table.bin" \
  0x10000 "$build/pc98s3.bin" "$off" "$vol"
