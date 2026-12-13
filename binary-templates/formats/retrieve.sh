#!/usr/bin/env bash
wget -nH -np https://www.sweetscape.com/010editor/repository/
(mkdir templates; cd templates; wget -r -nc -nd -np -A.bt https://www.sweetscape.com/010editor/repository/templates/;cd ..)
git clone git@github.com:Nenkai/010GameTemplates.git
git clone git@github.com:Vector35/binaryninja-api.git
git clone git@github.com:Vector35/community-plugins.git
git clone git@github.com:synalysis/Grammars.git
git clone git@github.com:hhd-software/hex-editor-definition-library.git
git clone git@github.com:HexFiend/HexFiend.git
git clone git@github.com:WerWolv/ImHex-Patterns.git
git clone git@github.com:kaitai-io/kaitai_struct_formats.git
git clone git@github.com:KDE/okteta.git
git clone https://git.savannah.gnu.org/git/poke.git
git clone git@github.com:solemnwarning/rehex.git
git clone git@github.com:wireshark/wireshark.git

