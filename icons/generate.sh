#!/bin/sh
# Regenerate desktop icon assets from UUUFlashTool.svg.
# Requires Python 3, rsvg-convert, ImageMagick; iconutil is used on macOS.
# --macos-only only needs Python 3, rsvg-convert and iconutil.
set -eu
exec python3 "$(dirname "$0")/generate.py" "$@"
