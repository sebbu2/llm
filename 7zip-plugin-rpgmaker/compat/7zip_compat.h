#pragma once
#include <cstdint>
#include <cstring>
#include <string>

#ifndef _WIN32
typedef uint32_t ULONG;
typedef int32_t HRESULT;
typedef uint32_t PROPID;
typedef uint64_t UInt64;
typedef uint32_t UInt32;
typedef int32_t Int32;
typedef int16_t Int16;
typedef uint16_t VARTYPE;
typedef wchar_t OLECHAR;
typedef OLECHAR* BSTR;
typedef uint32_t UINT32;
#ifndef WINAPI
#define WINAPI
#endif

// Minimal stand-in for oleaut32 (non-Windows standalone builds only)
inline BSTR SysAllocStringByteLen(const char* src, unsigned len) {
    size_t n = (len + sizeof(OLECHAR) - 1) / sizeof(OLECHAR) + 1;
    OLECHAR* b = new OLECHAR[n]();
    if (src) std::memcpy(b, src, len);
    return b;
}

struct GUID {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
};
typedef GUID CLSID;
typedef GUID IID;
typedef const GUID& REFIID;

struct FILETIME {
    uint32_t dwLowDateTime;
    uint32_t dwHighDateTime;
};

enum {
    S_OK = 0,
    S_FALSE = 1,
    E_NOINTERFACE = (HRESULT)0x80004002L,
    E_FAIL = (HRESULT)0x80004005L,
    E_INVALIDARG = (HRESULT)0x80070057L,
    E_OUTOFMEMORY = (HRESULT)0x8007000EL,
    CLASS_E_NOAGGREGATION = (HRESULT)0x80040110L
};

enum VARENUM {
    VT_EMPTY = 0,
    VT_UI4 = 19,
    VT_UI8 = 21,
    VT_BOOL = 11,
    VT_BSTR = 8,
    VT_FILETIME = 64
};

struct PROPVARIANT {
    VARTYPE vt = VT_EMPTY;
    uint16_t wReserved1 = 0;
    uint16_t wReserved2 = 0;
    uint16_t wReserved3 = 0;
    union {
        Int16 iVal;
        UInt32 ulVal;
        UInt64 uhVal;
        FILETIME filetime;
        BSTR bstrVal;
    };
    PROPVARIANT() : uhVal(0) {}
};
#else
#include <windows.h>
#include <objbase.h>
typedef uint64_t UInt64;
typedef uint32_t UInt32;
typedef int32_t Int32;
typedef int16_t Int16;
#endif

enum {
    kpidPath = 3,
    kpidName = 4,
    kpidIsDir = 4,
    kpidSize = 7,
    kpidPackSize = 8,
    kpidMTime = 14,
    kpidCTime = 15,
    kpidATime = 16,
    kpidEncrypted = 29
};

enum {
    NArchive_NExtract_NOperationResult_kOK = 0,
    NArchive_NExtract_NOperationResult_kUnsupportedMethod = 1,
    NArchive_NExtract_NOperationResult_kDataError = 2,
    NArchive_NExtract_NOperationResult_kCRCError = 3,
    NArchive_NExtract_NAskMode_kExtract = 0,
    NArchive_NExtract_NAskMode_kTest = 1,
    NArchive_NExtract_NAskMode_kSkip = 2
};

#ifndef _WIN32
// On Windows, IUnknown comes from <windows.h>/<objbase.h> (already included above).
struct IUnknown {
    virtual HRESULT QueryInterface(REFIID iid, void** outObject) noexcept = 0;
    virtual ULONG AddRef() noexcept = 0;
    virtual ULONG Release() noexcept = 0;
};
#endif

struct ISequentialInStream : public IUnknown {
    virtual HRESULT Read(void* data, UInt32 size, UInt32* processedSize) noexcept = 0;
};

struct ISequentialOutStream : public IUnknown {
    virtual HRESULT Write(const void* data, UInt32 size, UInt32* processedSize) noexcept = 0;
};

struct IInStream : public ISequentialInStream {
    virtual HRESULT Seek(int64_t offset, UInt32 seekOrigin, UInt64* newPosition) noexcept = 0;
};

struct IOutStream : public ISequentialOutStream {
    virtual HRESULT Seek(int64_t offset, UInt32 seekOrigin, UInt64* newPosition) noexcept = 0;
    virtual HRESULT SetSize(UInt64 newSize) noexcept = 0;
};

struct IArchiveOpenCallback : public IUnknown {
    virtual HRESULT SetTotal(const UInt64* files, const UInt64* bytes) noexcept = 0;
    virtual HRESULT SetCompleted(const UInt64* files, const UInt64* bytes) noexcept = 0;
};

struct IArchiveOpenVolumeCallback : public IUnknown {
    virtual HRESULT GetProperty(PROPID propID, PROPVARIANT* value) noexcept = 0;
    virtual HRESULT GetStream(const wchar_t* name, IInStream** inStream) noexcept = 0;
};

struct IArchiveExtractCallback : public IUnknown {
    virtual HRESULT SetTotal(UInt64 total) noexcept = 0;
    virtual HRESULT SetCompleted(const UInt64* completeValue) noexcept = 0;
    virtual HRESULT GetStream(UInt32 index, ISequentialOutStream** outStream, Int32 askExtractMode) noexcept = 0;
    virtual HRESULT PrepareOperation(Int32 askExtractMode) noexcept = 0;
    virtual HRESULT SetOperationResult(Int32 opResult) noexcept = 0;
};

struct IArchiveUpdateCallback : public IUnknown {
    virtual HRESULT SetTotal(UInt64 total) noexcept = 0;
    virtual HRESULT SetCompleted(const UInt64* completeValue) noexcept = 0;
    virtual HRESULT GetUpdateItemInfo(UInt32 index, Int32* newData, Int32* newProperties, UInt32* indexInArchive) noexcept = 0;
    virtual HRESULT GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) noexcept = 0;
    virtual HRESULT GetStream(UInt32 index, ISequentialInStream** inStream) noexcept = 0;
    virtual HRESULT SetOperationResult(Int32 opResult) noexcept = 0;
};

struct IInArchive : public IUnknown {
    virtual HRESULT Open(IInStream* stream, const UInt64* maxCheckStartPosition, IArchiveOpenCallback* openCallback) noexcept = 0;
    virtual HRESULT Close() noexcept = 0;
    virtual HRESULT GetNumberOfItems(UInt32* numItems) noexcept = 0;
    virtual HRESULT GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) noexcept = 0;
    virtual HRESULT Extract(const UInt32* indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback* extractCallback) noexcept = 0;
    virtual HRESULT GetArchiveProperty(PROPID propID, PROPVARIANT* value) noexcept = 0;
    virtual HRESULT GetNumberOfProperties(UInt32* numProps) noexcept = 0;
    virtual HRESULT GetPropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) noexcept = 0;
    virtual HRESULT GetNumberOfArchiveProperties(UInt32* numProps) noexcept = 0;
    virtual HRESULT GetArchivePropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) noexcept = 0;
};

struct IOutArchive : public IUnknown {
    virtual HRESULT UpdateItems(ISequentialOutStream* outStream, UInt32 numItems, IArchiveUpdateCallback* updateCallback) noexcept = 0;
    virtual HRESULT GetFileTimeType(UInt32* type) noexcept = 0;
};
