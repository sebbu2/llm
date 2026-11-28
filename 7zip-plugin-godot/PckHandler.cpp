// PckHandler.cpp -- Godot PCK (read-only) format handler for 7-Zip
//
// Target: 7-Zip source 23.01 / 24.x (uses the Z7_* macros).
// Location in the 7-Zip tree: CPP/7zip/Archive/Pck/PckHandler.cpp
//
// PCK layout (little endian):
//   u32 "GDPC" | u32 pack_version | u32 ver_major | u32 ver_minor | u32 ver_patch
//   [pack_version >= 2]  u32 pack_flags | u64 file_base
//   16 x u32 reserved
//   u32 file_count
//   file_count x { u32 len | char path[len] (NUL padded) | u64 offset | u64 size |
//                  u8 md5[16] | [pack_version >= 2] u32 file_flags }
//   file data at (file_base + offset)

#include "StdAfx.h"

#include "../../../../C/CpuArch.h"

#include "../../../Common/ComTry.h"
#include "../../../Common/IntToString.h"
#include "../../../Common/MyCom.h"
#include "../../../Common/UTFConvert.h"

#include "../../../Windows/PropVariant.h"

#include "../../Common/LimitedStreams.h"
#include "../../Common/ProgressUtils.h"
#include "../../Common/RegisterArc.h"
#include "../../Common/StreamUtils.h"

#include "../../Compress/CopyCoder.h"

#include "../Common/ItemNameUtils.h"

#include "../IArchive.h"

namespace NArchive {
namespace NPck {

static const UInt32 kMagic = 0x43504447; // "GDPC"
static const UInt32 kMaxVersion = 3;

static const UInt32 kDirEncrypted = 1;   // pack_flags
static const UInt32 kFileEncrypted = 1;  // file_flags
static const UInt32 kFileRemoval = 2;    // file_flags (patch pack: file removed)

static const Byte kProps[] =
{
  kpidPath,
  kpidSize,
  kpidPackSize
};

struct CItem
{
  UString Name;
  UInt64 Offset;
  UInt64 Size;
  UInt32 Flags;
};

// Small buffered sequential reader (the directory contains many tiny fields).
class CReader
{
  IInStream *_stream;
  Byte _buf[1 << 16];
  size_t _pos;
  size_t _len;
public:
  void Init(IInStream *stream) { _stream = stream; _pos = 0; _len = 0; }

  HRESULT Read(void *data, size_t size)
  {
    Byte *p = (Byte *)data;
    while (size != 0)
    {
      if (_pos == _len)
      {
        size_t n = sizeof(_buf);
        RINOK(ReadStream(_stream, _buf, &n))
        if (n == 0)
          return S_FALSE;
        _pos = 0;
        _len = n;
      }
      size_t cur = _len - _pos;
      if (cur > size)
        cur = size;
      memcpy(p, _buf + _pos, cur);
      _pos += cur;
      p += cur;
      size -= cur;
    }
    return S_OK;
  }

  HRESULT Read32(UInt32 &v)
  {
    Byte b[4];
    RINOK(Read(b, 4))
    v = GetUi32(b);
    return S_OK;
  }

  HRESULT Read64(UInt64 &v)
  {
    Byte b[8];
    RINOK(Read(b, 8))
    v = GetUi64(b);
    return S_OK;
  }
};

Z7_CLASS_IMP_CHandler_IInArchive_0
  CObjectVector<CItem> _items;
  CMyComPtr<IInStream> _stream;
  UInt32 _packVersion;
  UInt32 _verMajor;
  UInt32 _verMinor;
  UInt32 _verPatch;
  UInt64 _phySize;
};

IMP_IInArchive_Props
IMP_IInArchive_ArcProps_NO_Table

Z7_COM7F_IMF(CHandler::Open(IInStream *stream, const UInt64 * /* maxCheckStartPosition */, IArchiveOpenCallback * /* callback */))
{
  COM_TRY_BEGIN
  Close();

  UInt64 fileSize = 0;
  RINOK(stream->Seek(0, STREAM_SEEK_END, &fileSize))
  RINOK(stream->Seek(0, STREAM_SEEK_SET, NULL))

  CReader r;
  r.Init(stream);

  UInt32 magic = 0;
  RINOK(r.Read32(magic))
  if (magic != kMagic)
    return S_FALSE;

  RINOK(r.Read32(_packVersion))
  if (_packVersion < 1 || _packVersion > kMaxVersion)
    return S_FALSE;
  RINOK(r.Read32(_verMajor))
  RINOK(r.Read32(_verMinor))
  RINOK(r.Read32(_verPatch))

  UInt32 packFlags = 0;
  UInt64 fileBase = 0;
  if (_packVersion >= 2)
  {
    RINOK(r.Read32(packFlags))
    RINOK(r.Read64(fileBase))
    if (packFlags & kDirEncrypted)
      return S_FALSE; // encrypted directory: unsupported
    // PACK_REL_FILEBASE: the base is relative to the pack start, which is 0 here.
  }

  for (unsigned i = 0; i < 16; i++)
  {
    UInt32 reserved;
    RINOK(r.Read32(reserved))
  }

  UInt32 numFiles = 0;
  RINOK(r.Read32(numFiles))
  if (numFiles > (1u << 24))
    return S_FALSE;

  for (UInt32 i = 0; i < numFiles; i++)
  {
    UInt32 len = 0;
    RINOK(r.Read32(len))
    if (len == 0 || len > (1u << 16))
      return S_FALSE;

    CByteBuffer buf(len);
    RINOK(r.Read(buf, len))
    size_t n = 0;
    while (n < len && buf[n] != 0)
      n++;

    AString utf8;
    utf8.SetFrom((const char *)(const Byte *)buf, (unsigned)n);
    UString name;
    if (!ConvertUTF8ToUnicode(utf8, name))
      return S_FALSE;

    UInt64 offset = 0, size = 0;
    RINOK(r.Read64(offset))
    RINOK(r.Read64(size))
    Byte md5[16];
    RINOK(r.Read(md5, 16))
    UInt32 fileFlags = 0;
    if (_packVersion >= 2)
    {
      RINOK(r.Read32(fileFlags))
    }

    if (fileFlags & kFileRemoval)
      continue;

    // Normalize the path: res://a/b.png -> a/b.png
    name.Replace(L'\\', L'/');
    if (name.IsPrefixedBy_Ascii_NoCase("res://"))
      name.DeleteFrontal(6);
    else if (name.IsPrefixedBy_Ascii_NoCase("user://"))
      name.DeleteFrontal(7);
    while (!name.IsEmpty() && name[0] == L'/')
      name.DeleteFrontal(1);
    if (name.IsEmpty())
      continue;

    offset += fileBase;
    if (offset > fileSize || size > fileSize - offset)
      return S_FALSE;

    CItem &item = _items.AddNew();
    item.Name = name;
    item.Offset = offset;
    item.Size = size;
    item.Flags = fileFlags;
  }

  _phySize = fileSize;
  _stream = stream;
  return S_OK;
  COM_TRY_END
}

Z7_COM7F_IMF(CHandler::Close())
{
  _phySize = 0;
  _packVersion = _verMajor = _verMinor = _verPatch = 0;
  _items.Clear();
  _stream.Release();
  return S_OK;
}

Z7_COM7F_IMF(CHandler::GetNumberOfItems(UInt32 *numItems))
{
  *numItems = _items.Size();
  return S_OK;
}

Z7_COM7F_IMF(CHandler::GetArchiveProperty(PROPID propID, PROPVARIANT *value))
{
  NWindows::NCOM::CPropVariant prop;
  switch (propID)
  {
    case kpidPhySize:
      prop = _phySize;
      break;
    case kpidComment:
    {
      char s[128];
      char *p = s;
      const char *t = "Godot PCK v";
      while (*t) *p++ = *t++;
      p += 0;
      ConvertUInt32ToString(_packVersion, p);
      while (*p) p++;
      t = " (engine ";
      while (*t) *p++ = *t++;
      ConvertUInt32ToString(_verMajor, p);
      while (*p) p++;
      *p++ = '.';
      ConvertUInt32ToString(_verMinor, p);
      while (*p) p++;
      *p++ = '.';
      ConvertUInt32ToString(_verPatch, p);
      while (*p) p++;
      *p++ = ')';
      *p = 0;
      prop = s;
      break;
    }
    default:
      break;
  }
  prop.Detach(value);
  return S_OK;
}

Z7_COM7F_IMF(CHandler::GetProperty(UInt32 index, PROPID propID, PROPVARIANT *value))
{
  COM_TRY_BEGIN
  NWindows::NCOM::CPropVariant prop;
  const CItem &item = _items[index];
  switch (propID)
  {
    case kpidPath:
      prop = NItemName::GetOsPath(item.Name);
      break;
    case kpidIsDir:
      prop = false;
      break;
    case kpidSize:
    case kpidPackSize:
      prop = item.Size;
      break;
    default:
      break;
  }
  prop.Detach(value);
  return S_OK;
  COM_TRY_END
}

Z7_COM7F_IMF(CHandler::Extract(const UInt32 *indices, UInt32 numItems,
    Int32 testMode, IArchiveExtractCallback *extractCallback))
{
  COM_TRY_BEGIN
  const bool allFilesMode = (numItems == (UInt32)(Int32)-1);
  if (allFilesMode)
    numItems = _items.Size();
  if (numItems == 0)
    return S_OK;

  UInt64 totalSize = 0;
  for (UInt32 i = 0; i < numItems; i++)
    totalSize += _items[allFilesMode ? i : indices[i]].Size;
  RINOK(extractCallback->SetTotal(totalSize))

  UInt64 currentTotalSize = 0;

  NCompress::CCopyCoder *copyCoderSpec = new NCompress::CCopyCoder;
  CMyComPtr<ICompressCoder> copyCoder = copyCoderSpec;

  CLocalProgress *lps = new CLocalProgress;
  CMyComPtr<ICompressProgressInfo> progress = lps;
  lps->Init(extractCallback, false);

  CLimitedSequentialInStream *inStreamSpec = new CLimitedSequentialInStream;
  CMyComPtr<ISequentialInStream> inStream(inStreamSpec);
  inStreamSpec->SetStream(_stream);

  for (UInt32 i = 0; i < numItems; i++)
  {
    lps->InSize = lps->OutSize = currentTotalSize;
    RINOK(lps->SetCur())

    CMyComPtr<ISequentialOutStream> realOutStream;
    const Int32 askMode = testMode ?
        NExtract::NAskMode::kTest :
        NExtract::NAskMode::kExtract;
    const UInt32 index = allFilesMode ? i : indices[i];
    const CItem &item = _items[index];

    RINOK(extractCallback->GetStream(index, &realOutStream, askMode))
    currentTotalSize += item.Size;

    if (!testMode && !realOutStream)
      continue;

    RINOK(extractCallback->PrepareOperation(askMode))

    Int32 opRes;
    if (item.Flags & kFileEncrypted)
    {
      opRes = NExtract::NOperationResult::kUnsupportedMethod;
    }
    else
    {
      RINOK(_stream->Seek((Int64)item.Offset, STREAM_SEEK_SET, NULL))
      inStreamSpec->Init(item.Size);
      RINOK(copyCoder->Code(inStream, realOutStream, NULL, NULL, progress))
      opRes = (inStreamSpec->GetRem() == 0) ?
          NExtract::NOperationResult::kOK :
          NExtract::NOperationResult::kDataError;
    }
    realOutStream.Release();
    RINOK(extractCallback->SetOperationResult(opRes))
  }
  return S_OK;
  COM_TRY_END
}

static const Byte k_Signature[] = { 'G', 'D', 'P', 'C' };

IMP_CreateArcIn

// 0xF7: handler ID, change it if it collides with another plugin.
REGISTER_ARC_I(
  "Godot PCK", "pck", NULL, 0xF7,
  k_Signature,
  0,
  0,
  NULL)

}}
