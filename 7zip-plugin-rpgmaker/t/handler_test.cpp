// Drives CRpgSaveHandler through CreateObject with mock 7-Zip streams/callbacks.
// usage: handler_test <save> <json> <edited.json> <bad.json> <outdir> <ext> <clsidIndex 3|4|5>
#include "SaveHandler.h"
#include "Guid.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
using namespace RpgMakerPlugin;
#ifdef _WIN32
#define PROP_U64(v) ((v).uhVal.QuadPart)
#else
#define PROP_U64(v) ((v).uhVal)
#endif

extern "C" HRESULT CreateObject(const CLSID*, const IID*, void**) noexcept;
extern "C" HRESULT GetHandlerProperty2(UInt32, PROPID, PROPVARIANT*) noexcept;
extern "C" HRESULT GetNumberOfFormats(UINT32*);

static std::vector<uint8_t> rd(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static void wr(const std::string& p, const std::vector<uint8_t>& d) { std::ofstream(p, std::ios::binary).write((const char*)d.data(), d.size()); }
static std::string narrow(const wchar_t* w) { std::string s; while (w && *w) s.push_back((char)*w++); return s; }

struct NoRef { // IUnknown boilerplate for the mocks (stack objects)
    ULONG refs = 1;
};
struct MemIn : IInStream {
    std::vector<uint8_t> d; size_t pos = 0;
    HRESULT QueryInterface(REFIID, void**) noexcept override { return E_NOINTERFACE; }
    ULONG AddRef() noexcept override { return 2; }
    ULONG Release() noexcept override { return 1; }
    HRESULT Read(void* data, UInt32 size, UInt32* done) noexcept override {
        size_t n = std::min<size_t>(size, d.size() - pos); std::memcpy(data, d.data() + pos, n); pos += n; *done = (UInt32)n; return S_OK; }
    HRESULT Seek(int64_t off, UInt32, UInt64* np) noexcept override { pos = (size_t)off; if (np) *np = pos; return S_OK; }
};
struct MemOut : ISequentialOutStream {
    std::vector<uint8_t> d;
    HRESULT QueryInterface(REFIID, void**) noexcept override { return E_NOINTERFACE; }
    ULONG AddRef() noexcept override { return 2; }
    ULONG Release() noexcept override { return 1; }
    HRESULT Write(const void* data, UInt32 size, UInt32* done) noexcept override {
        d.insert(d.end(), (const uint8_t*)data, (const uint8_t*)data + size); *done = size; return S_OK; }
};
struct OpenCb : IArchiveOpenCallback, IArchiveOpenVolumeCallback {
    std::wstring name;
    HRESULT QueryInterface(REFIID iid, void** out) noexcept override {
        if (GuidEquals(iid, IID_IArchiveOpenVolumeCallbackLocal)) { *out = static_cast<IArchiveOpenVolumeCallback*>(this); return S_OK; }
        return E_NOINTERFACE; }
    ULONG AddRef() noexcept override { return 2; }
    ULONG Release() noexcept override { return 1; }
    HRESULT SetTotal(const UInt64*, const UInt64*) noexcept override { return S_OK; }
    HRESULT SetCompleted(const UInt64*, const UInt64*) noexcept override { return S_OK; }
    HRESULT GetProperty(PROPID id, PROPVARIANT* v) noexcept override {
        if (id == kpidName) { v->vt = VT_BSTR; v->bstrVal = AllocBstr(name.c_str()); }
        return S_OK; }
    HRESULT GetStream(const wchar_t*, IInStream**) noexcept override { return E_FAIL; }
};
struct ExtractCb : IArchiveExtractCallback {
    std::vector<MemOut> outs; int results = 0;
    HRESULT QueryInterface(REFIID, void**) noexcept override { return E_NOINTERFACE; }
    ULONG AddRef() noexcept override { return 2; }
    ULONG Release() noexcept override { return 1; }
    HRESULT SetTotal(UInt64) noexcept override { return S_OK; }
    HRESULT SetCompleted(const UInt64*) noexcept override { return S_OK; }
    HRESULT GetStream(UInt32 i, ISequentialOutStream** o, Int32) noexcept override { if (i < outs.size()) *o = &outs[i]; else *o = nullptr; return S_OK; }
    HRESULT PrepareOperation(Int32) noexcept override { return S_OK; }
    HRESULT SetOperationResult(Int32 r) noexcept override { results += (r == 0); return S_OK; }
};
struct UpItem { bool newData; UInt32 idxInArchive; std::wstring path; std::vector<uint8_t> data; };
struct UpdateCb : IArchiveUpdateCallback {
    std::vector<UpItem> items; std::vector<MemIn> streams; int lastResult = 0;
    HRESULT QueryInterface(REFIID, void**) noexcept override { return E_NOINTERFACE; }
    ULONG AddRef() noexcept override { return 2; }
    ULONG Release() noexcept override { return 1; }
    HRESULT SetTotal(UInt64) noexcept override { return S_OK; }
    HRESULT SetCompleted(const UInt64*) noexcept override { return S_OK; }
    HRESULT GetUpdateItemInfo(UInt32 i, Int32* nd, Int32* np, UInt32* idx) noexcept override { *nd = items[i].newData; *np = items[i].newData; *idx = items[i].idxInArchive; return S_OK; }
    HRESULT GetProperty(UInt32 i, PROPID id, PROPVARIANT* v) noexcept override { if (id == kpidPath) { v->vt = VT_BSTR; v->bstrVal = AllocBstr(items[i].path.c_str()); } return S_OK; }
    HRESULT GetStream(UInt32 i, ISequentialInStream** s) noexcept override { streams[i].d = items[i].data; streams[i].pos = 0; *s = &streams[i]; return S_OK; }
    HRESULT SetOperationResult(Int32 r) noexcept override { lastResult = r; return S_OK; }
};

static IInArchive* make(const CLSID& c) {
    void* o = nullptr;
    if (CreateObject(&c, &IID_IInArchiveLocal, &o) != S_OK) return nullptr;
    return static_cast<IInArchive*>(o);
}
static bool update(IInArchive* in, std::vector<UpItem> items, std::vector<uint8_t>& out) {
    IOutArchive* oa = nullptr;
    if (in->QueryInterface(IID_IOutArchiveLocal, (void**)&oa) != S_OK) return false;
    UpdateCb cb; cb.items = std::move(items); cb.streams.resize(cb.items.size());
    MemOut mo;
    HRESULT hr = oa->UpdateItems(&mo, (UInt32)cb.items.size(), &cb);
    out = mo.d; oa->Release();
    return hr == S_OK;
}

int main(int, char** argv) {
    auto save = rd(argv[1]), json = rd(argv[2]), edited = rd(argv[3]), bad = rd(argv[4]);
    std::string dir = argv[5], ext = argv[6]; int ci = std::atoi(argv[7]);
    const CLSID* clsids[3] = {&CLSID_CRgssSaveHandler, &CLSID_CRpgSaveHandler, &CLSID_CRmmzSaveHandler};
    const CLSID& clsid = *clsids[ci - 3];

    UINT32 nf = 0; GetNumberOfFormats(&nf);
    std::printf("FORMATS %u\n", nf);
    for (UInt32 i = 0; i < nf; ++i) {
        PROPVARIANT n{}, e{}, u{}; GetHandlerProperty2(i, kHandlerPropName, &n); GetHandlerProperty2(i, kHandlerPropExtension, &e); GetHandlerProperty2(i, kHandlerPropUpdate, &u);
        std::printf("FORMAT %u [%s] ext=[%s] update=%d\n", i, narrow(n.bstrVal).c_str(), narrow(e.bstrVal).c_str(), u.iVal != 0);
        ClearPropVariant(&n); ClearPropVariant(&e); ClearPropVariant(&u);
    }

    // open with a name from the open callback
    IInArchive* a = make(clsid);
    if (!a) { std::printf("CREATE FAILED\n"); return 1; }
    MemIn in; in.d = save;
    OpenCb cb; cb.name = L"Save1." + std::wstring(ext.begin(), ext.end());
    HRESULT hr = a->Open(&in, nullptr, &cb);
    UInt32 n = 0; a->GetNumberOfItems(&n);
    std::printf("OPEN hr=%d items=%u\n", (int)hr, n);
    for (UInt32 i = 0; i < n; ++i) {
        PROPVARIANT p{}, s{}; a->GetProperty(i, kpidPath, &p); a->GetProperty(i, kpidSize, &s);
        std::printf("ITEM %u %s size=%llu\n", i, narrow(p.bstrVal).c_str(), (unsigned long long)PROP_U64(s));
        ClearPropVariant(&p); ClearPropVariant(&s);
    }
    // extract everything the way 7-Zip does for "extract all"
    ExtractCb ex; ex.outs.resize(2);
    hr = a->Extract(nullptr, 0xFFFFFFFFu, 0, &ex);
    std::printf("EXTRACT hr=%d results=%d\n", (int)hr, ex.results);
    wr(dir + "/ex0", ex.outs[0].d); wr(dir + "/ex1", ex.outs[1].d);

    std::vector<uint8_t> out;
    bool ok;
    ok = update(a, {{false, 0, L"x", {}}, {false, 1, L"x", {}}}, out); std::printf("UPD keep-both ok=%d\n", ok); wr(dir + "/up_keep", out);
    ok = update(a, {{false, 1, L"x", {}}}, out); std::printf("UPD keep-json-only ok=%d\n", ok); wr(dir + "/up_keepjson", out);
    ok = update(a, {{true, 0xFFFFFFFFu, L"Save1.json", json}}, out); std::printf("UPD re-add-json ok=%d\n", ok); wr(dir + "/up_readd", out);
    ok = update(a, {{true, 0xFFFFFFFFu, L"Save1.json", edited}}, out); std::printf("UPD edited-json ok=%d\n", ok); wr(dir + "/up_edit", out);
    ok = update(a, {{true, 0xFFFFFFFFu, L"Save1.json", bad}}, out); std::printf("UPD bad-json ok=%d\n", ok);
    ok = update(a, {}, out); std::printf("UPD empty ok=%d size=%zu\n", ok, out.size());
    a->Close();
    a->Release();

    // archive opened without a name callback falls back to "save"
    IInArchive* b = make(clsid); MemIn in2; in2.d = save;
    hr = b->Open(&in2, nullptr, nullptr); b->GetNumberOfItems(&n);
    PROPVARIANT p{}; b->GetProperty(0, kpidPath, &p);
    std::printf("NONAME hr=%d first=%s\n", (int)hr, narrow(p.bstrVal).c_str());
    ClearPropVariant(&p);
    b->Release();
    // not a save of this kind
    IInArchive* c = make(clsid); MemIn in3; in3.d = {'n', 'o', 'p', 'e'};
    std::printf("GARBAGE hr=%d\n", (int)c->Open(&in3, nullptr, nullptr));
    c->Release();
    // brand-new archive from a .json (no Open)
    IInArchive* d = make(clsid);
    ok = update(d, {{true, 0xFFFFFFFFu, L"fresh.json", json}}, out); std::printf("UPD fresh ok=%d\n", ok); wr(dir + "/up_fresh", out);
    d->Release();
    std::fflush(stdout);
    return 0;
}
