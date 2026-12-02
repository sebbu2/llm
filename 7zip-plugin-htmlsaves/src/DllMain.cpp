// DLL entry points that 7-Zip looks for in <7-Zip>\Formats\*.dll
// (same mechanism as 7-Zip's own ArchiveExports.cpp, without its registration macros).
// NOT COMPILED in the authoring environment; see README.
#define INITGUID
#include "SaveHandler.h"

#include <cstring>

namespace {
struct Format {
  const wchar_t *name;
  const wchar_t *ext;
  Byte id;     // last distinguishing byte of the CLSID: must be unique among installed 7-Zip format DLLs
  bool bundle;
};
const Format kFormats[] = {
    {L"Save", L"save", 0xB4, false},
    {L"SavesBundle", L"savesbundle", 0xB5, true},
};
const UInt32 kNumFormats = sizeof(kFormats) / sizeof(kFormats[0]);

// {23170F69-40C1-278A-1000-000110xx0000}
GUID MakeClsid(Byte id) {
  GUID g = {0x23170F69, 0x40C1, 0x278A, {0x10, 0x00, 0x00, 0x01, 0x10, id, 0x00, 0x00}};
  return g;
}
}  // namespace

STDAPI CreateObject(const GUID *clsid, const GUID *iid, void **outObject) {
  *outObject = NULL;
  const bool wantIn = std::memcmp(iid, &IID_IInArchive, sizeof(GUID)) == 0;
  const bool wantOut = std::memcmp(iid, &IID_IOutArchive, sizeof(GUID)) == 0;
  if (!wantIn && !wantOut) return E_NOINTERFACE;
  for (const Format &f : kFormats) {
    GUID g = MakeClsid(f.id);
    if (std::memcmp(clsid, &g, sizeof(GUID)) != 0) continue;
    if (wantIn) { IInArchive *p = NArchive::NSaves::CreateInArchive(f.bundle); *outObject = p; }
    else { IOutArchive *p = NArchive::NSaves::CreateOutArchive(f.bundle); *outObject = p; }
    if (!*outObject) return E_OUTOFMEMORY;
    // CreateInArchive/CreateOutArchive return a fresh object with refcount 0; take our reference.
    ((IUnknown *)*outObject)->AddRef();
    return S_OK;
  }
  return CLASS_E_CLASSNOTAVAILABLE;
}

STDAPI GetNumberOfFormats(UInt32 *numFormats) { *numFormats = kNumFormats; return S_OK; }

STDAPI GetHandlerProperty2(UInt32 index, PROPID propID, PROPVARIANT *value) {
  if (index >= kNumFormats) return E_INVALIDARG;
  const Format &f = kFormats[index];
  value->vt = VT_EMPTY;
  switch (propID) {
    case NArchive::NHandlerPropID::kName: value->vt = VT_BSTR; value->bstrVal = SysAllocString(f.name); break;
    case NArchive::NHandlerPropID::kClassID: {
      GUID g = MakeClsid(f.id);
      value->vt = VT_BSTR; value->bstrVal = SysAllocStringByteLen((const char *)&g, sizeof(g));
      break;
    }
    case NArchive::NHandlerPropID::kExtension: value->vt = VT_BSTR; value->bstrVal = SysAllocString(f.ext); break;
    case NArchive::NHandlerPropID::kUpdate: value->vt = VT_BOOL; value->boolVal = VARIANT_TRUE; break;
    case NArchive::NHandlerPropID::kKeepName: value->vt = VT_BOOL; value->boolVal = VARIANT_TRUE; break;
    case NArchive::NHandlerPropID::kFlags: value->vt = VT_UI4; value->ulVal = 1; /* NArcInfoFlags::kKeepName */ break;
    default: break;  // no signature: matched by extension, validated by Open()
  }
  return S_OK;
}

STDAPI GetHandlerProperty(PROPID propID, PROPVARIANT *value) { return GetHandlerProperty2(0, propID, value); }
