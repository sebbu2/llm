#pragma once
#include <wincodec.h>
#include <wrl/client.h>
#include <vector>
#include <atomic>
#include "UniversalWicFrame.hpp"

// {B8D2C94E-5A12-4F8B-9E31-7D4C9A1B2E01}
DEFINE_GUID(CLSID_UniversalWicDecoder,
    0xb8d2c94e, 0x5a12, 0x4f8b, 0x9e, 0x31, 0x7d, 0x4c, 0x9a, 0x1b, 0x2e, 0x01);

// {B8D2C94E-5A12-4F8B-9E31-7D4C9A1B2E02}
DEFINE_GUID(GUID_ContainerFormatUniversal,
    0xb8d2c94e, 0x5a12, 0x4f8b, 0x9e, 0x31, 0x7d, 0x4c, 0x9a, 0x1b, 0x2e, 0x02);

class UniversalWicDecoder : public IWICBitmapDecoder {
private:
    std::atomic<ULONG> m_refCount{ 1 };
    std::vector<Microsoft::WRL::ComPtr<UniversalWicFrame>> m_frames;
    CRITICAL_SECTION m_cs;

    HRESULT DecodeBufferWithLibVips(const std::vector<uint8_t>& buffer);
    HRESULT DecodeBufferWithImageMagick(const std::vector<uint8_t>& buffer);

public:
    UniversalWicDecoder();
    virtual ~UniversalWicDecoder();

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override;
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;

    // IWICBitmapDecoder
    IFACEMETHODIMP QueryCapability(IStream* pIStream, DWORD* pdwCapability) override;
    IFACEMETHODIMP Initialize(IStream* pIStream, WICDecodeOptions cacheOptions) override;
    IFACEMETHODIMP GetContainerFormat(GUID* pguidContainerFormat) override;
    IFACEMETHODIMP GetDecoderInfo(IWICBitmapDecoderInfo** ppIDecoderInfo) override;
    IFACEMETHODIMP CopyPalette(IWICPalette* pIPalette) override;
    IFACEMETHODIMP GetMetadataQueryReader(IWICMetadataQueryReader** ppIMetadataQueryReader) override;
    IFACEMETHODIMP GetPreview(IWICBitmapSource** ppIBitmapSource) override;
    IFACEMETHODIMP GetColorContexts(UINT cCount, IWICColorContext** ppIColorContexts, UINT* pcActualCount) override;
    IFACEMETHODIMP GetThumbnail(IWICBitmapSource** ppIThumbnail) override;
    IFACEMETHODIMP GetFrameCount(UINT* pCount) override;
    IFACEMETHODIMP GetFrame(UINT index, IWICBitmapFrameDecode** ppIBitmapFrame) override;
};
