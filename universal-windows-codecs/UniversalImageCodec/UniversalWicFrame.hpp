#pragma once
#include <wincodec.h>
#include <vector>
#include <cstdint>
#include <atomic>

class UniversalWicFrame : public IWICBitmapFrameDecode {
private:
    std::atomic<ULONG> m_refCount{ 1 };
    UINT m_width = 0;
    UINT m_height = 0;
    double m_dpiX = 96.0;
    double m_dpiY = 96.0;
    std::vector<uint8_t> m_bgraPixels; // 32bpp BGRA buffer
    UINT m_delayMs = 100;

public:
    UniversalWicFrame(UINT width, UINT height, std::vector<uint8_t>&& bgraPixels, double dpiX = 96.0, double dpiY = 96.0, UINT delayMs = 100);
    virtual ~UniversalWicFrame() = default;

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override;
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;

    // IWICBitmapSource
    IFACEMETHODIMP GetSize(UINT* puiWidth, UINT* puiHeight) override;
    IFACEMETHODIMP GetPixelFormat(WICPixelFormatGUID* pPixelFormat) override;
    IFACEMETHODIMP GetResolution(double* pDpiX, double* pDpiY) override;
    IFACEMETHODIMP CopyPalette(IWICPalette* pIPalette) override;
    IFACEMETHODIMP CopyPixels(const WICRect* prc, UINT cbStride, UINT cbBufferSize, BYTE* pbBuffer) override;

    // IWICBitmapFrameDecode
    IFACEMETHODIMP GetMetadataQueryReader(IWICMetadataQueryReader** ppIMetadataQueryReader) override;
    IFACEMETHODIMP GetColorContexts(UINT cCount, IWICColorContext** ppIColorContexts, UINT* pcActualCount) override;
    IFACEMETHODIMP GetThumbnail(IWICBitmapSource** ppIThumbnail) override;
};
