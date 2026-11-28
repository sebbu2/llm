#!/usr/bin/env bash
# Standalone check of RGSS1/2/3 parsing + serialization against an independent Python reference.
set -e
cd "$(dirname "$0")/.."
python3 t/ref.py
LIBS=""
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) LIBS="-loleaut32 -lole32 -luuid";; esac
g++ -std=c++17 -O1 -DHAS_SEVENZIP_SDK=0 -Icompat -Isrc t/harness.cpp \
    src/RgssContainer.cpp src/RpgCrypto.cpp src/MarshalJson.cpp src/DllMain.cpp src/ArchiveHandler.cpp -o t/h $LIBS
./t/h formats
for a in "a1.rgssad 1" "a2.rgss2a 2" "a3.rgss3a 3"; do set -- $a; ./t/h t/$1 $2 t/out_$1; done
# RGSS2 with a \2 header byte (layout assumed identical to RGSS1)
python3 -c "
b=bytearray(open('t/a2.rgss2a','rb').read()); b[7]=2; open('t/a2v2.rgss2a','wb').write(b)"
./t/h t/a2v2.rgss2a 2 t/out_a2v2.rgss2a | head -1
python3 - <<'PY'
import sys; sys.path.insert(0,'t')
from ref import *
exp=[(n.replace('\\','/'),d) for n,d in FILES]
for f,u in [("t/out_a1.rgssad",unpack1),("t/out_a2.rgss2a",unpack1),("t/out_a3.rgss3a",unpack3)]:
    assert u(open(f,'rb').read())==exp, f
    print(f,"round-trip OK")
PY

# Ruby Marshal <-> JSON (byte-exact round trips against known Marshal.dump vectors)
g++ -std=c++17 -O1 -Isrc t/mjtool.cpp src/MarshalJson.cpp -o t/mjtool
python3 t/marshal_test.py | tail -1

# Container level: JSON view in the listing + editing the JSON updates the archive
g++ -std=c++17 -O1 -DHAS_SEVENZIP_SDK=0 -Icompat -Isrc t/container_test.cpp \
    src/RgssContainer.cpp src/RpgCrypto.cpp src/MarshalJson.cpp -o t/ctest $LIBS
python3 t/container_test.py | tail -1
rm -f t/h t/h.exe t/mjtool t/mjtool.exe t/ctest t/ctest.exe t/out_* t/a?.rgss* t/a2v2.rgss2a t/c3*.rgss3a
