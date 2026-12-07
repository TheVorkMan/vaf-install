#!/usr/bin/env bash
# Build build/vaf-install.bin (and build/vaf-install.elf with --with-elf).
#
#   ./build.sh                                     # no URL, local files only (warns)
#   ./build.sh http://192.168.1.10:8000/vaf.zip    # another archive baked in
#   ./build.sh http://192.168.1.10:8000/vaf.zip https://example.com/vaf.zip
#                                                  # ... plus a fallback URL
#   ./build.sh --with-save                         # also patch the console's save
#   ./build.sh --with-guard                        # also lock the patch against updates
#   ./build.sh --with-elf                          # also build the .elf, not just the .bin
#
# Without --with-save the payload only writes, unpacks, copies and deletes
# files; the localstorage.aes step is not in it at all.
#
# Both artifacts are built by the host gcc alone, no SDK is needed.

set -euo pipefail

cd "$(dirname "$0")"

WITH_SAVE=0
WITH_GUARD=0
WITH_ELF=0
URLS=()
for arg in "$@"; do
  case "$arg" in
    --with-save) WITH_SAVE=1 ;;
    --with-guard) WITH_GUARD=1 ;;
    --with-elf) WITH_ELF=1 ;;
    -h|--help)
      echo "usage: $0 [--with-save] [--with-guard] [--with-elf] [archive-url [fallback-url]]"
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
  echo "warning: no archive URL given -- the payload installs from the local files only" >&2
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
if [ "$WITH_GUARD" = 1 ]; then
  flags+=("WITH_GUARD=1")
fi
if [ "$WITH_ELF" = 1 ]; then
  flags+=("WITH_ELF=1")
fi

make clean >/dev/null
make ${flags[@]+"${flags[@]}"}

bin=build/vaf-install.bin
echo "==> $(pwd)/$bin ($(ls -lh "$bin" | awk '{print $5}'))"
if [ "$WITH_ELF" = 1 ]; then
  elf=build/vaf-install.elf
  echo "==> $(pwd)/$elf ($(ls -lh "$elf" | awk '{print $5}'))"
fi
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
if [ "$WITH_GUARD" = 1 ]; then
  echo "==> update guard: built in"
else
  echo "==> update guard: not built in (--with-guard to add it)"
fi
if [ "$WITH_ELF" != 1 ]; then
  echo "==> elf: not built (--with-elf to add it)"
fi
