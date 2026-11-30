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
//
// Encryption (Godot FileAccessEncrypted: AES-256-CFB128, key = script_encryption_key):
//   * pack_flags & 1 : the directory entries are encrypted. file_count stays in clear; it is
//                      followed by  u8 md5[16] | u64 length | u8 iv[16] | ciphertext (padded to 16).
//   * file_flags & 1 : the file is stored as
//                      "GDEC" | u8 md5[16] | u64 length | u8 iv[16] | ciphertext (padded to 16).
// md5 is the MD5 of the plaintext: it is used to detect a wrong key.
// The key (64 hex characters) is requested through 7-Zip's password prompt only as a
// fallback: before that, TryAutoKeyFromCompanion() looks for the key itself in the game's
// executable, the same way it is normally found when the person did not type it in --
// see KeyFinder.h for the two strategies used and their sources.

#include "Common/MyWindows.h"
#include "Common/MyCom.h"

#include "Archive/IArchive.h"
#include "IPassword.h"

#include "PckHandler.h"
#include "PckCrypto.h"
#include "KeyFinder.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#define PCK_TRY(x) { const HRESULT pck_hr_ = (x); if (pck_hr_ != S_OK) return pck_hr_; }

namespace {

const UInt32 kMagic = 0x43504447;    // "GDPC" (pack)
const UInt32 kEncMagic = 0x43454447; // "GDEC" (encrypted file blob)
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
    bool _memory;
public:
    explicit Reader(IInStream *s) : _stream(s), _buf(1 << 16), _pos(0), _len(0), _memory(false) {}

    // From now on, read from this decrypted buffer instead of the stream.
    void SetMemory(std::vector<Byte> &data)
    {
        _buf.swap(data);
        _pos = 0;
        _len = _buf.size();
        _memory = true;
    }

    HRESULT Read(void *data, size_t size)
    {
        Byte *p = (Byte *)data;
        while (size != 0)
        {
            if (_pos == _len)
            {
                if (_memory)
                    return S_FALSE;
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

HRESULT ReadExact(ISequentialInStream *s, void *data, size_t size)
{
    Byte *p = (Byte *)data;
    while (size != 0)
    {
        UInt32 done = 0;
        PCK_TRY(s->Read(p, (UInt32)std::min<size_t>(size, 1u << 30), &done))
        if (done == 0)
            return S_FALSE;
        p += done;
        size -= done;
    }
    return S_OK;
}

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
    bool _dirEncrypted = false;
    Byte _key[32] = {};
    bool _haveKey = false;
    bool _keyVerified = false; // key proven correct by an MD5 match (dir or a sample file)

    HRESULT AcquireKey(IUnknown *callback);
    HRESULT TryAutoKeyFromCompanion(IArchiveOpenCallback *callback,
        const std::function<bool(const Byte key[32])> &verify);
    HRESULT ExtractEncrypted(const Item &item, ISequentialOutStream *out,
        IArchiveExtractCallback *cb, std::vector<Byte> &buf, UInt64 &completed, Int32 &opRes);
};

// Asks 7-Zip for the password and parses it as a 256-bit hex key.
// S_OK: key ready. S_FALSE: password is not a valid key. E_NOTIMPL: no password support.
// Any other failure (E_ABORT when the user cancels) is returned as is.
HRESULT CHandler::AcquireKey(IUnknown *callback)
{
    if (_haveKey)
        return S_OK;
    if (!callback)
        return E_NOTIMPL;
    CMyComPtr<ICryptoGetTextPassword> getPwd;
    callback->QueryInterface(IID_ICryptoGetTextPassword, (void **)&getPwd);
    if (!getPwd)
        return E_NOTIMPL;

    BSTR pwd = NULL;
    const HRESULT hr = getPwd->CryptoGetTextPassword(&pwd);
    if (hr != S_OK)
    {
        if (pwd)
            ::SysFreeString(pwd);
        return hr;
    }
    const std::wstring text(pwd ? pwd : L"");
    if (pwd)
        ::SysFreeString(pwd);
    if (!PckCrypto::ParseHexKey(text, _key))
        return S_FALSE;
    _haveKey = true;
    return S_OK;
}

namespace {
const uint64_t kMaxCompanionSize = 512ull * 1024 * 1024; // sanity cap on the sibling file's size

HRESULT ReadWholeStream(IInStream *s, std::vector<Byte> &out, uint64_t maxSize)
{
    UInt64 size = 0;
    PCK_TRY(s->Seek(0, STREAM_SEEK_END, &size))
    if (size == 0 || size > maxSize)
        return S_FALSE;
    PCK_TRY(s->Seek(0, STREAM_SEEK_SET, NULL))
    out.resize((size_t)size);
    return ReadExact(s, out.data(), out.size());
}
} // namespace

// Looks for the key in a file next to the .pck (the game's executable), instead of asking
// the person to type it. Returns S_OK and fills _key/_haveKey/_keyVerified on success,
// S_FALSE when no companion file yields a key that `verify` accepts (the caller then falls
// back to the password prompt; nothing here is destructive on failure).
HRESULT CHandler::TryAutoKeyFromCompanion(IArchiveOpenCallback *callback,
    const std::function<bool(const Byte key[32])> &verify)
{
    if (!callback)
        return S_FALSE;
    CMyComPtr<IArchiveOpenVolumeCallback> volCb;
    callback->QueryInterface(IID_IArchiveOpenVolumeCallback, (void **)&volCb);
    if (!volCb)
        return S_FALSE; // host does not support sibling-file lookup; nothing we can do

    PROPVARIANT nameProp;
    std::memset(&nameProp, 0, sizeof(nameProp));
    if (volCb->GetProperty(kpidName, &nameProp) != S_OK || nameProp.vt != VT_BSTR || !nameProp.bstrVal)
        return S_FALSE;
    const std::wstring pckName(nameProp.bstrVal);
    ::SysFreeString(nameProp.bstrVal);

    for (const std::wstring &candidate : KeyFinder::CandidateCompanionNames(pckName))
    {
        CMyComPtr<IInStream> companionStream;
        if (volCb->GetStream(candidate.c_str(), &companionStream) != S_OK || !companionStream)
            continue;
        std::vector<Byte> buf;
        if (ReadWholeStream(companionStream, buf, kMaxCompanionSize) != S_OK)
            continue;
        if (KeyFinder::FindEncryptionKey(buf, verify, _key))
        {
            _haveKey = true;
            _keyVerified = true;
            return S_OK;
        }
    }
    return S_FALSE;
}

Z7_COM7F_IMF(CHandler::Open(IInStream *stream, const UInt64 * /* maxCheckStartPosition */, IArchiveOpenCallback *callback))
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
        _dirEncrypted = (packFlags & kDirEncrypted) != 0;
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

    if (_dirEncrypted)
    {
        Byte dirMd5[16], dirIv[16];
        UInt64 dirLen = 0;
        PCK_TRY(r.Read(dirMd5, 16))
        PCK_TRY(r.Read64(dirLen))
        PCK_TRY(r.Read(dirIv, 16))
        if (dirLen > fileSize)
            return S_FALSE;
        const UInt64 padded = (dirLen + 15) & ~(UInt64)15;
        if (padded > fileSize)
            return S_FALSE;

        std::vector<Byte> dirCipher((size_t)padded);
        PCK_TRY(r.Read(dirCipher.data(), dirCipher.size()))

        std::vector<Byte> dirPlain; // filled by `verify` once a key is confirmed correct
        const auto verify = [&](const Byte key[32]) -> bool
        {
            if (dirCipher.size() >= 16)
            {
                // Cheap first filter: the plaintext starts with the first entry's path
                // length, which must be a small, non-zero value. CFB lets us decrypt just
                // this one block without touching the rest, so a wrong key is rejected in
                // a single AES block operation instead of a full decrypt.
                PckCrypto::Aes256 aes;
                aes.Init(key);
                Byte block0[16];
                PckCrypto::DecryptBlockWithPrev(aes, dirIv, dirCipher.data(), block0);
                const UInt32 nameLen = Le32(block0);
                if (nameLen == 0 || nameLen > (1u << 16))
                    return false;
            }
            std::vector<Byte> scratch = dirCipher;
            if (!PckCrypto::DecryptAndVerify(key, dirIv, dirMd5, scratch, dirLen))
                return false;
            dirPlain = std::move(scratch);
            return true;
        };

        if (TryAutoKeyFromCompanion(callback, verify) != S_OK)
        {
            const HRESULT hr = AcquireKey(callback);
            if (hr != S_OK)
            {
                Close();
                return (hr == S_FALSE || hr == E_NOTIMPL) ? S_FALSE : hr;
            }
            if (!verify(_key))
            {
                Close(); // wrong key (or corrupt directory)
                return S_FALSE;
            }
            _keyVerified = true;
        }
        r.SetMemory(dirPlain);
    }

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

    if (!_haveKey)
    {
        // Directory wasn't encrypted (or we already have a key), but some files might be:
        // try the same auto-detection against the smallest encrypted file, so extraction
        // doesn't need a password prompt either.
        const Item *smallest = nullptr;
        for (const Item &it : items)
            if ((it.flags & kFileEncrypted) && (!smallest || it.size < smallest->size))
                smallest = &it;

        if (smallest)
        {
            Byte hdr[44]; // "GDEC" | md5[16] | u64 length | iv[16]
            if (stream->Seek((Int64)smallest->offset, STREAM_SEEK_SET, NULL) == S_OK &&
                ReadExact(stream, hdr, sizeof(hdr)) == S_OK && Le32(hdr) == kEncMagic)
            {
                Byte md5[16], iv[16];
                std::memcpy(md5, hdr + 4, 16);
                std::memcpy(iv, hdr + 28, 16);
                const UInt64 length = Le64(hdr + 20);
                const UInt64 padded = (length + 15) & ~(UInt64)15;

                if (padded <= fileSize) // already bounds-checked when the entry was parsed
                {
                    std::vector<Byte> cipher((size_t)padded);
                    if (cipher.empty() || ReadExact(stream, cipher.data(), cipher.size()) == S_OK)
                    {
                        const auto verify = [&](const Byte key[32]) -> bool
                        {
                            std::vector<Byte> scratch = cipher;
                            return PckCrypto::DecryptAndVerify(key, iv, md5, scratch, length);
                        };
                        TryAutoKeyFromCompanion(callback, verify); // best-effort
                    }
                }
            }
        }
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
    _dirEncrypted = false;
    _haveKey = false;
    _keyVerified = false;
    std::memset(_key, 0, sizeof(_key));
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
        case kpidEncrypted:
            value->vt = VT_BOOL;
            value->boolVal = (item.flags & kFileEncrypted) ? VARIANT_TRUE : VARIANT_FALSE;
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
            if (_dirEncrypted)
                s += L", encrypted directory";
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
    *numProps = 4;
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetPropertyInfo(UInt32 index, BSTR *name, PROPID *propID, VARTYPE *varType))
{
    static const struct { PROPID id; VARTYPE vt; } k[] =
    {
        { kpidPath, VT_BSTR },
        { kpidSize, VT_UI8 },
        { kpidPackSize, VT_UI8 },
        { kpidEncrypted, VT_BOOL },
    };
    if (index >= 4)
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

// Streams one Godot-encrypted file ("GDEC" blob) to `out`, decrypting and checking the MD5.
// Data errors are reported through `opRes`; only I/O / callback failures are returned.
HRESULT CHandler::ExtractEncrypted(const Item &item, ISequentialOutStream *out,
    IArchiveExtractCallback *cb, std::vector<Byte> &buf, UInt64 &completed, Int32 &opRes)
{
    PCK_TRY(_stream->Seek((Int64)item.offset, STREAM_SEEK_SET, NULL))

    Byte hdr[44]; // "GDEC" | md5[16] | u64 length | iv[16]
    HRESULT hr = ReadExact(_stream, hdr, sizeof(hdr));
    if (hr == S_FALSE)
    {
        opRes = NArchive::NExtract::NOperationResult::kDataError;
        return S_OK;
    }
    PCK_TRY(hr)
    if (Le32(hdr) != kEncMagic)
    {
        opRes = NArchive::NExtract::NOperationResult::kDataError;
        return S_OK;
    }
    const Byte *md5 = hdr + 4;
    const UInt64 length = Le64(hdr + 20);
    const Byte *iv = hdr + 28;

    const UInt64 dataStart = item.offset + sizeof(hdr);
    if (length > _phySize || dataStart > _phySize ||
        ((length + 15) & ~(UInt64)15) > _phySize - dataStart)
    {
        opRes = NArchive::NExtract::NOperationResult::kDataError;
        return S_OK;
    }

    PckCrypto::CfbDecryptor dec;
    dec.Init(_key, iv);
    PckCrypto::Md5 hash;

    UInt64 cipherLeft = (length + 15) & ~(UInt64)15;
    UInt64 plainLeft = length;
    while (cipherLeft != 0)
    {
        const UInt32 want = (UInt32)std::min<UInt64>(cipherLeft, buf.size());
        UInt32 got = 0;
        PCK_TRY(_stream->Read(buf.data(), want, &got))
        if (got == 0)
        {
            opRes = NArchive::NExtract::NOperationResult::kUnexpectedEnd;
            return S_OK;
        }
        dec.Decrypt(buf.data(), got);
        cipherLeft -= got;

        const UInt32 take = (UInt32)std::min<UInt64>(got, plainLeft);
        if (take != 0)
        {
            hash.Update(buf.data(), take);
            if (out)
                PCK_TRY(WriteFull(out, buf.data(), take))
            plainLeft -= take;
            completed += take;
            PCK_TRY(cb->SetCompleted(&completed))
        }
    }

    Byte digest[16];
    hash.Final(digest);
    if (std::memcmp(digest, md5, 16) != 0)
    {
        opRes = NArchive::NExtract::NOperationResult::kWrongPassword;
        if (!_keyVerified)
            _haveKey = false; // let the user type another key next time
    }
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
    bool needKey = false;
    for (UInt32 i = 0; i < numItems; i++)
    {
        const UInt32 index = allFilesMode ? i : indices[i];
        if (index >= _items.size())
            return E_INVALIDARG;
        totalSize += _items[index].size;
        if (_items[index].flags & kFileEncrypted)
            needKey = true;
    }
    PCK_TRY(extractCallback->SetTotal(totalSize))

    // The directory was encrypted: the key is already known. Otherwise ask for it once.
    HRESULT keyHr = S_OK;
    if (needKey)
    {
        keyHr = AcquireKey(extractCallback);
        if (keyHr != S_OK && keyHr != S_FALSE && keyHr != E_NOTIMPL)
            return keyHr; // E_ABORT (cancel) or a real failure
    }

    UInt64 completed = 0;
    std::vector<Byte> buf(1 << 16);

    for (UInt32 i = 0; i < numItems; i++)
    {
        const UInt32 index = allFilesMode ? i : indices[i];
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
            if (keyHr == E_NOTIMPL)
                opRes = NArchive::NExtract::NOperationResult::kUnsupportedMethod;
            else if (!_haveKey)
                opRes = NArchive::NExtract::NOperationResult::kWrongPassword;
            else
                PCK_TRY(ExtractEncrypted(item, out, extractCallback, buf, completed, opRes))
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
