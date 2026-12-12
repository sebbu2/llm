#include <windows.h>
#include <initguid.h>
#include "FFmpegMFT.hpp"
#include "FFmpegByteStreamHandler.hpp"

static std::atomic<ULONG> g_dllRefCount{ 0 };
static HMODULE g_hModule = nullptr;

template <typename T>
class GenericClassFactory : public IClassFactory {
private:
    std::atomic<ULONG> m_refCount{ 1 };
public:
    GenericClassFactory() { ++g_dllRefCount; }
    ~GenericClassFactory() { --g_dllRefCount; }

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
        T* obj = new (std::nothrow) T();
        if (!obj) return E_OUTOFMEMORY;
        HRESULT hr = obj->QueryInterface(riid, ppv);
        obj->Release();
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
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    IClassFactory* factory = nullptr;
    if (rclsid == CLSID_FFmpegUniversalMFT) {
        factory = new (std::nothrow) GenericClassFactory<FFmpegUniversalMFT>();
    } else if (rclsid == CLSID_FFmpegByteStreamHandler) {
        factory = new (std::nothrow) GenericClassFactory<FFmpegByteStreamHandler>();
    } else {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() { return (g_dllRefCount == 0) ? S_OK : S_FALSE; }

STDAPI DllRegisterServer() {
    wchar_t modulePath[MAX_PATH];
    GetModuleFileNameW(g_hModule, modulePath, MAX_PATH);

    MFT_REGISTER_TYPE_INFO inputTypes[] = {
        { MFMediaType_Video, MFVideoFormat_HEVC },
        { MFMediaType_Video, MFVideoFormat_AV1 },
        { MFMediaType_Video, MFVideoFormat_VP9 },
        { MFMediaType_Video, MFVideoFormat_VP8 },
        { MFMediaType_Video, MFVideoFormat_MPEG2 },
        { MFMediaType_Video, MFVideoFormat_H264 },
        { MFMediaType_Audio, MFAudioFormat_FLAC },
        { MFMediaType_Audio, MFAudioFormat_Opus },
        { MFMediaType_Audio, MFAudioFormat_ALAC },
        { MFMediaType_Audio, MFAudioFormat_Dolby_AC3 },
        { MFMediaType_Audio, MFAudioFormat_Dolby_DDPlus },
        { MFMediaType_Audio, MFAudioFormat_DTS }
    };
    MFT_REGISTER_TYPE_INFO outputTypes[] = {
        { MFMediaType_Video, MFVideoFormat_NV12 },
        { MFMediaType_Audio, MFAudioFormat_Float }
    };

    auto regClsid = [&](const wchar_t* clsid, const wchar_t* name) {
        HKEY hKey = nullptr;
        std::wstring key = std::wstring(L"CLSID\\") + clsid;
        if (RegCreateKeyExW(HKEY_CLASSES_ROOT, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(name), (wcslen(name) + 1) * sizeof(wchar_t));
            RegCloseKey(hKey);
        }
        std::wstring inproc = key + L"\\InprocServer32";
        if (RegCreateKeyExW(HKEY_CLASSES_ROOT, inproc.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(modulePath), (wcslen(modulePath) + 1) * sizeof(wchar_t));
            RegSetValueExW(hKey, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(L"Both"), 5 * sizeof(wchar_t));
            RegCloseKey(hKey);
        }
    };

    regClsid(L"{C9E3D05F-6B23-4A9C-8F42-8E5D0B2C3F01}", L"FFmpeg + Optical Disc/Menu Universal Decoder MFT");
    regClsid(L"{D0F4E160-7C34-4B0D-9A53-9F6E1C3D4A02}", L"FFmpeg + CD-Video/DVD/Blu-ray/HD-DVD ByteStream Handler");

    MFTRegister(
        CLSID_FFmpegUniversalMFT,
        MFT_CATEGORY_VIDEO_DECODER,
        const_cast<LPWSTR>(L"FFmpeg Fallback Video/Audio/Disc Decoder"),
        MFT_ENUM_FLAG_SYNCMFT,
        ARRAYSIZE(inputTypes), inputTypes,
        ARRAYSIZE(outputTypes), outputTypes,
        nullptr
    );

    MFTSetMerit(CLSID_FFmpegUniversalMFT, 1);

    const wchar_t* containerExts[] = { L".264", L".265", L".3g2", L".3gp", L".3gp2", L".3gpp", L".aac", L".ac3", L".adts", L".aif", L".aifc", L".aiff", L".alac", L".amr", L".ape", L".asf", L".au", L".av1", L".avi", L".awb", L".bdmv", L".bik", L".bin", L".bup", L".caf", L".cda", L".clpi", L".cue", L".dat", L".dff", L".dif", L".divx", L".dsf", L".dts", L".dtshd", L".dv", L".dvb", L".dvr-ms", L".eac3", L".ec3", L".evo", L".f4v", L".flac", L".flv", L".gsm", L".gxf", L".h264", L".h265", L".hdv", L".hevc", L".ifo", L".img", L".ircam", L".iso", L".ivf", L".m1v", L".m2t", L".m2ts", L".m2v", L".m4a", L".m4b", L".m4r", L".m4v", L".mac", L".mid", L".midi", L".mk3d", L".mka", L".mkv", L".mlp", L".mov", L".mp+", L".mp1", L".mp2", L".mp3", L".mp4", L".mpa", L".mpc", L".mpe", L".mpeg", L".mpg", L".mpls", L".mpp", L".mpv", L".mts", L".mxf", L".nist", L".nrg", L".nsv", L".nut", L".obu", L".ofr", L".ofs", L".oga", L".ogg", L".ogm", L".ogv", L".opus", L".pcm", L".qt", L".ra", L".ram", L".raw", L".rec", L".rf64", L".rm", L".rmi", L".rmvb", L".roq", L".shn", L".smk", L".snd", L".sph", L".spx", L".svcd", L".tak", L".thd", L".tp", L".trp", L".truehd", L".ts", L".tta", L".vc1", L".vcd", L".vob", L".voc", L".vox", L".vp8", L".vp9", L".w64", L".wav", L".wave", L".webm", L".wma", L".wmv", L".wsd", L".wtv", L".wv", L".wvc", L".xev", L".xvid", L".y4m", L".yuv" };
    for (const wchar_t* ext : containerExts) {
        HKEY hKey = nullptr;
        std::wstring bshPath = std::wstring(L"Software\\Microsoft\\Windows Media Foundation\\ByteStreamHandlers\\") + ext;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, bshPath.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
            const wchar_t* clsid = L"{D0F4E160-7C34-4B0D-9A53-9F6E1C3D4A02}";
            const wchar_t* desc = L"FFmpeg & Optical Disc Container/Menu Handler";
            RegSetValueExW(hKey, clsid, 0, REG_SZ, reinterpret_cast<const BYTE*>(desc), (wcslen(desc) + 1) * sizeof(wchar_t));
            RegCloseKey(hKey);
        }
    }

    return S_OK;
}

STDAPI DllUnregisterServer() {
    MFTUnregister(CLSID_FFmpegUniversalMFT);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, L"CLSID\\{C9E3D05F-6B23-4A9C-8F42-8E5D0B2C3F01}");
    RegDeleteTreeW(HKEY_CLASSES_ROOT, L"CLSID\\{D0F4E160-7C34-4B0D-9A53-9F6E1C3D4A02}");
    return S_OK;
}
