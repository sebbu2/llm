#pragma once
#include <windows.h>
#include <thumbcache.h>
#include <propsys.h>
#include <shlwapi.h>
#include <vector>
#include <atomic>

// {E1A5F271-8D45-4C1E-AB64-0A7F2D4E5B03}
DEFINE_GUID(CLSID_UniversalThumbnailProvider,
    0xe1a5f271, 0x8d45, 0x4c1e, 0xab, 0x64, 0x0a, 0x7f, 0x2d, 0x4e, 0x5b, 0x03);

class UniversalThumbnailProvider : public IInitializeWithStream, public IThumbnailProvider {
private:
    std::atomic<ULONG> m_refCount{ 1 };
    std::vector<uint8_t> m_streamData;

    HBITMAP Create32BitDIB(UINT width, UINT height, const uint8_t* bgraPixels);
    HBITMAP RenderImageThumbnail(UINT cx);
    HBITMAP RenderVideoThumbnail(UINT cx);

public:
    UniversalThumbnailProvider() = default;
    virtual ~UniversalThumbnailProvider() = default;

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override;
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;

    // IInitializeWithStream
    IFACEMETHODIMP Initialize(IStream* pstream, DWORD grfMode) override;

    // IThumbnailProvider
    IFACEMETHODIMP GetThumbnail(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* pdwAlpha) override;
};
