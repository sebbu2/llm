// 7-Zip handler for .save / .savesbundle: adapts the (unit-tested) savefmt core to the
// 7-Zip COM-style interfaces.
//
// NOT COMPILED in the environment this was written in (no 7-Zip SDK available there).
// Written against the 7-Zip/LZMA SDK 23.01+ (Z7_ macros).  Deliberately uses only
// header-inline parts of the SDK + plain Win32 BSTR/PROPVARIANT, so no SDK .cpp files
// have to be linked.
#include "SaveHandler.h"

#include <string>
#include <vector>

#include "Common/MyCom.h"
#include "savefmt.h"

namespace NArchive {
namespace NSaves {

#define SV_TRY(x) do { const HRESULT _r = (x); if (_r != S_OK) return _r; } while (0)

// OLECHAR/wchar_t is UTF-16 on Windows and UTF-32 on Linux/macOS: handle both.
static const bool kWide32 = sizeof(wchar_t) > 2;

static BSTR Utf8ToBstr(const std::string &s) {
  std::wstring w;
  for (size_t i = 0; i < s.size();) {
    unsigned char c = (unsigned char)s[i];
    unsigned cp; int n;
    if (c < 0x80) { cp = c; n = 1; } else if ((c >> 5) == 6) { cp = c & 0x1F; n = 2; }
    else if ((c >> 4) == 14) { cp = c & 0x0F; n = 3; } else { cp = c & 0x07; n = 4; }
    for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
    i += n;
    if (cp >= 0x10000 && !kWide32) { cp -= 0x10000; w.push_back((wchar_t)(0xD800 + (cp >> 10))); w.push_back((wchar_t)(0xDC00 + (cp & 0x3FF))); }
    else w.push_back((wchar_t)cp);
  }
  return SysAllocStringLen(w.c_str(), (UINT)w.size());
}

static std::string BstrToUtf8(const wchar_t *w) {
  std::string o;
  for (; *w; w++) {
    unsigned cp = (unsigned)*w;
    if (!kWide32 && cp >= 0xD800 && cp < 0xDC00 && w[1] >= 0xDC00 && w[1] < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned)w[1] - 0xDC00); w++; }
    if (cp < 0x80) o.push_back((char)cp);
    else if (cp < 0x800) { o.push_back((char)(0xC0 | (cp >> 6))); o.push_back((char)(0x80 | (cp & 63))); }
    else if (cp < 0x10000) { o.push_back((char)(0xE0 | (cp >> 12))); o.push_back((char)(0x80 | ((cp >> 6) & 63))); o.push_back((char)(0x80 | (cp & 63))); }
    else { o.push_back((char)(0xF0 | (cp >> 18))); o.push_back((char)(0x80 | ((cp >> 12) & 63))); o.push_back((char)(0x80 | ((cp >> 6) & 63))); o.push_back((char)(0x80 | (cp & 63))); }
  }
  return o;
}

static HRESULT WriteAll(ISequentialOutStream *out, const Byte *p, size_t n) {
  while (n) {
    UInt32 cur = n > (1u << 30) ? (1u << 30) : (UInt32)n, done = 0;
    SV_TRY(out->Write(p, cur, &done));
    if (!done) return E_FAIL;
    p += done; n -= done;
  }
  return S_OK;
}

static const Byte kProps[] = {kpidPath, kpidSize, kpidPackSize};

class CHandler Z7_final : public IInArchive, public IOutArchive, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_2(IInArchive, IOutArchive)
  Z7_IFACE_COM7_IMP(IInArchive)
  Z7_IFACE_COM7_IMP(IOutArchive)

  savefmt::Kind _kind;
  savefmt::Archive _arc;
  std::vector<savefmt::Item> _items;
  std::vector<UInt64> _sizes;
  bool _open = false;

 public:
  explicit CHandler(bool bundle) : _kind(bundle ? savefmt::Kind::SavesBundle : savefmt::Kind::Save) {}
};

Z7_COM7F_IMF(CHandler::Open(IInStream *stream, const UInt64 * /*maxCheckStartPosition*/, IArchiveOpenCallback * /*cb*/)) {
  try {
    Close();
    UInt64 size = 0;
    SV_TRY(stream->Seek(0, STREAM_SEEK_END, &size));
    SV_TRY(stream->Seek(0, STREAM_SEEK_SET, NULL));
    if (size > ((UInt64)1 << 31)) return S_FALSE;
    savefmt::Bytes b((size_t)size);
    for (size_t got = 0; got < b.size();) {
      UInt32 n = 0;
      SV_TRY(stream->Read(b.data() + got, (UInt32)(b.size() - got > (1u << 30) ? (1u << 30) : b.size() - got), &n));
      if (!n) return S_FALSE;
      got += n;
    }
    if (!savefmt::Archive::open(b, _kind, _arc)) return S_FALSE;
    _items = _arc.items();
    _sizes.clear();
    for (size_t i = 0; i < _items.size(); i++) {
      savefmt::Bytes d;
      _sizes.push_back(_arc.itemData(i, d) ? d.size() : 0);
    }
    _open = true;
    return S_OK;
  } catch (...) { return E_OUTOFMEMORY; }
}

Z7_COM7F_IMF(CHandler::Close()) {
  _open = false; _arc = savefmt::Archive(); _items.clear(); _sizes.clear();
  return S_OK;
}

Z7_COM7F_IMF(CHandler::GetNumberOfItems(UInt32 *n)) { *n = (UInt32)_items.size(); return S_OK; }

Z7_COM7F_IMF(CHandler::GetProperty(UInt32 index, PROPID propID, PROPVARIANT *value)) {
  try {
    if (index >= _items.size()) return E_INVALIDARG;
    value->vt = VT_EMPTY;
    switch (propID) {
      case kpidPath: value->vt = VT_BSTR; value->bstrVal = Utf8ToBstr(_items[index].path); break;
      case kpidIsDir: value->vt = VT_BOOL; value->boolVal = VARIANT_FALSE; break;
      case kpidSize: value->vt = VT_UI8; value->uhVal.QuadPart = _sizes[index]; break;
      case kpidPackSize: value->vt = VT_UI8; value->uhVal.QuadPart = _arc.entries[_items[index].entry].raw.size(); break;
      default: break;
    }
    return S_OK;
  } catch (...) { return E_OUTOFMEMORY; }
}

Z7_COM7F_IMF(CHandler::Extract(const UInt32 *indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback *cb)) {
  try {
    const bool all = (numItems == (UInt32)(Int32)-1);
    if (all) numItems = (UInt32)_items.size();
    UInt64 total = 0;
    for (UInt32 i = 0; i < numItems; i++) total += _sizes[all ? i : indices[i]];
    SV_TRY(cb->SetTotal(total));
    UInt64 done = 0;
    for (UInt32 i = 0; i < numItems; i++) {
      const UInt32 idx = all ? i : indices[i];
      CMyComPtr<ISequentialOutStream> out;
      const Int32 askMode = testMode ? NExtract::NAskMode::kTest : NExtract::NAskMode::kExtract;
      SV_TRY(cb->GetStream(idx, &out, askMode));
      if (!testMode && !out) continue;
      SV_TRY(cb->PrepareOperation(askMode));
      savefmt::Bytes d;
      Int32 res = NExtract::NOperationResult::kOK;
      if (!_arc.itemData(idx, d)) res = NExtract::NOperationResult::kDataError;
      else if (out) SV_TRY(WriteAll(out, d.data(), d.size()));
      out.Release();
      done += d.size();
      SV_TRY(cb->SetOperationResult(res));
      SV_TRY(cb->SetCompleted(&done));
    }
    return S_OK;
  } catch (...) { return E_OUTOFMEMORY; }
}

Z7_COM7F_IMF(CHandler::GetArchiveProperty(PROPID, PROPVARIANT *value)) { value->vt = VT_EMPTY; return S_OK; }
Z7_COM7F_IMF(CHandler::GetNumberOfProperties(UInt32 *n)) { *n = sizeof(kProps); return S_OK; }
Z7_COM7F_IMF(CHandler::GetPropertyInfo(UInt32 i, BSTR *name, PROPID *propID, VARTYPE *varType)) {
  if (i >= sizeof(kProps)) return E_INVALIDARG;
  *propID = kProps[i]; *name = NULL;
  *varType = (*propID == kpidPath) ? VT_BSTR : VT_UI8;
  return S_OK;
}
Z7_COM7F_IMF(CHandler::GetNumberOfArchiveProperties(UInt32 *n)) { *n = 0; return S_OK; }
Z7_COM7F_IMF(CHandler::GetArchivePropertyInfo(UInt32, BSTR *, PROPID *, VARTYPE *)) { return E_NOTIMPL; }

Z7_COM7F_IMF(CHandler::GetFileTimeType(UInt32 *type)) { *type = NFileTimeType::kUnix; return S_OK; }

Z7_COM7F_IMF(CHandler::UpdateItems(ISequentialOutStream *outStream, UInt32 numItems, IArchiveUpdateCallback *cb)) {
  try {
    if (!_open) return E_FAIL;
    std::vector<savefmt::UpdateOp> ops;
    for (UInt32 i = 0; i < numItems; i++) {
      Int32 newData = 0, newProps = 0; UInt32 oldIdx = (UInt32)(Int32)-1;
      SV_TRY(cb->GetUpdateItemInfo(i, &newData, &newProps, &oldIdx));
      savefmt::UpdateOp op;
      if (newProps) {
        PROPVARIANT isDir, path;
        isDir.vt = VT_EMPTY; path.vt = VT_EMPTY;
        SV_TRY(cb->GetProperty(i, kpidIsDir, &isDir));
        if (isDir.vt == VT_BOOL && isDir.boolVal != VARIANT_FALSE) continue;  // directories carry no data
        SV_TRY(cb->GetProperty(i, kpidPath, &path));
        if (path.vt != VT_BSTR || !path.bstrVal) return E_INVALIDARG;
        op.path = BstrToUtf8(path.bstrVal);
        SysFreeString(path.bstrVal);
      } else {
        if (oldIdx >= _items.size()) return E_INVALIDARG;
        op.path = _items[oldIdx].path;
      }
      if (newData) {
        CMyComPtr<ISequentialInStream> in;
        SV_TRY(cb->GetStream(i, &in));
        if (!in) return E_INVALIDARG;
        savefmt::Bytes buf(1 << 16);
        for (;;) {
          UInt32 got = 0;
          SV_TRY(in->Read(buf.data(), (UInt32)buf.size(), &got));
          if (!got) break;
          op.data.insert(op.data.end(), buf.begin(), buf.begin() + got);
        }
        op.oldItem = -1;
        SV_TRY(cb->SetOperationResult(NUpdate::NOperationResult::kOK));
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
    return WriteAll(outStream, out.data(), out.size());
  } catch (...) { return E_OUTOFMEMORY; }
}

IInArchive *CreateInArchive(bool bundle) { return new CHandler(bundle); }
IOutArchive *CreateOutArchive(bool bundle) { return new CHandler(bundle); }

}  // namespace NSaves
}  // namespace NArchive
