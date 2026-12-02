// 7-Zip format handler for .save / .savesbundle.
//
// ***  NOT COMPILED OR RUN in the environment this was written in: the 7-Zip SDK
// ***  headers were not available there.  The format logic lives in src/savefmt.cpp
// ***  (fully unit-tested); this file only adapts it to the 7-Zip COM-style API.
// ***  Written against 7-Zip 23.01+ source (Z7_ macros).  Older trees use
// ***  MY_UNKNOWN_IMP2 / STDMETHOD instead; REGISTER_ARC_* arguments also vary a little.
//
// Build: see README.md ("Building the plugin").

#include "StdAfx.h"

#include "../../../../Common/ComTry.h"
#include "../../../../Common/MyCom.h"
#include "../../../../Common/StringConvert.h"
#include "../../../../Windows/PropVariant.h"
#include "../../../Common/RegisterArc.h"
#include "../../../Common/StreamUtils.h"
#include "../../../IPassword.h"

#include "savefmt.h"

namespace NArchive {
namespace NSaves {

static UString Utf8ToU(const std::string &s) { return MultiByteToUnicodeString(AString(s.c_str()), CP_UTF8); }
static std::string UToUtf8(const UString &u) { AString a = UnicodeStringToMultiByte(u, CP_UTF8); return std::string(a.Ptr()); }

static const Byte kProps[] = { kpidPath, kpidSize, kpidPackSize };

template <savefmt::Kind K>
Z7_class_CHandler_final:
  public IInArchive,
  public IOutArchive,
  public CMyUnknownImp
{
  Z7_COM_UNKNOWN_IMP_2(IInArchive, IOutArchive)
  Z7_IFACE_COM7_IMP(IInArchive)
  Z7_IFACE_COM7_IMP(IOutArchive)

  savefmt::Archive _arc;
  std::vector<savefmt::Item> _items;
  std::vector<UInt64> _sizes;
  bool _open = false;

  HRESULT ReadAll(IInStream *s, savefmt::Bytes &b)
  {
    UInt64 size = 0;
    RINOK(s->Seek(0, STREAM_SEEK_END, &size))
    RINOK(s->Seek(0, STREAM_SEEK_SET, NULL))
    if (size > (UInt64)1 << 31) return S_FALSE;
    b.resize((size_t)size);
    return ReadStream_FALSE(s, b.data(), b.size());
  }
};

#define HANDLER template <savefmt::Kind K> HRESULT CHandler<K>

HANDLER::Open(IInStream *stream, const UInt64 * /*maxCheckStartPosition*/, IArchiveOpenCallback * /*cb*/)
{
  COM_TRY_BEGIN
  Close();
  savefmt::Bytes b;
  RINOK(ReadAll(stream, b))
  if (!savefmt::Archive::open(b, K, _arc)) return S_FALSE;
  _items = _arc.items();
  _sizes.clear();
  for (size_t i = 0; i < _items.size(); i++) {
    savefmt::Bytes d;
    _sizes.push_back(_arc.itemData(i, d) ? d.size() : 0);
  }
  _open = true;
  return S_OK;
  COM_TRY_END
}

HANDLER::Close() { _open = false; _arc = savefmt::Archive(); _items.clear(); _sizes.clear(); return S_OK; }

HANDLER::GetNumberOfItems(UInt32 *n) { *n = (UInt32)_items.size(); return S_OK; }

HANDLER::GetProperty(UInt32 index, PROPID propID, PROPVARIANT *value)
{
  COM_TRY_BEGIN
  NWindows::NCOM::CPropVariant prop;
  if (index >= _items.size()) return E_INVALIDARG;
  switch (propID) {
    case kpidPath:     prop = Utf8ToU(_items[index].path); break;
    case kpidIsDir:    prop = false; break;
    case kpidSize:     prop = (UInt64)_sizes[index]; break;
    case kpidPackSize: prop = (UInt64)_arc.entries[_items[index].entry].raw.size(); break;
    default: break;
  }
  prop.Detach(value);
  return S_OK;
  COM_TRY_END
}

HANDLER::Extract(const UInt32 *indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback *cb)
{
  COM_TRY_BEGIN
  const bool all = (numItems == (UInt32)(Int32)-1);
  if (all) numItems = (UInt32)_items.size();
  UInt64 total = 0;
  for (UInt32 i = 0; i < numItems; i++) total += _sizes[all ? i : indices[i]];
  RINOK(cb->SetTotal(total))
  UInt64 done = 0;
  for (UInt32 i = 0; i < numItems; i++) {
    const UInt32 idx = all ? i : indices[i];
    CMyComPtr<ISequentialOutStream> out;
    const Int32 askMode = testMode ? NExtract::NAskMode::kTest : NExtract::NAskMode::kExtract;
    RINOK(cb->GetStream(idx, &out, askMode))
    if (!testMode && !out) continue;
    RINOK(cb->PrepareOperation(askMode))
    savefmt::Bytes d;
    Int32 res = NExtract::NOperationResult::kOK;
    if (!_arc.itemData(idx, d)) res = NExtract::NOperationResult::kDataError;
    else if (out) { RINOK(WriteStream(out, d.data(), d.size())) }
    out.Release();
    done += d.size();
    RINOK(cb->SetOperationResult(res))
    RINOK(cb->SetCompleted(&done))
  }
  return S_OK;
  COM_TRY_END
}

HANDLER::GetArchiveProperty(PROPID, PROPVARIANT *value) { NWindows::NCOM::CPropVariant p; p.Detach(value); return S_OK; }
HANDLER::GetNumberOfProperties(UInt32 *n) { *n = sizeof(kProps); return S_OK; }
HANDLER::GetPropertyInfo(UInt32 i, BSTR *name, PROPID *propID, VARTYPE *varType)
{
  if (i >= sizeof(kProps)) return E_INVALIDARG;
  *propID = kProps[i]; *name = NULL;
  *varType = (*propID == kpidPath) ? VT_BSTR : VT_UI8;
  return S_OK;
}
HANDLER::GetNumberOfArchiveProperties(UInt32 *n) { *n = 0; return S_OK; }
HANDLER::GetArchivePropertyInfo(UInt32, BSTR *, PROPID *, VARTYPE *) { return E_NOTIMPL; }

HANDLER::GetFileTimeType(UInt32 *type) { *type = NFileTimeType::kUnix; return S_OK; }

HANDLER::UpdateItems(ISequentialOutStream *outStream, UInt32 numItems, IArchiveUpdateCallback *cb)
{
  COM_TRY_BEGIN
  if (!_open) return E_FAIL;
  std::vector<savefmt::UpdateOp> ops;
  for (UInt32 i = 0; i < numItems; i++) {
    Int32 newData = 0, newProps = 0; UInt32 oldIdx = (UInt32)(Int32)-1;
    RINOK(cb->GetUpdateItemInfo(i, &newData, &newProps, &oldIdx))
    savefmt::UpdateOp op;
    if (newProps) {
      NWindows::NCOM::CPropVariant isDir, path;
      RINOK(cb->GetProperty(i, kpidIsDir, &isDir))
      if (isDir.vt == VT_BOOL && isDir.boolVal != VARIANT_FALSE) continue;  // directories carry no data
      RINOK(cb->GetProperty(i, kpidPath, &path))
      if (path.vt != VT_BSTR) return E_INVALIDARG;
      op.path = UToUtf8(UString(path.bstrVal));
    } else {
      if (oldIdx >= _items.size()) return E_INVALIDARG;
      op.path = _items[oldIdx].path;
    }
    if (newData) {
      CMyComPtr<ISequentialInStream> in;
      RINOK(cb->GetStream(i, &in))
      if (!in) return E_INVALIDARG;
      savefmt::Bytes buf(1 << 16);
      for (;;) {
        UInt32 got = 0;
        RINOK(in->Read(buf.data(), (UInt32)buf.size(), &got))
        if (!got) break;
        op.data.insert(op.data.end(), buf.begin(), buf.begin() + got);
      }
      op.oldItem = -1;
      RINOK(cb->SetOperationResult(NArchive::NUpdate::NOperationResult::kOK))
    } else {
      if (oldIdx >= _items.size()) return E_INVALIDARG;
      op.oldItem = (long)oldIdx;
    }
    ops.push_back(std::move(op));
  }
  savefmt::Archive next;
  if (!savefmt::applyUpdate(_arc, ops, next)) return E_NOTIMPL;
  savefmt::Bytes out;
  if (!next.serialize(out)) return E_FAIL;
  RINOK(WriteStream(outStream, out.data(), out.size()))
  return S_OK;
  COM_TRY_END
}

static IInArchive *CreateSave()   { return new CHandler<savefmt::Kind::Save>; }
static IOutArchive *CreateSaveO() { return new CHandler<savefmt::Kind::Save>; }
static IInArchive *CreateBundle()   { return new CHandler<savefmt::Kind::SavesBundle>; }
static IOutArchive *CreateBundleO() { return new CHandler<savefmt::Kind::SavesBundle>; }

// No magic bytes (payloads may be zip, gzip or plain text): matched by extension, validated in Open().
static const Byte kNoSig[] = { 0 };
REGISTER_ARC_R("Save",        "save",        NULL, 0xA7, kNoSig, 0, NArcInfoFlags::kKeepName, CreateSave,   CreateSaveO,   NULL)
REGISTER_ARC_R("SavesBundle", "savesbundle", NULL, 0xA8, kNoSig, 0, NArcInfoFlags::kKeepName, CreateBundle, CreateBundleO, NULL)

}}
