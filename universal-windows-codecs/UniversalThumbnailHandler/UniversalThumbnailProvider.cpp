#include "UniversalThumbnailProvider.hpp"
#include "CgBIFixer.hpp"
#include <vips/vips8>
#include <Magick++.h>
#include <cstring>
#include <algorithm>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

IFACEMETHODIMP UniversalThumbnailProvider::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_INVALIDARG;
    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IThumbnailProvider) {
        *ppvObject = static_cast<IThumbnailProvider*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == IID_IInitializeWithStream) {
        *ppvObject = static_cast<IInitializeWithStream*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

IFACEMETHODIMP_(ULONG) UniversalThumbnailProvider::AddRef() { return ++m_refCount; }

IFACEMETHODIMP_(ULONG) UniversalThumbnailProvider::Release() {
    ULONG c = --m_refCount;
    if (c == 0) delete this;
    return c;
}

IFACEMETHODIMP UniversalThumbnailProvider::Initialize(IStream* pstream, DWORD) {
    if (!pstream) return E_INVALIDARG;
    m_streamData.clear();

    LARGE_INTEGER zero{};
    pstream->Seek(zero, STREAM_SEEK_SET, nullptr);

    // Cap read at 64 MB for fast File Explorer shell previews
    const size_t maxReadBytes = 64 * 1024 * 1024;
    uint8_t buf[65536];
    ULONG read = 0;
    while (m_streamData.size() < maxReadBytes &&
           SUCCEEDED(pstream->Read(buf, sizeof(buf), &read)) && read > 0) {
        m_streamData.insert(m_streamData.end(), buf, buf + read);
    }

    return m_streamData.empty() ? E_FAIL : S_OK;
}

HBITMAP UniversalThumbnailProvider::Create32BitDIB(UINT width, UINT height, const uint8_t* bgraPixels) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(width);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(height); // Top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hBmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    if (hBmp && pBits) {
        std::memcpy(pBits, bgraPixels, static_cast<size_t>(width) * height * 4);
    }
    return hBmp;
}

HBITMAP UniversalThumbnailProvider::RenderImageThumbnail(UINT cx) {
    std::vector<uint8_t> data = m_streamData;
    if (CgBIFixer::IsAppleCgBI(data)) {
        try { data = CgBIFixer::ConvertToStandardPNG(data); } catch (...) {}
    }

    // 1. Try libvips thumbnail_buffer (fast shrink-on-load)
    try {
        vips::VImage thumb = vips::VImage::thumbnail_buffer(
            data.data(), data.size(), static_cast<int>(cx),
            vips::VImage::option()->set("height", static_cast<int>(cx))
        );
        if (thumb.interpretation() != VIPS_INTERPRETATION_sRGB) {
            thumb = thumb.colourspace(VIPS_INTERPRETATION_sRGB);
        }
        if (thumb.bands() == 3) thumb = thumb.bandjoin(255);
        else if (thumb.bands() == 1) thumb = thumb.bandjoin({ thumb, thumb }).bandjoin(255);

        UINT w = thumb.width();
        UINT h = thumb.height();
        size_t memSize = 0;
        void* rawRgba = thumb.write_to_memory(&memSize);
        if (rawRgba) {
            std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
            const uint8_t* src = static_cast<const uint8_t*>(rawRgba);
            for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
                bgra[i * 4 + 0] = src[i * 4 + 2];
                bgra[i * 4 + 1] = src[i * 4 + 1];
                bgra[i * 4 + 2] = src[i * 4 + 0];
                bgra[i * 4 + 3] = src[i * 4 + 3];
            }
            g_free(rawRgba);
            return Create32BitDIB(w, h, bgra.data());
        }
    } catch (...) {}

    // 2. Fallback to ImageMagick
    try {
        Magick::Blob blob(data.data(), data.size());
        Magick::Image img;
        img.read(blob);
        img.thumbnail(Magick::Geometry(cx, cx));
        UINT w = static_cast<UINT>(img.columns());
        UINT h = static_cast<UINT>(img.rows());
        std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
        img.write(0, 0, w, h, "BGRA", Magick::CharPixel, bgra.data());
        return Create32BitDIB(w, h, bgra.data());
    } catch (...) {}

    return nullptr;
}

HBITMAP UniversalThumbnailProvider::RenderVideoThumbnail(UINT cx) {
    struct MemBuffer {
        const uint8_t* ptr;
        size_t size;
        size_t pos;
    } mem{ m_streamData.data(), m_streamData.size(), 0 };

    auto readFn = [](void* opaque, uint8_t* buf, int buf_size) -> int {
        auto* m = static_cast<MemBuffer*>(opaque);
        size_t rem = m->size - m->pos;
        if (rem == 0) return AVERROR_EOF;
        size_t toCopy = std::min(rem, static_cast<size_t>(buf_size));
        std::memcpy(buf, m->ptr + m->pos, toCopy);
        m->pos += toCopy;
        return static_cast<int>(toCopy);
    };

    auto seekFn = [](void* opaque, int64_t offset, int whence) -> int64_t {
        auto* m = static_cast<MemBuffer*>(opaque);
        if (whence == AVSEEK_SIZE) return static_cast<int64_t>(m->size);
        size_t newPos = 0;
        if (whence == SEEK_SET) newPos = static_cast<size_t>(offset);
        else if (whence == SEEK_CUR) newPos = m->pos + offset;
        else if (whence == SEEK_END) newPos = m->size + offset;
        if (newPos > m->size) return -1;
        m->pos = newPos;
        return static_cast<int64_t>(m->pos);
    };

    uint8_t* avioBuf = static_cast<uint8_t*>(av_malloc(32768));
    AVIOContext* avioCtx = avio_alloc_context(avioBuf, 32768, 0, &mem, readFn, nullptr, seekFn);
    AVFormatContext* fmtCtx = avformat_alloc_context();
    fmtCtx->pb = avioCtx;
    fmtCtx->flags |= AVFMT_FLAG_CUSTOM_IO;

    HBITMAP hBmp = nullptr;
    if (avformat_open_input(&fmtCtx, nullptr, nullptr, nullptr) >= 0 &&
        avformat_find_stream_info(fmtCtx, nullptr) >= 0) {

        const AVCodec* dec = nullptr;
        int vidIdx = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_VIDEO, -1, -1, &dec, 0);
        if (vidIdx >= 0 && dec) {
            AVCodecContext* decCtx = avcodec_alloc_context3(dec);
            avcodec_parameters_to_context(decCtx, fmtCtx->streams[vidIdx]->codecpar);
            if (avcodec_open2(decCtx, dec, nullptr) >= 0) {
                AVPacket* pkt = av_packet_alloc();
                AVFrame* frame = av_frame_alloc();

                while (av_read_frame(fmtCtx, pkt) >= 0) {
                    if (pkt->stream_index == vidIdx) {
                        if (avcodec_send_packet(decCtx, pkt) >= 0 &&
                            avcodec_receive_frame(decCtx, frame) >= 0) {
                            double scale = static_cast<double>(cx) / std::max(frame->width, frame->height);
                            UINT dstW = std::max(1u, static_cast<UINT>(frame->width * scale));
                            UINT dstH = std::max(1u, static_cast<UINT>(frame->height * scale));

                            SwsContext* sws = sws_getContext(
                                frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                                dstW, dstH, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr
                            );
                            std::vector<uint8_t> bgra(static_cast<size_t>(dstW) * dstH * 4);
                            uint8_t* dstSlice[1] = { bgra.data() };
                            int dstStride[1] = { static_cast<int>(dstW * 4) };
                            sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dstSlice, dstStride);
                            sws_freeContext(sws);

                            hBmp = Create32BitDIB(dstW, dstH, bgra.data());
                            av_packet_unref(pkt);
                            break;
                        }
                    }
                    av_packet_unref(pkt);
                }
                av_frame_free(&frame);
                av_packet_free(&pkt);
            }
            avcodec_free_context(&decCtx);
        }
    }

    if (fmtCtx) avformat_close_input(&fmtCtx);
    if (avioCtx) {
        av_freep(&avioCtx->buffer);
        avio_context_free(&avioCtx);
    }
    return hBmp;
}

IFACEMETHODIMP UniversalThumbnailProvider::GetThumbnail(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* pdwAlpha) {
    if (!phbmp || !pdwAlpha) return E_INVALIDARG;
    *phbmp = nullptr;
    *pdwAlpha = WTSAT_ARGB;

    HBITMAP bmp = RenderImageThumbnail(cx);
    if (!bmp) {
        bmp = RenderVideoThumbnail(cx);
    }

    if (!bmp) return E_FAIL;
    *phbmp = bmp;
    return S_OK;
}
