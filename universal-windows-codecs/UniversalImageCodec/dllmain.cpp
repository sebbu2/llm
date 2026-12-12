#include <windows.h>
#include <initguid.h>
#include <vips/vips8>
#include "MagickCompat.hpp"
#include "UniversalWicDecoder.hpp"

static std::atomic<ULONG> g_dllRefCount{ 0 };
static HMODULE g_hModule = nullptr;

class UniversalWicClassFactory : public IClassFactory {
private:
    std::atomic<ULONG> m_refCount{ 1 };
public:
    UniversalWicClassFactory() { ++g_dllRefCount; }
    ~UniversalWicClassFactory() { --g_dllRefCount; }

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
        UniversalWicDecoder* decoder = new (std::nothrow) UniversalWicDecoder();
        if (!decoder) return E_OUTOFMEMORY;
        HRESULT hr = decoder->QueryInterface(riid, ppv);
        decoder->Release();
        return hr;
    }
    IFACEMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) ++g_dllRefCount;
        else --g_dllRefCount;
        return S_OK;
    }
};

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        VIPS_INIT("UniversalImageCodec");
        MagickBackend::Initialize();
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        vips_shutdown();
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (rclsid != CLSID_UniversalWicDecoder) return CLASS_E_CLASSNOTAVAILABLE;
    UniversalWicClassFactory* factory = new (std::nothrow) UniversalWicClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() { return (g_dllRefCount == 0) ? S_OK : S_FALSE; }

STDAPI DllRegisterServer() {
    wchar_t modulePath[MAX_PATH];
    GetModuleFileNameW(g_hModule, modulePath, MAX_PATH);

    const wchar_t* clsidStr = L"{B8D2C94E-5A12-4F8B-9E31-7D4C9A1B2E01}";
    const wchar_t* catWicDecoders = L"{7ED96837-96F0-4812-B211-F13C24117ED3}";

    HKEY hKey = nullptr;
    std::wstring subKey = std::wstring(L"CLSID\\") + clsidStr;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
#if defined(USE_GRAPHICSMAGICK) && USE_GRAPHICSMAGICK == 1
        const wchar_t* desc = L"Universal Fallback WIC Decoder (libvips + GraphicsMagick + CgBI)";
#else
        const wchar_t* desc = L"Universal Fallback WIC Decoder (libvips + ImageMagick + CgBI)";
#endif
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(desc), (wcslen(desc) + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, L"Author", 0, REG_SZ, reinterpret_cast<const BYTE*>(L"OpenCodecProject"), 17 * sizeof(wchar_t));
        RegSetValueExW(hKey, L"Version", 0, REG_SZ, reinterpret_cast<const BYTE*>(L"1.0.0.0"), 8 * sizeof(wchar_t));
        const wchar_t* exts = L".png,.apng,.gif,.bmp,.dib,.ico,.cur,.jpg,.jpeg,.jpe,.jfif,.jxl,.webp,.heic,.heif,.hif,.avif,.avifs,.jp2,.j2k,.jpf,.jpx,.jpm,.dng,.cr2,.cr3,.crw,.nef,.nrw,.arw,.srf,.sr2,.orf,.rw2,.raf,.pef,.ptx,.srw,.x3f,.erf,.mef,.mrw,.mdc,.mos,.iiq,.3fr,.fff,.rwl,.bay,.kdc,.dcr,.drf,.k25,.ari,.cap,.eip,.pxn,.r3d,.tiff,.tif,.psd,.psb,.xcf,.exr,.hdr,.rgbe,.pic,.pfm,.pam,.pbm,.pgm,.ppm,.pnm,.fits,.fit,.fts,.dcm,.dicom,.svg,.svgz,.eps,.ps,.pdf,.ai,.wmf,.emf,.tga,.icb,.vda,.vst,.dds,.pcx,.dcx,.sgi,.rgb,.rgba,.bw,.xbm,.xpm,.wbmp,.mng,.jng,.cin,.dpx,.pcd,.mtv,.otb,.palm,.pict,.pct,.pix,.pwp,.rla,.rle,.sct,.sfw,.sun,.ras,.tim,.uyvy,.vicar,.viff,.xv,.mat,.vips,.v";
        RegSetValueExW(hKey, L"FileExtensions", 0, REG_SZ, reinterpret_cast<const BYTE*>(exts), (wcslen(exts) + 1) * sizeof(wchar_t));
        RegCloseKey(hKey);
    }

    std::wstring inprocKey = subKey + L"\\InprocServer32";
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, inprocKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(modulePath), (wcslen(modulePath) + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(L"Both"), 5 * sizeof(wchar_t));
        RegCloseKey(hKey);
    }

    std::wstring catKey = std::wstring(L"CLSID\\") + catWicDecoders + L"\\Instance\\" + clsidStr;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, catKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(hKey, L"CLSID", 0, REG_SZ, reinterpret_cast<const BYTE*>(clsidStr), (wcslen(clsidStr) + 1) * sizeof(wchar_t));
        RegCloseKey(hKey);
    }

    return S_OK;
}

STDAPI DllUnregisterServer() {
    const wchar_t* clsidStr = L"{B8D2C94E-5A12-4F8B-9E31-7D4C9A1B2E01}";
    const wchar_t* catWicDecoders = L"{7ED96837-96F0-4812-B211-F13C24117ED3}";
    RegDeleteTreeW(HKEY_CLASSES_ROOT, (std::wstring(L"CLSID\\") + clsidStr).c_str());
    RegDeleteTreeW(HKEY_CLASSES_ROOT, (std::wstring(L"CLSID\\") + catWicDecoders + L"\\Instance\\" + clsidStr).c_str());
    return S_OK;
}
