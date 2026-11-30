#!/usr/bin/env bash
# Standalone checks of RGSS1/2/3 archives, Ruby Marshal <-> JSON, and container edits.
set -e
cd "$(dirname "$0")/.."
LIBS=""
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) LIBS="-loleaut32 -lole32 -luuid";; esac
CXX="g++ -std=c++17 -O1 -DHAS_SEVENZIP_SDK=0 -Icompat -Isrc"
SRC="src/RgssContainer.cpp src/RpgCrypto.cpp src/MarshalJson.cpp src/LzString.cpp src/SaveCodec.cpp src/SaveHandler.cpp"

python3 t/ref.py
$CXX t/harness.cpp $SRC src/DllMain.cpp src/ArchiveHandler.cpp -o t/h $LIBS
./t/h formats
for a in "a1.rgssad 1" "a2.rgss2a 2" "a3.rgss3a 3"; do set -- $a; ./t/h t/$1 $2 t/out_$1; done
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
$CXX t/mjtool.cpp src/MarshalJson.cpp src/RpgCrypto.cpp -o t/mjtool
python3 t/marshal_test.py | tail -1
python3 t/scripts_test.py

# zlib deflate/inflate (output validated with Python zlib)
$CXX t/zlib_test.cpp src/RpgCrypto.cpp src/MarshalJson.cpp -o t/zlib_test $LIBS
python3 t/zlib_test.py | tail -1

# Container level: JSON siblings, edits, errors, deletions, Scripts
$CXX t/container_test.cpp $SRC -o t/ctest $LIBS
python3 t/container_test.py | tail -1
# Save files (.rpgsave / .rmmzsave / .rxdata .rvdata .rvdata2).
# These tests use node to run a literal JavaScript transcription of lz-string as an independent reference.
if command -v node >/dev/null 2>&1; then
    $CXX t/lztool.cpp src/LzString.cpp -o t/lztool
    python3 t/lz_test.py
    $CXX t/savetool.cpp src/SaveCodec.cpp src/LzString.cpp src/MarshalJson.cpp src/RpgCrypto.cpp -o t/savetool
    python3 t/save_test.py | tail -1
    $CXX t/handler_test.cpp $SRC src/ArchiveHandler.cpp src/DllMain.cpp -o t/handler_test $LIBS
    python3 t/handler_test.py | tail -1
else
    echo "node not found: skipping the save-file tests (they need node as a reference implementation)"
fi

rm -f t/lztool t/lztool.exe t/savetool t/savetool.exe t/handler_test t/handler_test.exe t/zlib_test t/zlib_test.exe t/h t/h.exe t/mjtool t/mjtool.exe t/ctest t/ctest.exe t/out_* t/a?.rgss* t/a2v2.rgss2a t/c3*.rgss3a t/mjtool_user*
