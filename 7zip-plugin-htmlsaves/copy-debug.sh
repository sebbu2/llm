#!/usr/bin/env bash
d="${SEVENZIP_DIR:-/c/Program Files/7-Zip}/Formats"
mkdir -p "$d" && cp build-debug/saves.dll "$d/"
