#!/usr/bin/env bash
# Standalone check of RGSS1/2/3 parsing + serialization against an independent Python reference.
set -e
cd "$(dirname "$0")/.."
python3 t/ref.py
g++ -std=c++17 -O1 -DHAS_SEVENZIP_SDK=0 -Icompat -Isrc t/harness.cpp \
    src/RgssContainer.cpp src/RpgCrypto.cpp src/DllMain.cpp src/ArchiveHandler.cpp -o t/h
./t/h formats
for a in "a1.rgssad 1" "a2.rgss2a 2" "a3.rgss3a 3"; do set -- $a; ./t/h t/$1 $2 t/out_$1; done
python3 - <<'PY'
import sys; sys.path.insert(0,'t')
from ref import *
exp=[(n.replace('\\','/'),d) for n,d in FILES]
for f,u in [("t/out_a1.rgssad",unpack1),("t/out_a2.rgss2a",unpack1),("t/out_a3.rgss3a",unpack3)]:
    assert u(open(f,'rb').read())==exp, f
    print(f,"round-trip OK")
PY
