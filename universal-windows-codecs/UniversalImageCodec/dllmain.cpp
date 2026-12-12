#include <windows.h>
#include <initguid.h>
#include <vips/vips8>
#include <Magick++.h>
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

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        VIPS_INIT("UniversalImageCodec");
        Magick::InitializeMagick(nullptr);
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

STDAPI DllCanUnloadNow() {
    return (g_dllRefCount == 0) ? S_OK : S_FALSE;
}

// Helper for unpackaged / developer registration
STDAPI DllRegisterServer() {
    wchar_t modulePath[MAX_PATH];
    GetModuleFileNameW(g_hModule, modulePath, MAX_PATH);

    const wchar_t* clsidStr = L"{B8D2C94E-5A12-4F8B-9E31-7D4C9A1B2E01}";
    const wchar_t* catWicDecoders = L"{7ED96837-96F0-4812-B211-F13C24117ED3}";

    HKEY hKey = nullptr;
    std::wstring subKey = std::wstring(L"CLSID\\") + clsidStr;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        const wchar_t* desc = L"Universal Fallback WIC Decoder (libvips + ImageMagick + CgBI)";
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(desc), (wcslen(desc) + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, L"Author", 0, REG_SZ, reinterpret_cast<const BYTE*>(L"OpenCodecProject"), 17 * sizeof(wchar_t));
        RegSetValueExW(hKey, L"Version", 0, REG_SZ, reinterpret_cast<const BYTE*>(L"1.0.0.0"), 8 * sizeof(wchar_t));
        const wchar_t* exts = L".jxl,.heic,.heif,.avif,.webp,.cr2,.nef,.arw,.dng,.orf,.rw2,.raf,.psd,.xcf,.exr,.hdr,.tga,.dds,.jp2,.svg,.png,.gif,.tiff,.tif,.ico";
        RegSetValueExW(hKey, L"FileExtensions", 0, REG_SZ, reinterpret_cast<const BYTE*>(exts), (wcslen(exts) + 1) * sizeof(wchar_t));
        RegCloseKey(hKey);
    }

    std::wstring inprocKey = subKey + L"\\InprocServer32";
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, inprocKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(modulePath), (wcslen(modulePath) + 1) * sizeof(wchar_t));
        const wchar_t* tm = L"Both";
        RegSetValueExW(hKey, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(tm), 5 * sizeof(wchar_t));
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
