#include "ArchiveHandler.h"
#include <algorithm>
#include <cctype>
#include <set>
#include <chrono>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif

namespace RpgMakerPlugin {

namespace {

#if HAS_SEVENZIP_SDK
constexpr Int32 kAskExtractVal = NArchive::NExtract::NAskMode::kExtract;
constexpr Int32 kAskTestVal    = NArchive::NExtract::NAskMode::kTest;
constexpr Int32 kOpOkVal       = NArchive::NExtract::NOperationResult::kOK;
constexpr Int32 kOpDataErrorVal = NArchive::NExtract::NOperationResult::kDataError;
#else
constexpr Int32 kAskExtractVal = kRpgAskExtract;
constexpr Int32 kAskTestVal    = kRpgAskTest;
constexpr Int32 kOpOkVal       = kRpgOpOK;
constexpr Int32 kOpDataErrorVal = kRpgOpDataError;
#endif

std::string NarrowFromWide(const wchar_t* ws) {
    if (!ws) return {};
    std::string out;
    while (*ws) {
        uint32_t cp = static_cast<uint32_t>(*ws++);
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp < 0xDC00 && *ws >= 0xDC00 && *ws < 0xE000) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<uint32_t>(*ws++) - 0xDC00);
        }
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) { out.push_back(static_cast<char>(0xC0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) { out.push_back(static_cast<char>(0xE0 | (cp >> 12))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else { out.push_back(static_cast<char>(0xF0 | (cp >> 18))); out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
    }
    return out;
}

FILETIME FileTimeFromU64(uint64_t ft) noexcept {
    FILETIME out{};
    out.dwLowDateTime = static_cast<uint32_t>(ft & 0xFFFFFFFFu);
    out.dwHighDateTime = static_cast<uint32_t>((ft >> 32) & 0xFFFFFFFFu);
    return out;
}

uint64_t U64FromFileTime(const FILETIME& ft) noexcept {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

uint64_t CurrentWindowsFileTime() noexcept {
#ifdef _WIN32
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    return U64FromFileTime(ft);
#else
    using namespace std::chrono;
    auto now = system_clock::now();
    auto secs = duration_cast<seconds>(now.time_since_epoch()).count();
    constexpr uint64_t kEpochDiff100Ns = 116444736000000000ULL;
    return static_cast<uint64_t>(secs) * 10000000ULL + kEpochDiff100Ns;
#endif
}

bool EndsWithIgnoreCase(const std::string& s, const char* suffix) {
    size_t n = std::strlen(suffix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        char a = static_cast<char>(std::tolower(static_cast<unsigned char>(s[s.size() - n + i])));
        char b = static_cast<char>(std::tolower(static_cast<unsigned char>(suffix[i])));
        if (a != b) return false;
    }
    return true;
}

void SetPropU64(PROPVARIANT* value, uint64_t v) noexcept {
    AssignPropU64(value, v);
}

void SetPropFileTime(PROPVARIANT* value, uint64_t ft) noexcept {
    value->vt = VT_FILETIME;
    value->filetime = FileTimeFromU64(ft);
}

void SetPropString(PROPVARIANT* value, const wchar_t* s) noexcept {
    value->vt = VT_BSTR;
    value->bstrVal = AllocBstr(s);
}

} // namespace

CRpgArchiveHandler::CRpgArchiveHandler(RgssVersion version) noexcept : _version(version) {}

HRESULT CRpgArchiveHandler::QueryInterface(REFIID iid, void** outObject) noexcept {
    if (!outObject) return E_INVALIDARG;
    *outObject = nullptr;
    if (GuidEquals(iid, IID_IInArchiveLocal)) {
        *outObject = static_cast<IInArchive*>(this);
        AddRef();
        return S_OK;
    }
    if (GuidEquals(iid, IID_IOutArchiveLocal)) {
        *outObject = static_cast<IOutArchive*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

ULONG CRpgArchiveHandler::AddRef() noexcept {
    return _refCount.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG CRpgArchiveHandler::Release() noexcept {
    ULONG next = _refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (next == 0) {
        delete this;
    }
    return next;
}

void CRpgArchiveHandler::RefreshListing() {
    _listing = _container.BuildVirtualListing();
}

HRESULT CRpgArchiveHandler::Open(IInStream* stream, const UInt64* /*maxCheckStartPosition*/, IArchiveOpenCallback* /*openCallback*/) noexcept {
    if (!stream) return E_INVALIDARG;
    try {
        Close();

        if (_archiveFileTime == 0) {
            _archiveFileTime = CurrentWindowsFileTime();
        }

        UInt64 startPos = 0;
        stream->Seek(0, 0, &startPos);

        std::vector<uint8_t> buf;
        uint8_t chunk[65536];
        while (true) {
            UInt32 readBytes = 0;
            HRESULT hr = stream->Read(chunk, sizeof(chunk), &readBytes);
            if (hr != S_OK) return hr;
            if (readBytes == 0) break;
            buf.insert(buf.end(), chunk, chunk + readBytes);
        }

        if (buf.size() < 8) return S_FALSE;
        RgssVersion hdrVer{};
        if (!RgssContainer::DetectVersionFromHeader(buf.data(), hdrVer)) return S_FALSE;
        const bool wantV3 = (_version == RgssVersion::Rgss3);
        if (wantV3 != (hdrVer == RgssVersion::Rgss3)) return S_FALSE;

        if (!_container.ParseFromBytes(buf.data(), buf.size(), _version, _archiveFileTime)) {
            return S_FALSE;
        }
        _version = _container.version();
        RefreshListing();
        return S_OK;
    } catch (...) {
        return E_OUTOFMEMORY;
    }
}

HRESULT CRpgArchiveHandler::Close() noexcept {
    _listing.clear();
    _container = RgssContainer();
    _container.setVersion(_version);
    return S_OK;
}

HRESULT CRpgArchiveHandler::GetNumberOfItems(UInt32* numItems) noexcept {
    if (!numItems) return E_INVALIDARG;
    *numItems = static_cast<UInt32>(_listing.size());
    return S_OK;
}

HRESULT CRpgArchiveHandler::GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) noexcept {
    if (!value) return E_INVALIDARG;
    ClearPropVariant(value);
    if (index >= _listing.size()) return E_INVALIDARG;

    const VirtualListingItem& item = _listing[index];
    switch (propID) {
        case kpidPath:
            SetPropString(value, item.displayPath.c_str());
            return S_OK;
        case kpidIsDir:
            value->vt = VT_BOOL;
            value->iVal = 0;
            return S_OK;
        case kpidSize:
            SetPropU64(value, item.size);
            return S_OK;
        case kpidPackSize:
            SetPropU64(value, item.packSize);
            return S_OK;
        case kpidMTime:
        case kpidCTime:
        case kpidATime:
            if (item.fileTime != 0) {
                SetPropFileTime(value, item.fileTime);
            }
            return S_OK;
        case kpidEncrypted:
            value->vt = VT_BOOL;
            value->iVal = item.isDecryptedView ? 0 : -1;
            return S_OK;
        default:
            return S_OK;
    }
}

HRESULT CRpgArchiveHandler::Extract(const UInt32* indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback* extractCallback) noexcept {
    if (!extractCallback) return E_INVALIDARG;

    if (numItems == 0xFFFFFFFFu) {
        numItems = static_cast<UInt32>(_listing.size());
    }

    UInt64 totalSize = 0;
    for (UInt32 i = 0; i < numItems; ++i) {
        UInt32 idx = indices ? indices[i] : i;
        if (idx < _listing.size()) totalSize += _listing[idx].size;
    }
    extractCallback->SetTotal(totalSize);

    UInt64 completed = 0;
    for (UInt32 i = 0; i < numItems; ++i) {
        UInt32 idx = indices ? indices[i] : i;
        if (idx >= _listing.size()) continue;
        const VirtualListingItem& item = _listing[idx];

        ISequentialOutStream* outStream = nullptr;
        Int32 askMode = testMode ? kAskTestVal : kAskExtractVal;
        HRESULT hr = extractCallback->GetStream(idx, &outStream, askMode);
        if (hr != S_OK) return hr;

        extractCallback->PrepareOperation(askMode);

        if (!testMode && outStream && item.payloadPtr && !item.payloadPtr->empty()) {
            size_t offset = 0;
            const size_t total = item.payloadPtr->size();
            while (offset < total) {
                UInt32 toWrite = static_cast<UInt32>(std::min<size_t>(total - offset, 65536u));
                UInt32 written = 0;
                hr = outStream->Write(item.payloadPtr->data() + offset, toWrite, &written);
                if (hr != S_OK || written == 0) break;
                offset += written;
            }
        }
        if (outStream) outStream->Release();

        completed += item.size;
        extractCallback->SetCompleted(&completed);
        extractCallback->SetOperationResult(kOpOkVal);
    }

    return S_OK;
}

HRESULT CRpgArchiveHandler::GetArchiveProperty(PROPID propID, PROPVARIANT* value) noexcept {
    if (!value) return E_INVALIDARG;
    ClearPropVariant(value);
    if ((propID == kpidMTime || propID == kpidCTime || propID == kpidATime) && _archiveFileTime != 0) {
        SetPropFileTime(value, _archiveFileTime);
    }
    return S_OK;
}

HRESULT CRpgArchiveHandler::GetNumberOfProperties(UInt32* numProps) noexcept {
    if (!numProps) return E_INVALIDARG;
    *numProps = 6;
    return S_OK;
}

HRESULT CRpgArchiveHandler::GetPropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) noexcept {
    if (!name || !propID || !varType) return E_INVALIDARG;
    static const PROPID kProps[6] = {kpidPath, kpidIsDir, kpidSize, kpidPackSize, kpidMTime, kpidEncrypted};
    static const VARTYPE kTypes[6] = {VT_BSTR, VT_BOOL, VT_UI8, VT_UI8, VT_FILETIME, VT_BOOL};
    static const wchar_t* const kNames[6] = {L"Path", L"Folder", L"Size", L"Packed Size", L"Modified", L"Encrypted"};
    if (index >= 6) return E_INVALIDARG;
    *propID = kProps[index];
    *varType = kTypes[index];
    *name = AllocBstr(kNames[index]);
    return S_OK;
}

HRESULT CRpgArchiveHandler::GetNumberOfArchiveProperties(UInt32* numProps) noexcept {
    if (!numProps) return E_INVALIDARG;
    *numProps = 0;
    return S_OK;
}

HRESULT CRpgArchiveHandler::GetArchivePropertyInfo(UInt32 /*index*/, BSTR* /*name*/, PROPID* /*propID*/, VARTYPE* /*varType*/) noexcept {
    return E_INVALIDARG;
}

HRESULT CRpgArchiveHandler::UpdateItems(ISequentialOutStream* outStream, UInt32 numItems, IArchiveUpdateCallback* updateCallback) noexcept {
    if (!outStream || !updateCallback) return E_INVALIDARG;

    try {
        if (_archiveFileTime == 0) {
            _archiveFileTime = CurrentWindowsFileTime();
        }
        updateCallback->SetTotal(numItems);
        std::set<std::string> keep; // rawPath of every pair that is part of the new archive
        for (UInt32 i = 0; i < numItems; ++i) {
            Int32 newData = 1, newProps = 1;
            UInt32 idxInArchive = 0xFFFFFFFFu;
            updateCallback->GetUpdateItemInfo(i, &newData, &newProps, &idxInArchive);

            PROPVARIANT pathProp{};
            updateCallback->GetProperty(i, kpidPath, &pathProp);
            std::string itemPath = (pathProp.vt == VT_BSTR && pathProp.bstrVal)
                ? NarrowFromWide(pathProp.bstrVal)
                : ("item_" + std::to_string(i));
            ClearPropVariant(&pathProp);

            PROPVARIANT mtimeProp{};
            updateCallback->GetProperty(i, kpidMTime, &mtimeProp);
            uint64_t ft = (mtimeProp.vt == VT_FILETIME && U64FromFileTime(mtimeProp.filetime) != 0)
                ? U64FromFileTime(mtimeProp.filetime)
                : _archiveFileTime;
            ClearPropVariant(&mtimeProp);

            if (newData == 0 && idxInArchive < _listing.size()) {
                // Keep existing entry untouched (e.g. when 7-Zip iterates unchanged items during update)
                keep.insert(_listing[idxInArchive].canonicalPath);
                UInt64 done = i + 1;
                updateCallback->SetCompleted(&done);
                updateCallback->SetOperationResult(kOpOkVal);
                continue;
            }

            ISequentialInStream* inStream = nullptr;
            HRESULT hr = updateCallback->GetStream(i, &inStream);
            std::vector<uint8_t> bytes;
            if (hr == S_OK && inStream) {
                uint8_t chunk[65536];
                while (true) {
                    UInt32 readBytes = 0;
                    HRESULT rhr = inStream->Read(chunk, sizeof(chunk), &readBytes);
                    if (rhr != S_OK || readBytes == 0) break;
                    bytes.insert(bytes.end(), chunk, chunk + readBytes);
                }
                inStream->Release();
            }

            if (EndsWithIgnoreCase(itemPath, ".json") || _container.HasUnderscoreTwinForCleanPath(itemPath)) {
                std::string convError;
                if (!_container.UpsertFromDecrypted(itemPath, bytes, ft, &convError)) {
                    updateCallback->SetOperationResult(kOpDataErrorVal); // e.g. invalid JSON: abort, archive untouched
                    return E_FAIL;
                }
            } else {
                _container.UpsertFromRaw(itemPath, bytes, ft);
            }
            keep.insert(_container.OwningRawPath(itemPath));

            UInt64 done = i + 1;
            updateCallback->SetCompleted(&done);
            updateCallback->SetOperationResult(kOpOkVal);
        }

        _container.RetainOnly(keep); // items missing from the update list were deleted
        std::vector<uint8_t> packed = _container.SerializeToBytes(_version, 0);
        size_t offset = 0;
        while (offset < packed.size()) {
            UInt32 toWrite = static_cast<UInt32>(std::min<size_t>(packed.size() - offset, 65536u));
            UInt32 written = 0;
            HRESULT whr = outStream->Write(packed.data() + offset, toWrite, &written);
            if (whr != S_OK || written == 0) return E_FAIL;
            offset += written;
        }

        RefreshListing();
        return S_OK;
    } catch (...) {
        return E_OUTOFMEMORY;
    }
}

HRESULT CRpgArchiveHandler::GetFileTimeType(UInt32* type) noexcept {
    if (!type) return E_INVALIDARG;
    *type = 0; // kWindowsTime
    return S_OK;
}

} // namespace RpgMakerPlugin
