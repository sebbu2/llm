#pragma once
#include <cstdint>
#include <cstring>
#include <cwchar>

#if HAS_SEVENZIP_SDK
#include <7zip/Archive/IArchive.h>
#include <7zip/PropID.h>
#include <Common/MyCom.h>
#include <Windows/PropVariant.h>
#else
#include "7zip_compat.h"
#endif

namespace RpgMakerPlugin {

// Distinct format handler CLSIDs for RGSS1 (.rgssad), RGSS2 (.rgss2a), RGSS3 (.rgss3a)
static const GUID CLSID_CRgss1Handler = {
    0x7A914B10, 0x3E21, 0x4A8C, {0x9B, 0x12, 0x55, 0x01, 0x8A, 0x3F, 0x10, 0x01}
};

static const GUID CLSID_CRgss2Handler = {
    0x7A914B10, 0x3E21, 0x4A8C, {0x9B, 0x12, 0x55, 0x01, 0x8A, 0x3F, 0x10, 0x02}
};

static const GUID CLSID_CRgss3Handler = {
    0x7A914B10, 0x3E21, 0x4A8C, {0x9B, 0x12, 0x55, 0x01, 0x8A, 0x3F, 0x10, 0x03}
};

// Distinct CLSIDs for the save-file formats
static const GUID CLSID_CRgssSaveHandler = {   // .rxdata / .rvdata / .rvdata2 saves
    0x7A914B10, 0x3E21, 0x4A8C, {0x9B, 0x12, 0x55, 0x01, 0x8A, 0x3F, 0x10, 0x04}
};
static const GUID CLSID_CRpgSaveHandler = {    // MV .rpgsave
    0x7A914B10, 0x3E21, 0x4A8C, {0x9B, 0x12, 0x55, 0x01, 0x8A, 0x3F, 0x10, 0x05}
};
static const GUID CLSID_CRmmzSaveHandler = {   // MZ .rmmzsave
    0x7A914B10, 0x3E21, 0x4A8C, {0x9B, 0x12, 0x55, 0x01, 0x8A, 0x3F, 0x10, 0x06}
};

static const GUID IID_IArchiveOpenVolumeCallbackLocal = {
    0x23170F69, 0x40C1, 0x278A, {0x00, 0x00, 0x00, 0x06, 0x00, 0x30, 0x00, 0x00}
};

static const GUID IID_IInArchiveLocal = {
    0x23170F69, 0x40C1, 0x278A, {0x00, 0x00, 0x00, 0x06, 0x00, 0x60, 0x00, 0x00}
};

static const GUID IID_IOutArchiveLocal = {
    0x23170F69, 0x40C1, 0x278A, {0x00, 0x00, 0x00, 0x06, 0x00, 0xA0, 0x00, 0x00}
};

// Handler property IDs from 7-Zip DLL export specification (NArchive::NHandlerPropID)
enum HandlerPropID : PROPID {
    kHandlerPropName = 0,
    kHandlerPropClassID = 1,
    kHandlerPropExtension = 2,
    kHandlerPropAddExtension = 3,
    kHandlerPropUpdate = 4,
    kHandlerPropKeepName = 5,
    kHandlerPropSignature = 6,
    kHandlerPropMultiSignature = 7,
    kHandlerPropSignatureOffset = 8,
    kHandlerPropAltStreams = 9,
    kHandlerPropNtSecure = 10,
    kHandlerPropFlags = 11
};

// Fallback operation / ask mode constants when 7-Zip SDK does not define top-level macros
enum RpgAskModeFallback {
    kRpgAskExtract = 0,
    kRpgAskTest = 1,
    kRpgAskSkip = 2
};

enum RpgOpResultFallback {
    kRpgOpOK = 0,
    kRpgOpUnsupportedMethod = 1,
    kRpgOpDataError = 2,
    kRpgOpCRCError = 3
};

inline bool GuidEquals(const GUID& a, const GUID& b) noexcept {
    return a.Data1 == b.Data1 &&
           a.Data2 == b.Data2 &&
           a.Data3 == b.Data3 &&
           a.Data4[0] == b.Data4[0] && a.Data4[1] == b.Data4[1] &&
           a.Data4[2] == b.Data4[2] && a.Data4[3] == b.Data4[3] &&
           a.Data4[4] == b.Data4[4] && a.Data4[5] == b.Data4[5] &&
           a.Data4[6] == b.Data4[6] && a.Data4[7] == b.Data4[7];
}

inline BSTR AllocBstr(const wchar_t* s) noexcept {
    if (!s) s = L"";
#ifdef _WIN32
    return ::SysAllocString(s);
#else
    size_t len = std::wcslen(s);
    wchar_t* buf = new wchar_t[len + 1];
    std::wmemcpy(buf, s, len + 1);
    return buf;
#endif
}

inline void ClearPropVariant(PROPVARIANT* value) noexcept {
    if (!value) return;
#ifdef _WIN32
    ::VariantClear(reinterpret_cast<VARIANTARG*>(value));
#else
    if (value->vt == VT_BSTR && value->bstrVal) {
        delete[] value->bstrVal;
        value->bstrVal = nullptr;
    }
    value->vt = VT_EMPTY;
    value->uhVal = 0;
#endif
}

inline void AssignPropU64(PROPVARIANT* value, uint64_t v) noexcept {
    if (!value) return;
    value->vt = VT_UI8;
#ifdef _WIN32
    value->uhVal.QuadPart = v;
#else
    value->uhVal = v;
#endif
}

} // namespace RpgMakerPlugin
