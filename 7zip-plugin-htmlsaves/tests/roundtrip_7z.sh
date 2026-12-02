#!/usr/bin/env bash
# End-to-end test through the real 7-Zip binary with the plugin installed.
# Requires: 7z (or SEVENZIP=path) with the plugin installed, and the savetool binary (SAVETOOL=path; built by CMake).
# Core-level equivalent (runs without 7-Zip): `make test`.
set -euo pipefail
Z=${SEVENZIP:-7z}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cd "$T"

for container in zip jsonmap; do
 for enc in lz plain gzip; do
  echo "== $container / $enc"
  "${SAVETOOL:-$ROOT/build/savetool}" make-bundle b.savesbundle $container $enc \
      slot0='{"hp":10}' slot1='{"hp":20,"name":"Zoë"}' autosave='{"hp":30}'
  cp b.savesbundle orig.savesbundle

  # both views are listed
  "$Z" l b.savesbundle | grep -q 'slot0.save'
  "$Z" l b.savesbundle | grep -q 'slot0.json'

  # json view is the decoded content
  "$Z" e -so b.savesbundle slot1.json | grep -q 'Zoë'

  # extract ONE .save, delete it from the archive, add it back
  "$Z" e -y b.savesbundle slot0.save
  "$Z" d b.savesbundle slot0.save slot0.json     # remove both views => entry really gone
  ! "$Z" l b.savesbundle | grep -q slot0
  cmp -s b.savesbundle orig.savesbundle && { echo "archive should differ after delete"; exit 1; }
  "$Z" a b.savesbundle slot0.save

  cmp b.savesbundle orig.savesbundle            # <-- byte-identical
  rm -f slot0.save
 done
done
echo "ALL OK"
