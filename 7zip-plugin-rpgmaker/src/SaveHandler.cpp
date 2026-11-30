#include "SaveHandler.h"
#include <algorithm>
#include <cctype>
#include <cstring>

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
    std::string out;
    if (!ws) return out;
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

std::wstring WideFromUtf8(const std::string& s) {
    std::wstring out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp;
        int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { out.push_back(static_cast<wchar_t>(c)); ++i; continue; }
        if (i + static_cast<size_t>(extra) >= s.size() + (extra == 0 ? 1u : 0u) && extra != 0) { out.push_back(static_cast<wchar_t>(c)); ++i; continue; }
        for (int k = 1; k <= extra; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + static_cast<size_t>(k)]) & 0x3F);
        i += static_cast<size_t>(extra) + 1;
        if (sizeof(wchar_t) == 2 && cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<wchar_t>(cp));
        }
    }
    return out;
}

// File name of the archive being opened (7-Zip offers it through IArchiveOpenVolumeCallback).
std::string QueryArchiveFileName(IArchiveOpenCallback* cb) {
    std::string name;
    if (!cb) return name;
    IArchiveOpenVolumeCallback* vol = nullptr;
    if (cb->QueryInterface(IID_IArchiveOpenVolumeCallbackLocal, reinterpret_cast<void**>(&vol)) != S_OK || !vol) return name;
    PROPVARIANT p{};
    if (vol->GetProperty(kpidName, &p) == S_OK && p.vt == VT_BSTR && p.bstrVal) name = NarrowFromWide(p.bstrVal);
    ClearPropVariant(&p);
    vol->Release();
    return name;
}

void SplitName(const std::string& fullName, const char* defaultStem, const char* defaultExt, std::string& stem, std::string& ext) {
    std::string n = fullName;
    size_t slash = n.find_last_of("/\\");
    if (slash != std::string::npos) n.erase(0, slash + 1);
    size_t dot = n.find_last_of('.');
    if (n.empty()) { stem = defaultStem; ext = defaultExt; return; }
    if (dot == std::string::npos || dot == 0) { stem = n; ext = defaultExt; return; }
    stem = n.substr(0, dot);
    ext = n.substr(dot + 1);
}

const char* DefaultExt(SaveKind k) {
    switch (k) {
        case SaveKind::MvLzString: return "rpgsave";
        case SaveKind::MzZlib: return "rmmzsave";
        default: return "rvdata2";
    }
}

} // namespace

CRpgSaveHandler::CRpgSaveHandler(SaveKind kind) noexcept : _kind(kind) {}

HRESULT CRpgSaveHandler::QueryInterface(REFIID iid, void** outObject) noexcept {
    if (!outObject) return E_INVALIDARG;
    *outObject = nullptr;
    if (GuidEquals(iid, IID_IInArchiveLocal)) { *outObject = static_cast<IInArchive*>(this); AddRef(); return S_OK; }
    if (GuidEquals(iid, IID_IOutArchiveLocal)) { *outObject = static_cast<IOutArchive*>(this); AddRef(); return S_OK; }
    return E_NOINTERFACE;
}

ULONG CRpgSaveHandler::AddRef() noexcept { return _refCount.fetch_add(1, std::memory_order_relaxed) + 1; }

ULONG CRpgSaveHandler::Release() noexcept {
    ULONG next = _refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (next == 0) delete this;
    return next;
}

HRESULT CRpgSaveHandler::Open(IInStream* stream, const UInt64* /*maxCheckStartPosition*/, IArchiveOpenCallback* openCallback) noexcept {
    if (!stream) return E_INVALIDARG;
    try {
        Close();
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
        if (buf.empty()) return S_FALSE;

        std::string stem, ext;
        SplitName(QueryArchiveFileName(openCallback), "save", DefaultExt(_kind), stem, ext);
        if (!_archive.Open(_kind, std::move(buf), stem, ext)) return S_FALSE; // not a save of this kind
        _opened = true;
        return S_OK;
    } catch (...) {
        return E_OUTOFMEMORY;
    }
}

HRESULT CRpgSaveHandler::Close() noexcept {
    _opened = false;
    _archive = SaveArchive();
    return S_OK;
}

HRESULT CRpgSaveHandler::GetNumberOfItems(UInt32* numItems) noexcept {
    if (!numItems) return E_INVALIDARG;
    *numItems = static_cast<UInt32>(ItemCount());
    return S_OK;
}

HRESULT CRpgSaveHandler::GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) noexcept {
    if (!value) return E_INVALIDARG;
    ClearPropVariant(value);
    if (index >= ItemCount()) return E_INVALIDARG;
    const bool isJson = (index == 1);
    switch (propID) {
        case kpidPath: {
            std::wstring w = WideFromUtf8(isJson ? _archive.jsonName : _archive.directName);
            value->vt = VT_BSTR;
            value->bstrVal = AllocBstr(w.c_str());
            return S_OK;
        }
        case kpidIsDir:
            value->vt = VT_BOOL;
            value->iVal = 0;
            return S_OK;
        case kpidSize:
            AssignPropU64(value, isJson ? _archive.json.size() : _archive.raw.size());
            return S_OK;
        case kpidPackSize:
            if (!isJson) AssignPropU64(value, _archive.raw.size());
            return S_OK;
        default:
            return S_OK;
    }
}

HRESULT CRpgSaveHandler::Extract(const UInt32* indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback* extractCallback) noexcept {
    if (!extractCallback) return E_INVALIDARG;
    const UInt32 count = static_cast<UInt32>(ItemCount());
    if (numItems == 0xFFFFFFFFu) numItems = count;

    UInt64 totalSize = 0;
    for (UInt32 i = 0; i < numItems; ++i) {
        UInt32 idx = indices ? indices[i] : i;
        if (idx < count) totalSize += (idx == 1) ? _archive.json.size() : _archive.raw.size();
    }
    extractCallback->SetTotal(totalSize);

    UInt64 completed = 0;
    for (UInt32 i = 0; i < numItems; ++i) {
        UInt32 idx = indices ? indices[i] : i;
        if (idx >= count) continue;
        const std::vector<uint8_t>& payload = (idx == 1) ? _archive.json : _archive.raw;

        ISequentialOutStream* outStream = nullptr;
        Int32 askMode = testMode ? kAskTestVal : kAskExtractVal;
        HRESULT hr = extractCallback->GetStream(idx, &outStream, askMode);
        if (hr != S_OK) return hr;
        extractCallback->PrepareOperation(askMode);

        if (!testMode && outStream && !payload.empty()) {
            size_t offset = 0;
            while (offset < payload.size()) {
                UInt32 toWrite = static_cast<UInt32>(std::min<size_t>(payload.size() - offset, 65536u));
                UInt32 written = 0;
                hr = outStream->Write(payload.data() + offset, toWrite, &written);
                if (hr != S_OK || written == 0) break;
                offset += written;
            }
        }
        if (outStream) outStream->Release();

        completed += payload.size();
        extractCallback->SetCompleted(&completed);
        extractCallback->SetOperationResult(kOpOkVal);
    }
    return S_OK;
}

HRESULT CRpgSaveHandler::GetArchiveProperty(PROPID /*propID*/, PROPVARIANT* value) noexcept {
    if (!value) return E_INVALIDARG;
    ClearPropVariant(value);
    return S_OK;
}

HRESULT CRpgSaveHandler::GetNumberOfProperties(UInt32* numProps) noexcept {
    if (!numProps) return E_INVALIDARG;
    *numProps = 4;
    return S_OK;
}

HRESULT CRpgSaveHandler::GetPropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) noexcept {
    if (!name || !propID || !varType) return E_INVALIDARG;
    static const PROPID kProps[4] = {kpidPath, kpidIsDir, kpidSize, kpidPackSize};
    static const VARTYPE kTypes[4] = {VT_BSTR, VT_BOOL, VT_UI8, VT_UI8};
    static const wchar_t* const kNames[4] = {L"Path", L"Folder", L"Size", L"Packed Size"};
    if (index >= 4) return E_INVALIDARG;
    *propID = kProps[index];
    *varType = kTypes[index];
    *name = AllocBstr(kNames[index]);
    return S_OK;
}

HRESULT CRpgSaveHandler::GetNumberOfArchiveProperties(UInt32* numProps) noexcept {
    if (!numProps) return E_INVALIDARG;
    *numProps = 0;
    return S_OK;
}

HRESULT CRpgSaveHandler::GetArchivePropertyInfo(UInt32 /*index*/, BSTR* /*name*/, PROPID* /*propID*/, VARTYPE* /*varType*/) noexcept {
    return E_INVALIDARG;
}

HRESULT CRpgSaveHandler::UpdateItems(ISequentialOutStream* outStream, UInt32 numItems, IArchiveUpdateCallback* updateCallback) noexcept {
    if (!outStream || !updateCallback) return E_INVALIDARG;
    try {
        updateCallback->SetTotal(numItems);
        std::vector<SaveUpdateEntry> entries;
        for (UInt32 i = 0; i < numItems; ++i) {
            Int32 newData = 1, newProps = 1;
            UInt32 idxInArchive = 0xFFFFFFFFu;
            updateCallback->GetUpdateItemInfo(i, &newData, &newProps, &idxInArchive);

            SaveUpdateEntry e;
            e.newData = (newData != 0);
            if (!e.newData && idxInArchive < ItemCount()) {
                e.path = (idxInArchive == 1) ? _archive.jsonName : _archive.directName; // unchanged item of this archive
            } else {
                PROPVARIANT pathProp{};
                updateCallback->GetProperty(i, kpidPath, &pathProp);
                e.path = (pathProp.vt == VT_BSTR && pathProp.bstrVal) ? NarrowFromWide(pathProp.bstrVal) : std::string("item");
                ClearPropVariant(&pathProp);

                ISequentialInStream* inStream = nullptr;
                HRESULT hr = updateCallback->GetStream(i, &inStream);
                if (hr == S_OK && inStream) {
                    uint8_t chunk[65536];
                    while (true) {
                        UInt32 readBytes = 0;
                        HRESULT rhr = inStream->Read(chunk, sizeof(chunk), &readBytes);
                        if (rhr != S_OK || readBytes == 0) break;
                        e.bytes.insert(e.bytes.end(), chunk, chunk + readBytes);
                    }
                    inStream->Release();
                }
            }
            entries.push_back(std::move(e));
            UInt64 done = i + 1;
            updateCallback->SetCompleted(&done);
        }

        std::vector<uint8_t> packed;
        std::string err;
        if (!SaveCodec::ApplyUpdate(_kind, _opened ? &_archive.raw : nullptr, entries, packed, &err)) {
            updateCallback->SetOperationResult(kOpDataErrorVal); // e.g. the edited .json is not valid
            return E_FAIL;
        }
        size_t offset = 0;
        while (offset < packed.size()) {
            UInt32 toWrite = static_cast<UInt32>(std::min<size_t>(packed.size() - offset, 65536u));
            UInt32 written = 0;
            HRESULT whr = outStream->Write(packed.data() + offset, toWrite, &written);
            if (whr != S_OK || written == 0) return E_FAIL;
            offset += written;
        }
        for (UInt32 i = 0; i < numItems; ++i) updateCallback->SetOperationResult(kOpOkVal);
        return S_OK;
    } catch (...) {
        return E_OUTOFMEMORY;
    }
}

HRESULT CRpgSaveHandler::GetFileTimeType(UInt32* type) noexcept {
    if (!type) return E_INVALIDARG;
    *type = 0; // kWindowsTime
    return S_OK;
}

} // namespace RpgMakerPlugin
