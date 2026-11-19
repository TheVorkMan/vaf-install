#!/usr/bin/env bash
# Build vaf-install.elf and check that elfldr can load it.
#
#   ./build.sh                                  # default download URL
#   ./build.sh https://files.catbox.moe/xxxx.zip # another archive baked in
#
# The ELF is freestanding: the host gcc is the only tool needed, plus python3
# for the ELF check.

set -euo pipefail

cd "$(dirname "$0")"

ARCHIVE_URL="${1:-}"

command -v make >/dev/null || { echo "error: make is required" >&2; exit 1; }
command -v gcc >/dev/null || { echo "error: gcc is required" >&2; exit 1; }
command -v python3 >/dev/null || { echo "error: python3 is required" >&2; exit 1; }

make clean >/dev/null
make ${ARCHIVE_URL:+ARCHIVE_URL="$ARCHIVE_URL"}
make check

echo "==> $(pwd)/vaf-install.elf ($(ls -lh vaf-install.elf | awk '{print $5}'))"
if [ -n "$ARCHIVE_URL" ]; then
  echo "==> download URL: $ARCHIVE_URL"
fi
