#include "ArchiveHandler.h"
#include "SaveHandler.h"
#include "Guid.h"
#include <cstdio>

using namespace RpgMakerPlugin;

static const UInt32 kRpgFormatCount = 6;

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
        // Save-file formats (.rxdata/.rvdata/.rvdata2, .rpgsave, .rmmzsave)
        CRpgSaveHandler* save = nullptr;
        if (GuidEquals(*clsID, CLSID_CRgssSaveHandler)) save = new CRpgSaveHandler(SaveKind::RgssMarshal);
        else if (GuidEquals(*clsID, CLSID_CRpgSaveHandler)) save = new CRpgSaveHandler(SaveKind::MvLzString);
        else if (GuidEquals(*clsID, CLSID_CRmmzSaveHandler)) save = new CRpgSaveHandler(SaveKind::MzZlib);
        else return CLASS_E_NOAGGREGATION;
        HRESULT shr = save->QueryInterface(*iid, outObject);
        save->Release();
        return shr;
    }

    HRESULT hr = handler->QueryInterface(*iid, outObject);
    handler->Release();
    return hr;
}

HRESULT GetHandlerProperty2(UInt32 formatIndex, PROPID propID, PROPVARIANT* value) noexcept {
    if (!value) return E_INVALIDARG;
    ClearPropVariant(value);

    static const wchar_t* const kNames[kRpgFormatCount] = {
        L"RGSS1", L"RGSS2", L"RGSS3", L"RPG Maker Save (RGSS)", L"RPG Maker MV Save", L"RPG Maker MZ Save"
    };
    static const wchar_t* const kExts[kRpgFormatCount] = {
        L"rgssad", L"rgss2a", L"rgss3a", L"rxdata rvdata rvdata2", L"rpgsave", L"rmmzsave"
    };
    static const CLSID* const kClsids[kRpgFormatCount] = {
        &CLSID_CRgss1Handler, &CLSID_CRgss2Handler, &CLSID_CRgss3Handler,
        &CLSID_CRgssSaveHandler, &CLSID_CRpgSaveHandler, &CLSID_CRmmzSaveHandler
    };

    if (formatIndex >= kRpgFormatCount) return E_INVALIDARG;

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
            if (formatIndex >= 3) return S_OK; // save files have no reliable signature: matched by extension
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
    *numFormats = kRpgFormatCount; // RGSS1, RGSS2, RGSS3 + RGSS/MV/MZ save files
    return S_OK;
}

#ifdef _WIN32
BOOL WINAPI DllMain(HINSTANCE /*hinstDLL*/, DWORD /*fdwReason*/, LPVOID /*lpvReserved*/) {
    return TRUE;
}
#endif

} // extern "C"
