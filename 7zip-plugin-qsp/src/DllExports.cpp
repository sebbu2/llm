#include "7z_interfaces.h"
#include <cstring>

extern IInArchive* CreateQspArchiveHandler();

#ifdef _WIN32
  #define EXPORT_API extern "C" __declspec(dllexport)
#else
  #define EXPORT_API extern "C" __attribute__((visibility("default")))
#endif

static void SetBstr(PROPVARIANT* prop, const wchar_t* s) {
    prop->vt = VT_BSTR;
#ifdef _WIN32
    prop->bstrVal = SysAllocString(s);
#else
    prop->bstrVal = nullptr;
#endif
}

EXPORT_API HRESULT STDMETHODCALLTYPE GetNumberOfFormats(uint32_t* numFormats) {
    if (!numFormats) return E_INVALIDARG;
    *numFormats = 1;
    return S_OK;
}

EXPORT_API HRESULT STDMETHODCALLTYPE GetHandlerProperty2(uint32_t formatIndex, uint32_t propID, PROPVARIANT* value) {
    if (formatIndex != 0 || !value) return E_INVALIDARG;
    value->vt = VT_EMPTY;

    switch (propID) {
        case NArchive::NHandlerPropID::kName:
            SetBstr(value, L"QSP");
            break;
        case NArchive::NHandlerPropID::kClassID:
            // 7-Zip lit le CLSID comme un BSTR binaire de 16 octets
            value->vt = VT_BSTR;
#ifdef _WIN32
            value->bstrVal = SysAllocStringByteLen(reinterpret_cast<const char*>(&CLSID_CFormatQsp), sizeof(GUID));
#endif
            break;
        case NArchive::NHandlerPropID::kExtension:
            // Extensions supportées par le plugin
            SetBstr(value, L"qsp gam qsps qsp-txt txt-qsp tqsp sav");
            break;
        case NArchive::NHandlerPropID::kUpdate:
            value->vt = VT_BOOL;
            value->boolVal = VARIANT_FALSE;
            break;
    }
    return S_OK;
}

EXPORT_API HRESULT STDMETHODCALLTYPE GetHandlerProperty(uint32_t propID, PROPVARIANT* value) {
    return GetHandlerProperty2(0, propID, value);
}

EXPORT_API HRESULT STDMETHODCALLTYPE CreateObject(const GUID* clsid, const GUID* iid, void** outObject) {
    if (!clsid || !iid || !outObject) return E_INVALIDARG;
    if (std::memcmp(clsid, &CLSID_CFormatQsp, sizeof(GUID)) != 0) return E_NOINTERFACE;

    IInArchive* handler = CreateQspArchiveHandler();
    HRESULT res = handler->QueryInterface(*iid, outObject);
    handler->Release();
    return res;
}
