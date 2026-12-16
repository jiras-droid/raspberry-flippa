#!/usr/bin/env bash
set -euo pipefail
IN=$1 OUT=$2 DATA_DIR=$3 REC_DIR=$4 REC_MB=$5 DATA_MB=$6
ALIGN=8192

cp --sparse=always "$IN" "$OUT"
read -r P2_START P2_SIZE < <(sfdisk -d "$OUT" | awk -F'[=,]' '/start=/{s=$2; z=$4} END{gsub(/ /,"",s); gsub(/ /,"",z); print s, z}')
END=$((P2_START + P2_SIZE))
S3=$(( (END + ALIGN - 1) / ALIGN * ALIGN ))
N3=$((REC_MB * 2048))
S4=$((S3 + N3))
N4=$((DATA_MB * 2048))
truncate -s $(( (S4 + N4) * 512 )) "$OUT"
printf 'start=%d, size=%d, type=83\nstart=%d, size=%d, type=83\n' "$S3" "$N3" "$S4" "$N4" \
  | sfdisk --append --no-reread --no-tell-kernel -q "$OUT"

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mke2fs -q -F -t ext4 -L recovery -d "$REC_DIR"  "$TMP/rec.ext4"  "${REC_MB}M"
mke2fs -q -F -t ext4 -L data     -d "$DATA_DIR" "$TMP/data.ext4" "${DATA_MB}M"
dd if="$TMP/rec.ext4"  of="$OUT" bs=512 seek="$S3" conv=notrunc,sparse status=none
dd if="$TMP/data.ext4" of="$OUT" bs=512 seek="$S4" conv=notrunc,sparse status=none
sfdisk -l "$OUT"
echo "finalized: $OUT"
