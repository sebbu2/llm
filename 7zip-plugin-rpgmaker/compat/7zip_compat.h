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

struct GUID {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
};
typedef GUID CLSID;
typedef GUID REFIID;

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
    ~PROPVARIANT() { clear(); }
    void clear() {
        if (vt == VT_BSTR && bstrVal) {
            delete[] bstrVal;
            bstrVal = nullptr;
        }
        vt = VT_EMPTY;
        uhVal = 0;
    }
};

inline BSTR AllocSysStringCompat(const wchar_t* s) {
    if (!s) s = L"";
    size_t len = std::wcslen(s);
    wchar_t* buf = new wchar_t[len + 1];
    std::wmemcpy(buf, s, len + 1);
    return buf;
}
#else
#include <windows.h>
#include <objbase.h>
inline BSTR AllocSysStringCompat(const wchar_t* s) {
    return SysAllocString(s ? s : L"");
}
#endif

enum {
    kpidPath = 3,
    kpidIsDir = 4,
    kpidSize = 7,
    kpidPackSize = 8,
    kpidMTime = 14,
    kpidCTime = 15,
    kpidATime = 16,
    kpidEncrypted = 29,
    kpidName = 0,
    kpidExtension = 12,
    kpidClassID = 16,
    kpidUpdate = 25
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

struct IUnknownCompat {
    virtual ~IUnknownCompat() = default;
    virtual HRESULT QueryInterface(REFIID iid, void** outObject) = 0;
    virtual ULONG AddRef() = 0;
    virtual ULONG Release() = 0;
};

struct ISequentialInStream : public IUnknownCompat {
    virtual HRESULT Read(void* data, UInt32 size, UInt32* processedSize) = 0;
};

struct ISequentialOutStream : public IUnknownCompat {
    virtual HRESULT Write(const void* data, UInt32 size, UInt32* processedSize) = 0;
};

struct IInStream : public ISequentialInStream {
    virtual HRESULT Seek(int64_t offset, UInt32 seekOrigin, uint64_t* newPosition) = 0;
};

struct IOutStream : public ISequentialOutStream {
    virtual HRESULT Seek(int64_t offset, UInt32 seekOrigin, uint64_t* newPosition) = 0;
    virtual HRESULT SetSize(uint64_t newSize) = 0;
};

struct IArchiveOpenCallback : public IUnknownCompat {
    virtual HRESULT SetTotal(const uint64_t* files, const uint64_t* bytes) = 0;
    virtual HRESULT SetCompleted(const uint64_t* files, const uint64_t* bytes) = 0;
};

struct IArchiveExtractCallback : public IUnknownCompat {
    virtual HRESULT SetTotal(uint64_t total) = 0;
    virtual HRESULT SetCompleted(const uint64_t* completeValue) = 0;
    virtual HRESULT GetStream(UInt32 index, ISequentialOutStream** outStream, Int32 askExtractMode) = 0;
    virtual HRESULT PrepareOperation(Int32 askExtractMode) = 0;
    virtual HRESULT SetOperationResult(Int32 opResult) = 0;
};

struct IArchiveUpdateCallback : public IUnknownCompat {
    virtual HRESULT SetTotal(uint64_t total) = 0;
    virtual HRESULT SetCompleted(const uint64_t* completeValue) = 0;
    virtual HRESULT GetUpdateItemInfo(UInt32 index, Int32* newData, Int32* newProperties, UInt32* indexInArchive) = 0;
    virtual HRESULT GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) = 0;
    virtual HRESULT GetStream(UInt32 index, ISequentialInStream** inStream) = 0;
    virtual HRESULT SetOperationResult(Int32 opResult) = 0;
};

struct IInArchive : public IUnknownCompat {
    virtual HRESULT Open(IInStream* stream, const uint64_t* maxCheckStartPosition, IArchiveOpenCallback* openCallback) = 0;
    virtual HRESULT Close() = 0;
    virtual HRESULT GetNumberOfItems(UInt32* numItems) = 0;
    virtual HRESULT GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) = 0;
    virtual HRESULT Extract(const UInt32* indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback* extractCallback) = 0;
    virtual HRESULT GetArchiveProperty(PROPID propID, PROPVARIANT* value) = 0;
    virtual HRESULT GetNumberOfProperties(UInt32* numProps) = 0;
    virtual HRESULT GetPropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) = 0;
    virtual HRESULT GetNumberOfArchiveProperties(UInt32* numProps) = 0;
    virtual HRESULT GetArchivePropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) = 0;
};

struct IOutArchive : public IUnknownCompat {
    virtual HRESULT UpdateItems(ISequentialOutStream* outStream, UInt32 numItems, IArchiveUpdateCallback* updateCallback) = 0;
    virtual HRESULT GetFileTimeType(UInt32* type) = 0;
};
