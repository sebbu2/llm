// PckHandler.cpp -- Godot PCK (read-only) handler for 7-Zip.
// Depends only on the 7-Zip SDK *headers* (no 7-Zip .cpp helper is needed).
//
// PCK layout (little endian):
//   u32 "GDPC" | u32 pack_version | u32 ver_major | u32 ver_minor | u32 ver_patch
//   [pack_version >= 2]  u32 pack_flags | u64 file_base
//   16 x u32 reserved
//   u32 file_count
//   file_count x { u32 len | char path[len] (NUL padded) | u64 offset | u64 size |
//                  u8 md5[16] | [pack_version >= 2] u32 file_flags }
//   file data at (file_base + offset)

#include "Common/MyWindows.h"
#include "Common/MyCom.h"

#include "Archive/IArchive.h"

#include "PckHandler.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#define PCK_TRY(x) { const HRESULT pck_hr_ = (x); if (pck_hr_ != S_OK) return pck_hr_; }

namespace {

const UInt32 kMagic = 0x43504447; // "GDPC"
const UInt32 kMaxVersion = 3;
const UInt32 kDirEncrypted = 1;  // pack_flags
const UInt32 kFileEncrypted = 1; // file_flags
const UInt32 kFileRemoval = 2;   // file_flags (patch pack: file removed)

inline UInt32 Le32(const Byte *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((UInt32)p[3] << 24); }
inline UInt64 Le64(const Byte *p) { return Le32(p) | ((UInt64)Le32(p + 4) << 32); }

// Minimal UTF-8 -> UTF-16 decoder (invalid sequences make it fail).
bool Utf8ToWide(const std::string &s, std::wstring &out)
{
    out.clear();
    size_t i = 0;
    while (i < s.size())
    {
        unsigned char c = (unsigned char)s[i++];
        UInt32 cp;
        int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else return false;
        while (extra--)
        {
            if (i >= s.size() || ((unsigned char)s[i] & 0xC0) != 0x80)
                return false;
            cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
        }
        if (cp > 0x10FFFF)
            return false;
        if (sizeof(wchar_t) == 2 && cp > 0xFFFF)
        {
            cp -= 0x10000;
            out.push_back((wchar_t)(0xD800 + (cp >> 10)));
            out.push_back((wchar_t)(0xDC00 + (cp & 0x3FF)));
        }
        else
            out.push_back((wchar_t)cp);
    }
    return true;
}

struct Item
{
    std::wstring name;
    UInt64 offset;
    UInt64 size;
    UInt32 flags;
};

// Buffered sequential reader (the directory is made of many tiny fields).
class Reader
{
    IInStream *_stream;
    std::vector<Byte> _buf;
    size_t _pos, _len;
public:
    explicit Reader(IInStream *s) : _stream(s), _buf(1 << 16), _pos(0), _len(0) {}

    HRESULT Read(void *data, size_t size)
    {
        Byte *p = (Byte *)data;
        while (size != 0)
        {
            if (_pos == _len)
            {
                UInt32 n = 0;
                PCK_TRY(_stream->Read(_buf.data(), (UInt32)_buf.size(), &n))
                if (n == 0)
                    return S_FALSE;
                _pos = 0;
                _len = n;
            }
            size_t cur = std::min(_len - _pos, size);
            std::memcpy(p, _buf.data() + _pos, cur);
            _pos += cur;
            p += cur;
            size -= cur;
        }
        return S_OK;
    }
    HRESULT Read32(UInt32 &v) { Byte b[4]; PCK_TRY(Read(b, 4)) v = Le32(b); return S_OK; }
    HRESULT Read64(UInt64 &v) { Byte b[8]; PCK_TRY(Read(b, 8)) v = Le64(b); return S_OK; }
};

HRESULT WriteFull(ISequentialOutStream *s, const Byte *p, size_t size)
{
    while (size != 0)
    {
        UInt32 chunk = (UInt32)std::min<size_t>(size, 1u << 30);
        UInt32 done = 0;
        PCK_TRY(s->Write(p, chunk, &done))
        if (done == 0)
            return E_FAIL;
        p += done;
        size -= done;
    }
    return S_OK;
}

} // namespace

Z7_CLASS_IMP_COM_1(CHandler, IInArchive)
    std::vector<Item> _items;
    CMyComPtr<IInStream> _stream;
    UInt32 _packVersion = 0;
    UInt32 _verMajor = 0;
    UInt32 _verMinor = 0;
    UInt32 _verPatch = 0;
    UInt64 _phySize = 0;
};

Z7_COM7F_IMF(CHandler::Open(IInStream *stream, const UInt64 * /* maxCheckStartPosition */, IArchiveOpenCallback * /* callback */))
{
    Close();

    UInt64 fileSize = 0;
    PCK_TRY(stream->Seek(0, STREAM_SEEK_END, &fileSize))
    PCK_TRY(stream->Seek(0, STREAM_SEEK_SET, NULL))

    Reader r(stream);

    UInt32 magic = 0;
    PCK_TRY(r.Read32(magic))
    if (magic != kMagic)
        return S_FALSE;

    PCK_TRY(r.Read32(_packVersion))
    if (_packVersion < 1 || _packVersion > kMaxVersion)
        return S_FALSE;
    PCK_TRY(r.Read32(_verMajor))
    PCK_TRY(r.Read32(_verMinor))
    PCK_TRY(r.Read32(_verPatch))

    UInt32 packFlags = 0;
    UInt64 fileBase = 0;
    if (_packVersion >= 2)
    {
        PCK_TRY(r.Read32(packFlags))
        PCK_TRY(r.Read64(fileBase))
        if (packFlags & kDirEncrypted)
            return S_FALSE; // encrypted directory: unsupported
        // PACK_REL_FILEBASE: base is relative to the pack start, which is offset 0 here.
    }

    for (unsigned i = 0; i < 16; i++)
    {
        UInt32 reserved;
        PCK_TRY(r.Read32(reserved))
    }

    UInt32 numFiles = 0;
    PCK_TRY(r.Read32(numFiles))
    if (numFiles > (1u << 24))
        return S_FALSE;

    std::vector<Item> items;
    items.reserve(numFiles);

    for (UInt32 i = 0; i < numFiles; i++)
    {
        UInt32 len = 0;
        PCK_TRY(r.Read32(len))
        if (len == 0 || len > (1u << 16))
            return S_FALSE;

        std::vector<Byte> buf(len);
        PCK_TRY(r.Read(buf.data(), len))
        size_t n = 0;
        while (n < len && buf[n] != 0)
            n++;

        std::wstring name;
        if (!Utf8ToWide(std::string((const char *)buf.data(), n), name))
            return S_FALSE;

        UInt64 offset = 0, size = 0;
        PCK_TRY(r.Read64(offset))
        PCK_TRY(r.Read64(size))
        Byte md5[16];
        PCK_TRY(r.Read(md5, 16))
        UInt32 fileFlags = 0;
        if (_packVersion >= 2)
            PCK_TRY(r.Read32(fileFlags))

        if (fileFlags & kFileRemoval)
            continue;

        // res://a/b.png -> a\b.png
        std::replace(name.begin(), name.end(), L'\\', L'/');
        if (name.compare(0, 6, L"res://") == 0)
            name.erase(0, 6);
        else if (name.compare(0, 7, L"user://") == 0)
            name.erase(0, 7);
        while (!name.empty() && name[0] == L'/')
            name.erase(0, 1);
        if (name.empty())
            continue;
#ifdef _WIN32
        std::replace(name.begin(), name.end(), L'/', L'\\');
#endif

        offset += fileBase;
        if (offset > fileSize || size > fileSize - offset)
            return S_FALSE;

        Item it;
        it.name = name;
        it.offset = offset;
        it.size = size;
        it.flags = fileFlags;
        items.push_back(it);
    }

    _items.swap(items);
    _phySize = fileSize;
    _stream = stream;
    return S_OK;
}

Z7_COM7F_IMF(CHandler::Close())
{
    _phySize = 0;
    _packVersion = _verMajor = _verMinor = _verPatch = 0;
    _items.clear();
    _stream.Release();
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetNumberOfItems(UInt32 *numItems))
{
    *numItems = (UInt32)_items.size();
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetProperty(UInt32 index, PROPID propID, PROPVARIANT *value))
{
    if (index >= _items.size())
        return E_INVALIDARG;
    const Item &item = _items[index];
    switch (propID)
    {
        case kpidPath:
            value->vt = VT_BSTR;
            value->bstrVal = ::SysAllocString(item.name.c_str());
            if (!value->bstrVal)
                return E_OUTOFMEMORY;
            break;
        case kpidIsDir:
            value->vt = VT_BOOL;
            value->boolVal = VARIANT_FALSE;
            break;
        case kpidSize:
        case kpidPackSize:
            value->vt = VT_UI8;
            value->uhVal.QuadPart = item.size;
            break;
        default:
            break;
    }
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetArchiveProperty(PROPID propID, PROPVARIANT *value))
{
    switch (propID)
    {
        case kpidPhySize:
            value->vt = VT_UI8;
            value->uhVal.QuadPart = _phySize;
            break;
        case kpidComment:
        {
            std::wstring s = L"Godot PCK v" + std::to_wstring(_packVersion) +
                L" (engine " + std::to_wstring(_verMajor) + L"." +
                std::to_wstring(_verMinor) + L"." + std::to_wstring(_verPatch) + L")";
            value->vt = VT_BSTR;
            value->bstrVal = ::SysAllocString(s.c_str());
            if (!value->bstrVal)
                return E_OUTOFMEMORY;
            break;
        }
        default:
            break;
    }
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetNumberOfProperties(UInt32 *numProps))
{
    *numProps = 3;
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetPropertyInfo(UInt32 index, BSTR *name, PROPID *propID, VARTYPE *varType))
{
    static const struct { PROPID id; VARTYPE vt; } k[] =
    {
        { kpidPath, VT_BSTR },
        { kpidSize, VT_UI8 },
        { kpidPackSize, VT_UI8 },
    };
    if (index >= 3)
        return E_INVALIDARG;
    *name = NULL;
    *propID = k[index].id;
    *varType = k[index].vt;
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetNumberOfArchiveProperties(UInt32 *numProps))
{
    *numProps = 2;
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetArchivePropertyInfo(UInt32 index, BSTR *name, PROPID *propID, VARTYPE *varType))
{
    static const struct { PROPID id; VARTYPE vt; } k[] =
    {
        { kpidPhySize, VT_UI8 },
        { kpidComment, VT_BSTR },
    };
    if (index >= 2)
        return E_INVALIDARG;
    *name = NULL;
    *propID = k[index].id;
    *varType = k[index].vt;
    return S_OK;
}

Z7_COM7F_IMF(CHandler::Extract(const UInt32 *indices, UInt32 numItems,
    Int32 testMode, IArchiveExtractCallback *extractCallback))
{
    const bool allFilesMode = (numItems == (UInt32)(Int32)-1);
    if (allFilesMode)
        numItems = (UInt32)_items.size();
    if (numItems == 0)
        return S_OK;

    UInt64 totalSize = 0;
    for (UInt32 i = 0; i < numItems; i++)
        totalSize += _items[allFilesMode ? i : indices[i]].size;
    PCK_TRY(extractCallback->SetTotal(totalSize))

    UInt64 completed = 0;
    std::vector<Byte> buf(1 << 16);

    for (UInt32 i = 0; i < numItems; i++)
    {
        const UInt32 index = allFilesMode ? i : indices[i];
        if (index >= _items.size())
            return E_INVALIDARG;
        const Item &item = _items[index];

        PCK_TRY(extractCallback->SetCompleted(&completed))

        CMyComPtr<ISequentialOutStream> out;
        const Int32 askMode = testMode ?
            NArchive::NExtract::NAskMode::kTest :
            NArchive::NExtract::NAskMode::kExtract;
        PCK_TRY(extractCallback->GetStream(index, &out, askMode))

        if (!testMode && !out)
        {
            completed += item.size;
            continue;
        }
        PCK_TRY(extractCallback->PrepareOperation(askMode))

        Int32 opRes = NArchive::NExtract::NOperationResult::kOK;
        if (item.flags & kFileEncrypted)
        {
            opRes = NArchive::NExtract::NOperationResult::kUnsupportedMethod;
            completed += item.size;
        }
        else
        {
            PCK_TRY(_stream->Seek((Int64)item.offset, STREAM_SEEK_SET, NULL))
            UInt64 remaining = item.size;
            while (remaining != 0)
            {
                const UInt32 want = (UInt32)std::min<UInt64>(remaining, buf.size());
                UInt32 got = 0;
                PCK_TRY(_stream->Read(buf.data(), want, &got))
                if (got == 0)
                {
                    opRes = NArchive::NExtract::NOperationResult::kDataError;
                    break;
                }
                if (out)
                    PCK_TRY(WriteFull(out, buf.data(), got))
                remaining -= got;
                completed += got;
                PCK_TRY(extractCallback->SetCompleted(&completed))
            }
        }
        out.Release();
        PCK_TRY(extractCallback->SetOperationResult(opRes))
    }
    return S_OK;
}

IInArchive *CreatePckHandler()
{
    return new CHandler;
}
