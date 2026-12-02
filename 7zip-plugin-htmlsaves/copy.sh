#!/usr/bin/env bash
# Install into 7-Zip's Formats folder.  SEVENZIP_DIR overrides the default install location.
d="${SEVENZIP_DIR:-/c/Program Files/7-Zip}/Formats"
mkdir -p "$d" && cp build/saves.dll "$d/"
