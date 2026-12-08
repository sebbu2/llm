#pragma once
#include <cstdint>

#ifdef _WIN32
  #include <windows.h>
  #include <unknwn.h>
  #include <oleauto.h>
#else
  // Compatibilité basique pour compilation Linux/macOS (7zz)
  typedef int32_t HRESULT;
  typedef uint32_t ULONG;
  typedef int32_t LONG;
  typedef uint32_t DWORD;
  typedef uint16_t WORD;
  typedef uint8_t BYTE;
  typedef wchar_t WCHAR;
  typedef WCHAR* BSTR;
  typedef struct { uint32_t Data1; uint16_t Data2; uint16_t Data3; uint8_t Data4[8]; } GUID;
  typedef const GUID& REFIID;
  #define S_OK ((HRESULT)0L)
  #define S_FALSE ((HRESULT)1L)
  #define E_NOINTERFACE ((HRESULT)0x80004002L)
  #define E_NOTIMPL ((HRESULT)0x80004001L)
  #define E_FAIL ((HRESULT)0x80004005L)
  #define E_INVALIDARG ((HRESULT)0x80070057L)
  #define E_OUTOFMEMORY ((HRESULT)0x8007000EL)
  #define E_ABORT ((HRESULT)0x80004004L)
  #define STDMETHODCALLTYPE
  struct IUnknown {
      virtual HRESULT QueryInterface(REFIID riid, void** ppvObject) = 0;
      virtual ULONG AddRef() = 0;
      virtual ULONG Release() = 0;
      virtual ~IUnknown() = default;
  };
  struct PROPVARIANT {
      uint16_t vt;
      uint16_t wReserved1, wReserved2, wReserved3;
      union {
          int64_t hVal;
          uint64_t uhVal;
          int32_t lVal;
          uint32_t ulVal;
          int16_t boolVal;
          BSTR bstrVal;
      };
  };
  enum { VT_EMPTY = 0, VT_UI4 = 19, VT_UI8 = 21, VT_BSTR = 8, VT_BOOL = 11 };
  #define VARIANT_TRUE ((int16_t)-1)
  #define VARIANT_FALSE ((int16_t)0)
#endif

// GUIDs officiels 7-Zip
// {23170F69-40C1-278A-0000-000600600000} -> IInArchive
static constexpr GUID IID_IInArchive = { 0x23170F69, 0x40C1, 0x278A, { 0x00, 0x00, 0x00, 0x06, 0x00, 0x60, 0x00, 0x00 } };
// {23170F69-40C1-278A-0000-000300010000} -> ISequentialInStream
static constexpr GUID IID_ISequentialInStream = { 0x23170F69, 0x40C1, 0x278A, { 0x00, 0x00, 0x00, 0x03, 0x00, 0x01, 0x00, 0x00 } };
// {23170F69-40C1-278A-0000-000300030000} -> IInStream
static constexpr GUID IID_IInStream = { 0x23170F69, 0x40C1, 0x278A, { 0x00, 0x00, 0x00, 0x03, 0x00, 0x03, 0x00, 0x00 } };
// {23170F69-40C1-278A-0000-000500100000} -> ICryptoGetTextPassword
static constexpr GUID IID_ICryptoGetTextPassword = { 0x23170F69, 0x40C1, 0x278A, { 0x00, 0x00, 0x00, 0x05, 0x00, 0x10, 0x00, 0x00 } };
// {23170F69-40C1-278A-1000-000110510000} -> CLSID Format Handler QSP (ID personnalisé 0x51)
static constexpr GUID CLSID_CFormatQsp = { 0x23170F69, 0x40C1, 0x278A, { 0x10, 0x00, 0x00, 0x01, 0x10, 0x51, 0x00, 0x00 } };

enum {
    kpidPath = 3,
    kpidIsDir = 6,
    kpidSize = 7,
    kpidPackSize = 8,
    kpidEncrypted = 9,
    kpidComment = 16
};

namespace NArchive {
    namespace NHandlerPropID {
        enum {
            kName = 0,
            kClassID,
            kExtension,
            kAddExtension,
            kUpdate,
            kKeepName,
            kSignature,
            kMultiSignature,
            kSignatureOffset,
            kAltStreams,
            kNtSecure,
            kFlags
        };
    }
    namespace NExtract {
        namespace NAskMode {
            enum { kExtract = 0, kTest, kSkip };
        }
        namespace NOperationResult {
            enum { kOK = 0, kUnsupportedMethod, kDataError, kCRCError, kUnavailable, kUnexpectedEnd, kDataAfterEnd, kIsNotArc, kHeadersError, kWrongPassword };
        }
    }
}

struct ISequentialInStream : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Read(void* data, uint32_t size, uint32_t* processedSize) = 0;
};

struct IInStream : public ISequentialInStream {
    virtual HRESULT STDMETHODCALLTYPE Seek(int64_t offset, uint32_t seekOrigin, uint64_t* newPosition) = 0;
};

struct ISequentialOutStream : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Write(const void* data, uint32_t size, uint32_t* processedSize) = 0;
};

struct IProgress : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetTotal(uint64_t total) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const uint64_t* completeValue) = 0;
};

struct IArchiveOpenCallback : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetTotal(const uint64_t* files, const uint64_t* bytes) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const uint64_t* files, const uint64_t* bytes) = 0;
};

struct IArchiveExtractCallback : public IProgress {
    virtual HRESULT STDMETHODCALLTYPE GetStream(uint32_t index, ISequentialOutStream** outStream, int32_t askExtractMode) = 0;
    virtual HRESULT STDMETHODCALLTYPE PrepareOperation(int32_t askExtractMode) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetOperationResult(int32_t opRes) = 0;
};

struct ICryptoGetTextPassword : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* password) = 0;
};

struct IInArchive : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Open(IInStream* stream, const uint64_t* maxCheckStartPosition, IArchiveOpenCallback* openCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfItems(uint32_t* numItems) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(uint32_t index, uint32_t propID, PROPVARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Extract(const uint32_t* indices, uint32_t numItems, int32_t testMode, IArchiveExtractCallback* extractCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetArchiveProperty(uint32_t propID, PROPVARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfProperties(uint32_t* numProps) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyInfo(uint32_t index, BSTR* name, uint32_t* propID, uint16_t* varType) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfArchiveProperties(uint32_t* numProps) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetArchivePropertyInfo(uint32_t index, BSTR* name, uint32_t* propID, uint16_t* varType) = 0;
};
