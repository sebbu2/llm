#include <windows.h>
#include <initguid.h>
#include <shlobj.h>
#include <vips/vips8>
#include "MagickCompat.hpp"
#include "UniversalThumbnailProvider.hpp"

static std::atomic<ULONG> g_dllRefCount{ 0 };
static HMODULE g_hModule = nullptr;

class ThumbClassFactory : public IClassFactory {
private:
    std::atomic<ULONG> m_refCount{ 1 };
public:
    ThumbClassFactory() { ++g_dllRefCount; }
    ~ThumbClassFactory() { --g_dllRefCount; }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ++m_refCount; }
    IFACEMETHODIMP_(ULONG) Release() override {
        ULONG c = --m_refCount;
        if (c == 0) delete this;
        return c;
    }
    IFACEMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        UniversalThumbnailProvider* prov = new (std::nothrow) UniversalThumbnailProvider();
        if (!prov) return E_OUTOFMEMORY;
        HRESULT hr = prov->QueryInterface(riid, ppv);
        prov->Release();
        return hr;
    }
    IFACEMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) ++g_dllRefCount;
        else --g_dllRefCount;
        return S_OK;
    }
};

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        VIPS_INIT("UniversalThumbnailHandler");
        MagickBackend::Initialize();
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (rclsid != CLSID_UniversalThumbnailProvider) return CLASS_E_CLASSNOTAVAILABLE;
    ThumbClassFactory* factory = new (std::nothrow) ThumbClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() { return (g_dllRefCount == 0) ? S_OK : S_FALSE; }

STDAPI DllRegisterServer() {
    wchar_t modulePath[MAX_PATH];
    GetModuleFileNameW(g_hModule, modulePath, MAX_PATH);

    const wchar_t* clsidStr = L"{E1A5F271-8D45-4C1E-AB64-0A7F2D4E5B03}";
    const wchar_t* thumbGuid = L"{E357FCCD-A995-4576-B01F-234630154E96}";

    HKEY hKey = nullptr;
    std::wstring clsidKey = std::wstring(L"CLSID\\") + clsidStr;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, clsidKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        const wchar_t* desc = L"Universal Media & Image Thumbnail Provider";
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(desc), (wcslen(desc) + 1) * sizeof(wchar_t));
        RegCloseKey(hKey);
    }

    std::wstring inprocKey = clsidKey + L"\\InprocServer32";
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, inprocKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(modulePath), (wcslen(modulePath) + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(L"Apartment"), 10 * sizeof(wchar_t));
        RegCloseKey(hKey);
    }

    const wchar_t* extensions[] = { L".264", L".265", L".3fr", L".3g2", L".3gp", L".3gp2", L".3gpp", L".ai", L".apng", L".ari", L".arw", L".asf", L".av1", L".avi", L".avif", L".avifs", L".bay", L".bik", L".bmp", L".bw", L".cap", L".cin", L".cr2", L".cr3", L".crw", L".cur", L".dcm", L".dcr", L".dcx", L".dds", L".dib", L".dicom", L".dif", L".divx", L".dng", L".dpx", L".drf", L".dv", L".dvr-ms", L".eip", L".emf", L".eps", L".erf", L".evo", L".exr", L".f4v", L".fff", L".fit", L".fits", L".flv", L".fts", L".gif", L".gxf", L".h264", L".h265", L".hdr", L".heic", L".heif", L".hevc", L".hif", L".icb", L".ico", L".iiq", L".ivf", L".j2k", L".jfif", L".jng", L".jp2", L".jpe", L".jpeg", L".jpf", L".jpg", L".jpm", L".jpx", L".jxl", L".k25", L".kdc", L".m1v", L".m2t", L".m2ts", L".m2v", L".m4v", L".mat", L".mdc", L".mef", L".mk3d", L".mkv", L".mng", L".mos", L".mov", L".mp2", L".mp4", L".mpe", L".mpeg", L".mpg", L".mpv", L".mrw", L".mts", L".mtv", L".mxf", L".nef", L".nrw", L".nsv", L".nut", L".obu", L".ogg", L".ogm", L".ogv", L".orf", L".otb", L".palm", L".pam", L".pbm", L".pcd", L".pct", L".pcx", L".pdf", L".pef", L".pfm", L".pgm", L".pic", L".pict", L".pix", L".png", L".pnm", L".ppm", L".ps", L".psb", L".psd", L".ptx", L".pwp", L".pxn", L".qt", L".r3d", L".raf", L".ras", L".rgb", L".rgba", L".rgbe", L".rla", L".rle", L".rm", L".rmvb", L".roq", L".rw2", L".rwl", L".sct", L".sfw", L".sgi", L".smk", L".sr2", L".srf", L".srw", L".sun", L".svg", L".svgz", L".tga", L".tif", L".tiff", L".tim", L".ts", L".uyvy", L".v", L".vc1", L".vda", L".vicar", L".viff", L".vips", L".vob", L".vp8", L".vp9", L".vst", L".wbmp", L".webm", L".webp", L".wmf", L".wmv", L".wtv", L".x3f", L".xbm", L".xcf", L".xpm", L".xv", L".xvid", L".y4m", L".yuv" };
    for (const wchar_t* ext : extensions) {
        std::wstring shellEx = std::wstring(ext) + L"\\ShellEx\\" + thumbGuid;
        if (RegCreateKeyExW(HKEY_CLASSES_ROOT, shellEx.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(clsidStr), (wcslen(clsidStr) + 1) * sizeof(wchar_t));
            RegCloseKey(hKey);
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return S_OK;
}

STDAPI DllUnregisterServer() {
    RegDeleteTreeW(HKEY_CLASSES_ROOT, L"CLSID\\{E1A5F271-8D45-4C1E-AB64-0A7F2D4E5B03}");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return S_OK;
}
