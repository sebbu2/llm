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
        case kHandlerPropSignature: {
            // RGSS1 (XP) and RGSS2 (VX) share "RGSSAD\0\x01"; RGSS3 (VX Ace) is "RGSSAD\0\x03".
            static const char kSig12[8] = {'R','G','S','S','A','D','\0','\x01'};
            static const char kSig3[8]  = {'R','G','S','S','A','D','\0','\x03'};
            const char* sig = (formatIndex == 2) ? kSig3 : kSig12;
            BSTR bstr = SysAllocStringByteLen(sig, 8);
            if (!bstr) return E_OUTOFMEMORY;
            value->vt = VT_BSTR;
            value->bstrVal = bstr;
            return S_OK;
        }
        case kHandlerPropMultiSignature: {
            // RGSS2 additionally claims header version byte 2 (layout assumed identical to RGSS1).
            // Format: sequence of [length byte][signature bytes].
            if (formatIndex != 1) return S_OK;
            static const unsigned char kMulti[18] = {
                8, 'R','G','S','S','A','D',0,1,
                8, 'R','G','S','S','A','D',0,2
            };
            BSTR bstr = SysAllocStringByteLen(reinterpret_cast<const char*>(kMulti), sizeof(kMulti));
            if (!bstr) return E_OUTOFMEMORY;
            value->vt = VT_BSTR;
            value->bstrVal = bstr;
            return S_OK;
        }
        case kHandlerPropClassID: {
            const CLSID& g = *kClsids[formatIndex];
            BSTR bstr = SysAllocStringByteLen(
                reinterpret_cast<const char*>(&g), sizeof(CLSID));
            if (!bstr) {
                value->vt = VT_EMPTY;
                return E_OUTOFMEMORY;
            }
            value->vt = VT_BSTR;
            value->bstrVal = bstr;
            return S_OK;
        }
        default:
            return S_OK;
    }
}

HRESULT GetHandlerProperty(PROPID propID, PROPVARIANT* value) noexcept {
    return GetHandlerProperty2(0, propID, value);
}

HRESULT WINAPI GetNumberOfFormats(UINT32 *numFormats) {
    if (!numFormats) {
        return E_INVALIDARG;
    }
    *numFormats = 3; // RGSS1, RGSS2, RGSS3
    return S_OK;
}

#ifdef _WIN32
BOOL WINAPI DllMain(HINSTANCE /*hinstDLL*/, DWORD /*fdwReason*/, LPVOID /*lpvReserved*/) {
    return TRUE;
}
#endif

} // extern "C"
