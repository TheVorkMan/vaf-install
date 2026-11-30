#!/usr/bin/env bash
# Build build/vaf-install.elf and build/vaf-install.bin.
#
#   ./build.sh                                     # no URL, local files only (warns)
#   ./build.sh http://192.168.1.10:8000/vaf.zip    # another archive baked in
#   ./build.sh http://192.168.1.10:8000/vaf.zip https://example.com/vaf.zip
#                                                  # ... plus a fallback URL
#   ./build.sh --with-save                         # also patch the console's save
#
# Without --with-save the payload only writes, unpacks, copies and deletes
# files; the localstorage.aes step is not in it at all.
#
# The ELF can be built standalone by using only the host gcc.

set -euo pipefail

cd "$(dirname "$0")"

WITH_SAVE=0
URLS=()
for arg in "$@"; do
  case "$arg" in
    --with-save) WITH_SAVE=1 ;;
    -h|--help)
      echo "usage: $0 [--with-save] [archive-url [fallback-url]]"
      exit 0
      ;;
    -*)
      echo "error: unknown argument: $arg" >&2
      exit 2
      ;;
    *) URLS+=("$arg") ;;
  esac
done

ARCHIVE_URL="${URLS[0]:-}"
ARCHIVE_URL_2="${URLS[1]:-}"

if [ -z "$ARCHIVE_URL" ]; then
  echo "warning: no archive URL given -- the ELF installs from the local files only" >&2
fi

command -v make >/dev/null || { echo "error: make is required" >&2; exit 1; }
command -v gcc >/dev/null || { echo "error: gcc is required" >&2; exit 1; }

flags=()
if [ -n "$ARCHIVE_URL" ]; then
  flags+=("ARCHIVE_URL=$ARCHIVE_URL")
fi
if [ -n "$ARCHIVE_URL_2" ]; then
  flags+=("ARCHIVE_URL_2=$ARCHIVE_URL_2")
fi
if [ "$WITH_SAVE" = 1 ]; then
  flags+=("WITH_SAVE=1")
fi

make clean >/dev/null
make ${flags[@]+"${flags[@]}"}

elf=build/vaf-install.elf
echo "==> $(pwd)/$elf ($(ls -lh "$elf" | awk '{print $5}'))"
bin=build/vaf-install.bin
echo "==> $(pwd)/$bin ($(ls -lh "$bin" | awk '{print $5}'))"
if [ -n "$ARCHIVE_URL" ]; then
  echo "==> download URL: $ARCHIVE_URL"
fi
if [ -n "$ARCHIVE_URL_2" ]; then
  echo "==> fallback URL: $ARCHIVE_URL_2"
fi
if [ "$WITH_SAVE" = 1 ]; then
  echo "==> save step: built in"
else
  echo "==> save step: not built in (--with-save to add it)"
fi
