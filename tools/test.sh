#!/usr/bin/env bash
# Test the archive picker on the PC.
#
#   ./tools/test.sh
#
# Builds src/{archive,unzip,inflate}.c with the host compiler, then reads the
# same three entries out of a deflated and a stored archive and compares them
# with the files they were made from. A truncated archive has to be refused.
# Everything that needs a console -- the image write, the save mount, the
# download -- is not covered here.

set -euo pipefail

cd "$(dirname "$0")/.."

WORK="build/archive-test"
IN="$WORK/in"

command -v zip >/dev/null || { echo "error: zip is required" >&2; exit 1; }
command -v cc >/dev/null || { echo "error: cc is required" >&2; exit 1; }

rm -rf "$WORK"
mkdir -p "$IN"

printf 'download0.dat, but this test only needs bytes\n' > "$IN/download0.dat.zip"
printf 'localstorage, 208 bytes on the console\n' > "$IN/localstorage.aes"
printf '\x89PNG\r\n\x1a\n and the rest of an icon\n' > "$IN/icon0.png"

echo "==> building the host test"
cc -std=c99 -Wall -Wextra -O2 -Isrc -o "$WORK/test_archive" \
  tools/test_archive.c src/archive.c src/unzip.c src/inflate.c

WORK_ABS="$(cd "$WORK" && pwd)"

for method in deflate stored; do
  level=-9
  [ "$method" = stored ] && level=-0

  rm -f "$WORK_ABS/$method.zip"
  (cd "$IN" && zip -q "$level" -r "$WORK_ABS/$method.zip" .)

  echo "==> $method: $(du -h "$WORK/$method.zip" | cut -f1)"
  "$WORK/test_archive" "$WORK_ABS/$method.zip" "$IN"
done

# The decoder must not invent entries: a truncated archive is a failure.
head -c 300 "$WORK_ABS/deflate.zip" > "$WORK_ABS/broken.zip"
if "$WORK/test_archive" "$WORK_ABS/broken.zip" "$IN" >/dev/null 2>&1; then
  echo "error: a truncated archive was accepted" >&2
  exit 1
fi

echo "==> ok: both archives picked the three entries, the truncated one was refused"
