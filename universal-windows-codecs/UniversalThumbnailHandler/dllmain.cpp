#include <windows.h>
#include <initguid.h>
#include <shlobj.h>
#include <vips/vips8>
#include <Magick++.h>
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
        Magick::InitializeMagick(nullptr);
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

STDAPI DllCanUnloadNow() {
    return (g_dllRefCount == 0) ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer() {
    wchar_t modulePath[MAX_PATH];
    GetModuleFileNameW(g_hModule, modulePath, MAX_PATH);

    const wchar_t* clsidStr = L"{E1A5F271-8D45-4C1E-AB64-0A7F2D4E5B03}";
    const wchar_t* thumbGuid = L"{E357FCCD-A995-4576-B01F-234630154E96}"; // IThumbnailProvider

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

    const wchar_t* extensions[] = {
        L".jxl", L".heic", L".heif", L".avif", L".webp", L".cr2", L".nef", L".arw", L".dng",
        L".psd", L".xcf", L".exr", L".tga", L".dds", L".jp2", L".svg",
        L".mkv", L".webm", L".flv", L".ts", L".vob", L".mpg", L".mpeg"
    };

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
