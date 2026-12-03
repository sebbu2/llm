#!/usr/bin/env bash
# Install into the folder 7-Zip scans for format plugins.
#   Windows: <7-Zip>/Formats   (override with SEVENZIP_DIR)
#   Linux:   SEVENZIP_PLUGIN_DIR=<dir> ./copy.sh   (e.g. p7zip's lib dir, Formats/ or Codecs/)
if [ -f build/saves.dll ]; then
  d="${SEVENZIP_DIR:-/c/Program Files/7-Zip}/Formats"; f=build/saves.dll
else
  d="${SEVENZIP_PLUGIN_DIR:?set SEVENZIP_PLUGIN_DIR}"; f=build/saves.so
fi
mkdir -p "$d" && cp "$f" "$d/" && echo "installed $f -> $d"
