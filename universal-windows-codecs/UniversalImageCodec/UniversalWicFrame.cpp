#include "UniversalWicFrame.hpp"
#include <cstring>
#include <algorithm>

UniversalWicFrame::UniversalWicFrame(UINT width, UINT height, std::vector<uint8_t>&& bgraPixels, double dpiX, double dpiY, UINT delayMs)
    : m_width(width), m_height(height), m_bgraPixels(std::move(bgraPixels)), m_dpiX(dpiX), m_dpiY(dpiY), m_delayMs(delayMs) {}

IFACEMETHODIMP UniversalWicFrame::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_INVALIDARG;
    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IWICBitmapSource || riid == IID_IWICBitmapFrameDecode) {
        *ppvObject = static_cast<IWICBitmapFrameDecode*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

IFACEMETHODIMP_(ULONG) UniversalWicFrame::AddRef() {
    return ++m_refCount;
}

IFACEMETHODIMP_(ULONG) UniversalWicFrame::Release() {
    ULONG count = --m_refCount;
    if (count == 0) {
        delete this;
    }
    return count;
}

IFACEMETHODIMP UniversalWicFrame::GetSize(UINT* puiWidth, UINT* puiHeight) {
    if (!puiWidth || !puiHeight) return E_INVALIDARG;
    *puiWidth = m_width;
    *puiHeight = m_height;
    return S_OK;
}

IFACEMETHODIMP UniversalWicFrame::GetPixelFormat(WICPixelFormatGUID* pPixelFormat) {
    if (!pPixelFormat) return E_INVALIDARG;
    *pPixelFormat = GUID_WICPixelFormat32bppBGRA;
    return S_OK;
}

IFACEMETHODIMP UniversalWicFrame::GetResolution(double* pDpiX, double* pDpiY) {
    if (!pDpiX || !pDpiY) return E_INVALIDARG;
    *pDpiX = m_dpiX;
    *pDpiY = m_dpiY;
    return S_OK;
}

IFACEMETHODIMP UniversalWicFrame::CopyPalette(IWICPalette* pIPalette) {
    return WINCODEC_ERR_PALETTEUNAVAILABLE;
}

IFACEMETHODIMP UniversalWicFrame::CopyPixels(const WICRect* prc, UINT cbStride, UINT cbBufferSize, BYTE* pbBuffer) {
    if (!pbBuffer) return E_INVALIDARG;

    WICRect rect = { 0, 0, static_cast<INT>(m_width), static_cast<INT>(m_height) };
    if (prc) {
        if (prc->X < 0 || prc->Y < 0 || prc->Width <= 0 || prc->Height <= 0 ||
            static_cast<UINT>(prc->X + prc->Width) > m_width ||
            static_cast<UINT>(prc->Y + prc->Height) > m_height) {
            return E_INVALIDARG;
        }
        rect = *prc;
    }

    UINT rowBytes = static_cast<UINT>(rect.Width) * 4;
    if (cbStride < rowBytes) return E_INVALIDARG;
    if (cbBufferSize < cbStride * static_cast<UINT>(rect.Height)) return WINCODEC_ERR_INSUFFICIENTBUFFER;

    UINT srcStride = m_width * 4;
    for (INT y = 0; y < rect.Height; ++y) {
        const uint8_t* srcRow = m_bgraPixels.data() + (static_cast<size_t>(rect.Y + y) * srcStride) + (static_cast<size_t>(rect.X) * 4);
        uint8_t* dstRow = pbBuffer + (static_cast<size_t>(y) * cbStride);
        std::memcpy(dstRow, srcRow, rowBytes);
    }

    return S_OK;
}

IFACEMETHODIMP UniversalWicFrame::GetMetadataQueryReader(IWICMetadataQueryReader** ppIMetadataQueryReader) {
    if (!ppIMetadataQueryReader) return E_INVALIDARG;
    *ppIMetadataQueryReader = nullptr;
    return WINCODEC_ERR_UNSUPPORTEDOPERATION;
}

IFACEMETHODIMP UniversalWicFrame::GetColorContexts(UINT cCount, IWICColorContext** ppIColorContexts, UINT* pcActualCount) {
    if (!pcActualCount) return E_INVALIDARG;
    *pcActualCount = 0;
    return S_OK;
}

IFACEMETHODIMP UniversalWicFrame::GetThumbnail(IWICBitmapSource** ppIThumbnail) {
    if (!ppIThumbnail) return E_INVALIDARG;
    *ppIThumbnail = nullptr;
    return WINCODEC_ERR_CODECNOTHUMBNAIL;
}
