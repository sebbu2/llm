#pragma once
#include <cstdint>

#if HAS_SEVENZIP_SDK
#include <7zip/Archive/IArchive.h>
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

static const GUID IID_IInArchiveLocal = {
    0x23170F69, 0x40C1, 0x278A, {0x00, 0x00, 0x00, 0x06, 0x00, 0x60, 0x00, 0x00}
};

static const GUID IID_IOutArchiveLocal = {
    0x23170F69, 0x40C1, 0x278A, {0x00, 0x00, 0x00, 0x06, 0x00, 0xA0, 0x00, 0x00}
};

inline bool GuidEquals(const GUID& a, const GUID& b) {
    return a.Data1 == b.Data1 &&
           a.Data2 == b.Data2 &&
           a.Data3 == b.Data3 &&
           a.Data4[0] == b.Data4[0] && a.Data4[1] == b.Data4[1] &&
           a.Data4[2] == b.Data4[2] && a.Data4[3] == b.Data4[3] &&
           a.Data4[4] == b.Data4[4] && a.Data4[5] == b.Data4[5] &&
           a.Data4[6] == b.Data4[6] && a.Data4[7] == b.Data4[7];
}

} // namespace RpgMakerPlugin
