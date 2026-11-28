# makefile for the Godot PCK 7-Zip plugin
# Location: CPP/7zip/Bundles/FormatPck/makefile   (build with: nmake, x64 VS prompt)
#
# This is modeled on the makefiles of the other bundles (e.g. Format7zF).
# If the linker reports an unresolved symbol, add the matching .obj to the lists
# below, exactly as the Format7zF makefile does for that symbol.

PROG = Pck.dll
DEF_FILE = ../../Archive/Archive2.def

CURRENT_OBJS = \
  $O\ArchiveExports.obj \
  $O\DllExports2.obj \

COMMON_OBJS = \
  $O\CRC.obj \
  $O\IntToString.obj \
  $O\MyString.obj \
  $O\MyVector.obj \
  $O\NewHandler.obj \
  $O\StringConvert.obj \
  $O\StringToInt.obj \
  $O\UTFConvert.obj \
  $O\Wildcard.obj \

WIN_OBJS = \
  $O\PropVariant.obj \

7ZIP_COMMON_OBJS = \
  $O\CWrappers.obj \
  $O\LimitedStreams.obj \
  $O\ProgressUtils.obj \
  $O\StreamUtils.obj \

AR_COMMON_OBJS = \
  $O\ItemNameUtils.obj \

COMPRESS_OBJS = \
  $O\CopyCoder.obj \

PCK_OBJS = \
  $O\PckHandler.obj \

C_OBJS = \
  $O\Alloc.obj \
  $O\CpuArch.obj \

!include "../../Crc.mak"

OBJS = \
  $O\StdAfx.obj \
  $(CURRENT_OBJS) \
  $(COMMON_OBJS) \
  $(WIN_OBJS) \
  $(7ZIP_COMMON_OBJS) \
  $(AR_COMMON_OBJS) \
  $(COMPRESS_OBJS) \
  $(PCK_OBJS) \
  $(C_OBJS) \
  $(CRC_OBJS) \
  $O\resource.res

!include "../../../Build.mak"

$(CURRENT_OBJS): ../../Archive/$(*B).cpp
	$(COMPL)
$(COMMON_OBJS): ../../../Common/$(*B).cpp
	$(COMPL)
$(WIN_OBJS): ../../../Windows/$(*B).cpp
	$(COMPL)
$(7ZIP_COMMON_OBJS): ../../Common/$(*B).cpp
	$(COMPL)
$(AR_COMMON_OBJS): ../../Archive/Common/$(*B).cpp
	$(COMPL)
$(COMPRESS_OBJS): ../../Compress/$(*B).cpp
	$(COMPL)
$(PCK_OBJS): ../../Archive/Pck/$(*B).cpp
	$(COMPL)
$(C_OBJS): ../../../../C/$(*B).c
	$(COMPL_O2)
!include "../../Crc.mak"
