#include "UniversalWicDecoder.hpp"
#include "CgBIFixer.hpp"
#include <vips/vips8>
#include <Magick++.h>
#include <cstring>
#include <algorithm>

UniversalWicDecoder::UniversalWicDecoder() {
    InitializeCriticalSection(&m_cs);
}

UniversalWicDecoder::~UniversalWicDecoder() {
    DeleteCriticalSection(&m_cs);
}

IFACEMETHODIMP UniversalWicDecoder::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_INVALIDARG;
    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IWICBitmapDecoder) {
        *ppvObject = static_cast<IWICBitmapDecoder*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

IFACEMETHODIMP_(ULONG) UniversalWicDecoder::AddRef() {
    return ++m_refCount;
}

IFACEMETHODIMP_(ULONG) UniversalWicDecoder::Release() {
    ULONG count = --m_refCount;
    if (count == 0) {
        delete this;
    }
    return count;
}

IFACEMETHODIMP UniversalWicDecoder::QueryCapability(IStream* pIStream, DWORD* pdwCapability) {
    if (!pIStream || !pdwCapability) return E_INVALIDARG;
    *pdwCapability = WICBitmapDecoderCapabilityCanDecodeAllImages |
                     WICBitmapDecoderCapabilityCanDecodeSomeImages;
    return S_OK;
}

HRESULT UniversalWicDecoder::DecodeBufferWithLibVips(const std::vector<uint8_t>& buffer) {
    try {
        // Load all pages/frames if animated (n = -1)
        vips::VOption* opts = vips::VImage::option()->set("n", -1);
        vips::VImage img;
        try {
            img = vips::VImage::new_from_buffer(buffer.data(), buffer.size(), "", opts);
        } catch (...) {
            // Retry without n=-1 for single-page formats that reject 'n'
            img = vips::VImage::new_from_buffer(buffer.data(), buffer.size(), "");
        }

        int width = img.width();
        int totalHeight = img.height();
        int pageHeight = img.get_typeof("page-height") ? img.get_int("page-height") : totalHeight;
        if (pageHeight <= 0 || pageHeight > totalHeight) pageHeight = totalHeight;
        int numFrames = std::max(1, totalHeight / pageHeight);

        double dpiX = img.xres() > 0 ? img.xres() * 25.4 : 96.0;
        double dpiY = img.yres() > 0 ? img.yres() * 25.4 : 96.0;

        for (int i = 0; i < numFrames; ++i) {
            vips::VImage frameImg = (numFrames > 1)
                ? img.crop(0, i * pageHeight, width, pageHeight)
                : img;

            // Normalize colorspace to sRGB 8-bit 4-channel RGBA
            if (frameImg.interpretation() != VIPS_INTERPRETATION_sRGB) {
                frameImg = frameImg.colourspace(VIPS_INTERPRETATION_sRGB);
            }
            if (frameImg.format() != VIPS_FORMAT_UCHAR) {
                frameImg = frameImg.cast(VIPS_FORMAT_UCHAR);
            }
            if (frameImg.bands() == 1) {
                frameImg = frameImg.bandjoin({ frameImg, frameImg });
            }
            if (frameImg.bands() == 3) {
                frameImg = frameImg.bandjoin(255);
            } else if (frameImg.bands() > 4) {
                frameImg = frameImg.extract_band(0, vips::VImage::option()->set("n", 4));
            }

            size_t memSize = 0;
            void* rawRgba = frameImg.write_to_memory(&memSize);
            if (!rawRgba) return E_FAIL;

            std::vector<uint8_t> bgra(static_cast<size_t>(width) * pageHeight * 4);
            const uint8_t* src = static_cast<const uint8_t*>(rawRgba);
            for (size_t px = 0; px < static_cast<size_t>(width) * pageHeight; ++px) {
                bgra[px * 4 + 0] = src[px * 4 + 2]; // B
                bgra[px * 4 + 1] = src[px * 4 + 1]; // G
                bgra[px * 4 + 2] = src[px * 4 + 0]; // R
                bgra[px * 4 + 3] = src[px * 4 + 3]; // A
            }
            g_free(rawRgba);

            Microsoft::WRL::ComPtr<UniversalWicFrame> wicFrame;
            wicFrame.Attach(new UniversalWicFrame(width, pageHeight, std::move(bgra), dpiX, dpiY));
            m_frames.push_back(std::move(wicFrame));
        }

        return S_OK;
    } catch (...) {
        return WINCODEC_ERR_COMPONENTNOTFOUND;
    }
}

HRESULT UniversalWicDecoder::DecodeBufferWithImageMagick(const std::vector<uint8_t>& buffer) {
    try {
        Magick::Blob blob(buffer.data(), buffer.size());
        std::vector<Magick::Image> magickFrames;
        Magick::readImages(&magickFrames, blob);
        if (magickFrames.empty()) return WINCODEC_ERR_BADIMAGE;

        // Coalesce animated frames (GIF/WebP/APNG/MNG)
        std::vector<Magick::Image> coalesced;
        Magick::coalesceImages(&coalesced, magickFrames.begin(), magickFrames.end());

        for (auto& frame : coalesced) {
            UINT w = static_cast<UINT>(frame.columns());
            UINT h = static_cast<UINT>(frame.rows());
            std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
            frame.write(0, 0, w, h, "BGRA", Magick::CharPixel, bgra.data());

            UINT delayMs = static_cast<UINT>(frame.animationDelay() * 10);
            Microsoft::WRL::ComPtr<UniversalWicFrame> wicFrame;
            wicFrame.Attach(new UniversalWicFrame(w, h, std::move(bgra), 96.0, 96.0, delayMs));
            m_frames.push_back(std::move(wicFrame));
        }
        return S_OK;
    } catch (...) {
        return WINCODEC_ERR_COMPONENTNOTFOUND;
    }
}

IFACEMETHODIMP UniversalWicDecoder::Initialize(IStream* pIStream, WICDecodeOptions cacheOptions) {
    if (!pIStream) return E_INVALIDARG;

    EnterCriticalSection(&m_cs);
    m_frames.clear();

    // Seek to beginning and read entire stream
    LARGE_INTEGER zero{};
    pIStream->Seek(zero, STREAM_SEEK_SET, nullptr);

    std::vector<uint8_t> buffer;
    uint8_t chunk[65536];
    ULONG bytesRead = 0;
    while (SUCCEEDED(pIStream->Read(chunk, sizeof(chunk), &bytesRead)) && bytesRead > 0) {
        buffer.insert(buffer.end(), chunk, chunk + bytesRead);
    }

    if (buffer.empty()) {
        LeaveCriticalSection(&m_cs);
        return WINCODEC_ERR_STREAMREAD;
    }

    // Normalize Apple CgBI PNGs into standard PNGs before decoding
    if (CgBIFixer::IsAppleCgBI(buffer)) {
        try {
            buffer = CgBIFixer::ConvertToStandardPNG(buffer);
        } catch (...) {
            // Continue to fallback decoders
        }
    }

    HRESULT hr = DecodeBufferWithLibVips(buffer);
    if (FAILED(hr)) {
        hr = DecodeBufferWithImageMagick(buffer);
    }

    LeaveCriticalSection(&m_cs);
    return hr;
}

IFACEMETHODIMP UniversalWicDecoder::GetContainerFormat(GUID* pguidContainerFormat) {
    if (!pguidContainerFormat) return E_INVALIDARG;
    *pguidContainerFormat = GUID_ContainerFormatUniversal;
    return S_OK;
}

IFACEMETHODIMP UniversalWicDecoder::GetDecoderInfo(IWICBitmapDecoderInfo** ppIDecoderInfo) {
    if (!ppIDecoderInfo) return E_INVALIDARG;
    *ppIDecoderInfo = nullptr;

    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    Microsoft::WRL::ComPtr<IWICComponentInfo> compInfo;
    hr = factory->CreateComponentInfo(CLSID_UniversalWicDecoder, &compInfo);
    if (FAILED(hr)) return hr;

    return compInfo.CopyTo(ppIDecoderInfo);
}

IFACEMETHODIMP UniversalWicDecoder::CopyPalette(IWICPalette* pIPalette) {
    return WINCODEC_ERR_PALETTEUNAVAILABLE;
}

IFACEMETHODIMP UniversalWicDecoder::GetMetadataQueryReader(IWICMetadataQueryReader** ppIMetadataQueryReader) {
    if (!ppIMetadataQueryReader) return E_INVALIDARG;
    *ppIMetadataQueryReader = nullptr;
    return WINCODEC_ERR_UNSUPPORTEDOPERATION;
}

IFACEMETHODIMP UniversalWicDecoder::GetPreview(IWICBitmapSource** ppIBitmapSource) {
    if (!ppIBitmapSource) return E_INVALIDARG;
    *ppIBitmapSource = nullptr;
    return WINCODEC_ERR_UNSUPPORTEDOPERATION;
}

IFACEMETHODIMP UniversalWicDecoder::GetColorContexts(UINT cCount, IWICColorContext** ppIColorContexts, UINT* pcActualCount) {
    if (!pcActualCount) return E_INVALIDARG;
    *pcActualCount = 0;
    return S_OK;
}

IFACEMETHODIMP UniversalWicDecoder::GetThumbnail(IWICBitmapSource** ppIThumbnail) {
    if (!ppIThumbnail) return E_INVALIDARG;
    *ppIThumbnail = nullptr;
    return WINCODEC_ERR_CODECNOTHUMBNAIL;
}

IFACEMETHODIMP UniversalWicDecoder::GetFrameCount(UINT* pCount) {
    if (!pCount) return E_INVALIDARG;
    EnterCriticalSection(&m_cs);
    *pCount = static_cast<UINT>(m_frames.size());
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

IFACEMETHODIMP UniversalWicDecoder::GetFrame(UINT index, IWICBitmapFrameDecode** ppIBitmapFrame) {
    if (!ppIBitmapFrame) return E_INVALIDARG;
    *ppIBitmapFrame = nullptr;

    EnterCriticalSection(&m_cs);
    if (index >= m_frames.size()) {
        LeaveCriticalSection(&m_cs);
        return E_INVALIDARG;
    }
    HRESULT hr = m_frames[index].CopyTo(ppIBitmapFrame);
    LeaveCriticalSection(&m_cs);
    return hr;
}
