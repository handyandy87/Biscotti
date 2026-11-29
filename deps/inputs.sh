#!/usr/bin/env bash
# Hashes dependency sources, patches, configuration and tool wrappers with the build switches.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top"
{
    printf 'UNWIND_TABLES=%s\nDEPS_TRIM=%s\nWEBKIT_GRANULE_PAD=%s\n' \
        "${UNWIND_TABLES:-0}" "${DEPS_TRIM:-1}" "${WEBKIT_GRANULE_PAD:-OFF}"
    printf '%s\n' fetch.sh ffmpeg-set.cmake
    find deps espresso -type f ! -path '*/test/*' ! -path '*/__pycache__/*' ! -name '.DS_Store' | LC_ALL=C sort
} | while IFS= read -r input; do
    case "$input" in
        *=*) printf '%s\n' "$input" ;;
        *) shasum -a 256 "$input" ;;
    esac
done | shasum -a 256 | cut -d ' ' -f 1
