#include "ArchiveHandler.h"
#include "Guid.h"
#include <cstdio>

using namespace RpgMakerPlugin;

extern "C" {

HRESULT CreateObject(const CLSID* clsID, const IID* iid, void** outObject) noexcept {
    if (!clsID || !iid || !outObject) return E_INVALIDARG;
    *outObject = nullptr;

    CRpgArchiveHandler* handler = nullptr;
    if (GuidEquals(*clsID, CLSID_CRgss1Handler)) {
        handler = new CRpgArchiveHandler(RgssVersion::Rgss1);
    } else if (GuidEquals(*clsID, CLSID_CRgss2Handler)) {
        handler = new CRpgArchiveHandler(RgssVersion::Rgss2);
    } else if (GuidEquals(*clsID, CLSID_CRgss3Handler)) {
        handler = new CRpgArchiveHandler(RgssVersion::Rgss3);
    } else {
        return CLASS_E_NOAGGREGATION;
    }

    HRESULT hr = handler->QueryInterface(*iid, outObject);
    handler->Release();
    return hr;
}

HRESULT GetHandlerProperty2(UInt32 formatIndex, PROPID propID, PROPVARIANT* value) noexcept {
    if (!value) return E_INVALIDARG;
    ClearPropVariant(value);

    static const wchar_t* const kNames[3] = {L"RGSS1", L"RGSS2", L"RGSS3"};
    static const wchar_t* const kExts[3] = {L"rgssad", L"rgss2a", L"rgss3a"};
    static const CLSID* const kClsids[3] = {
        &CLSID_CRgss1Handler, &CLSID_CRgss2Handler, &CLSID_CRgss3Handler
    };

    if (formatIndex >= 3) return E_INVALIDARG;

    switch (propID) {
        case kHandlerPropName:
            value->vt = VT_BSTR;
            value->bstrVal = AllocBstr(kNames[formatIndex]);
            return S_OK;
        case kHandlerPropExtension:
            value->vt = VT_BSTR;
            value->bstrVal = AllocBstr(kExts[formatIndex]);
            return S_OK;
        case kHandlerPropUpdate:
            value->vt = VT_BOOL;
            value->iVal = -1;
            return S_OK;
        case kHandlerPropClassID: {
            value->vt = VT_BSTR;
            wchar_t guidBuf[64]{};
            const CLSID& g = *kClsids[formatIndex];
            std::swprintf(guidBuf, 64, L"{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                          g.Data1, g.Data2, g.Data3,
                          g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                          g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
            value->bstrVal = AllocBstr(guidBuf);
            return S_OK;
        }
        default:
            return S_OK;
    }
}

HRESULT GetHandlerProperty(PROPID propID, PROPVARIANT* value) noexcept {
    return GetHandlerProperty2(0, propID, value);
}

#ifdef _WIN32
BOOL WINAPI DllMain(HINSTANCE /*hinstDLL*/, DWORD /*fdwReason*/, LPVOID /*lpvReserved*/) {
    return TRUE;
}
#endif

} // extern "C"
