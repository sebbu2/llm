#include "FFmpegByteStreamHandler.hpp"
#include <cstring>

IFACEMETHODIMP FFmpegByteStreamHandler::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_INVALIDARG;
    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IMFByteStreamHandler) {
        *ppvObject = static_cast<IMFByteStreamHandler*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

IFACEMETHODIMP_(ULONG) FFmpegByteStreamHandler::AddRef() { return ++m_refCount; }

IFACEMETHODIMP_(ULONG) FFmpegByteStreamHandler::Release() {
    ULONG c = --m_refCount;
    if (c == 0) delete this;
    return c;
}

int FFmpegByteStreamHandler::ReadPacketCallback(void* opaque, uint8_t* buf, int buf_size) {
    auto* ctx = static_cast<StreamContext*>(opaque);
    ULONG bytesRead = 0;
    HRESULT hr = ctx->byteStream->Read(buf, static_cast<ULONG>(buf_size), &bytesRead);
    if (FAILED(hr) || bytesRead == 0) return AVERROR_EOF;
    return static_cast<int>(bytesRead);
}

int64_t FFmpegByteStreamHandler::SeekCallback(void* opaque, int64_t offset, int whence) {
    auto* ctx = static_cast<StreamContext*>(opaque);
    if (whence == AVSEEK_SIZE) {
        QWORD len = 0;
        if (SUCCEEDED(ctx->byteStream->GetLength(&len))) return static_cast<int64_t>(len);
        return -1;
    }

    MFBYTESTREAM_SEEK_ORIGIN origin = msoBegin;
    if (whence == SEEK_CUR) origin = msoCurrent;
    else if (whence == SEEK_END) {
        QWORD len = 0;
        if (FAILED(ctx->byteStream->GetLength(&len))) return -1;
        offset = static_cast<int64_t>(len) + offset;
        origin = msoBegin;
    }

    QWORD newPos = 0;
    if (FAILED(ctx->byteStream->Seek(origin, offset, MFBYTESTREAM_SEEK_FLAG_CANCEL_PENDING_IO, &newPos))) {
        return -1;
    }
    return static_cast<int64_t>(newPos);
}

// Custom IMFMediaSource backed by libavformat demuxer
class FFmpegMediaSource : public IMFMediaSource {
private:
    std::atomic<ULONG> m_refCount{ 1 };
    Microsoft::WRL::ComPtr<IMFMediaEventQueue> m_eventQueue;
    Microsoft::WRL::ComPtr<IMFPresentationDescriptor> m_presDesc;
    AVFormatContext* m_fmtCtx = nullptr;
    AVIOContext* m_avioCtx = nullptr;
    StreamContext m_streamCtx{};

public:
    FFmpegMediaSource(AVFormatContext* fmtCtx, AVIOContext* avioCtx, IMFByteStream* stream)
        : m_fmtCtx(fmtCtx), m_avioCtx(avioCtx) {
        m_streamCtx.byteStream = stream;
        if (stream) stream->AddRef();
        MFCreateEventQueue(&m_eventQueue);
    }

    ~FFmpegMediaSource() {
        if (m_fmtCtx) avformat_close_input(&m_fmtCtx);
        if (m_avioCtx) {
            av_freep(&m_avioCtx->buffer);
            avio_context_free(&m_avioCtx);
        }
        if (m_streamCtx.byteStream) m_streamCtx.byteStream->Release();
    }

    HRESULT BuildPresentationDescriptor() {
        std::vector<Microsoft::WRL::ComPtr<IMFStreamDescriptor>> streamDescs;

        for (unsigned int i = 0; i < m_fmtCtx->nb_streams; ++i) {
            AVStream* st = m_fmtCtx->streams[i];
            AVCodecParameters* par = st->codecpar;
            if (par->codec_type != AVMEDIA_TYPE_VIDEO && par->codec_type != AVMEDIA_TYPE_AUDIO) continue;

            Microsoft::WRL::ComPtr<IMFMediaType> mediaType;
            MFCreateMediaType(&mediaType);

            if (par->codec_type == AVMEDIA_TYPE_VIDEO) {
                mediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                GUID sub = MFVideoFormat_H264;
                if (par->codec_id == AV_CODEC_ID_HEVC) sub = MFVideoFormat_HEVC;
                else if (par->codec_id == AV_CODEC_ID_AV1) sub = MFVideoFormat_AV1;
                else if (par->codec_id == AV_CODEC_ID_VP9) sub = MFVideoFormat_VP9;
                else if (par->codec_id == AV_CODEC_ID_MPEG2VIDEO) sub = MFVideoFormat_MPEG2;
                mediaType->SetGUID(MF_MT_SUBTYPE, sub);
                MFSetAttributeSize(mediaType.Get(), MF_MT_FRAME_SIZE, par->width, par->height);
            } else {
                mediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                GUID sub = MFAudioFormat_AAC;
                if (par->codec_id == AV_CODEC_ID_FLAC) sub = MFAudioFormat_FLAC;
                else if (par->codec_id == AV_CODEC_ID_OPUS) sub = MFAudioFormat_Opus;
                else if (par->codec_id == AV_CODEC_ID_AC3) sub = MFAudioFormat_Dolby_AC3;
                else if (par->codec_id == AV_CODEC_ID_DTS) sub = MFAudioFormat_DTS;
                else if (par->codec_id == AV_CODEC_ID_ALAC) sub = MFAudioFormat_ALAC;
                mediaType->SetGUID(MF_MT_SUBTYPE, sub);
                mediaType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, par->sample_rate);
                mediaType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, par->ch_layout.nb_channels);
            }

            if (par->extradata && par->extradata_size > 0) {
                mediaType->SetBlob(MF_MT_USER_DATA, par->extradata, par->extradata_size);
            }

            IMFMediaType* types[] = { mediaType.Get() };
            Microsoft::WRL::ComPtr<IMFStreamDescriptor> sd;
            MFCreateStreamDescriptor(i, 1, types, &sd);
            streamDescs.push_back(sd);
        }

        if (streamDescs.empty()) return MF_E_UNSUPPORTED_BYTESTREAM_TYPE;

        std::vector<IMFStreamDescriptor*> rawDescs;
        for (auto& sd : streamDescs) rawDescs.push_back(sd.Get());

        HRESULT hr = MFCreatePresentationDescriptor(static_cast<DWORD>(rawDescs.size()), rawDescs.data(), &m_presDesc);
        if (SUCCEEDED(hr)) {
            for (DWORD i = 0; i < rawDescs.size(); ++i) m_presDesc->SelectStream(i);
            if (m_fmtCtx->duration != AV_NOPTS_VALUE) {
                m_presDesc->SetUINT64(MF_PD_DURATION, static_cast<UINT64>(m_fmtCtx->duration) * 10);
            }
        }
        return hr;
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IMFMediaEventGenerator || riid == IID_IMFMediaSource) {
            *ppv = static_cast<IMFMediaSource*>(this);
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

    // IMFMediaEventGenerator
    IFACEMETHODIMP GetEvent(DWORD dwFlags, IMFMediaEvent** ppEvent) override { return m_eventQueue->GetEvent(dwFlags, ppEvent); }
    IFACEMETHODIMP BeginGetEvent(IMFAsyncCallback* pCallback, IUnknown* punkState) override { return m_eventQueue->BeginGetEvent(pCallback, punkState); }
    IFACEMETHODIMP EndGetEvent(IMFAsyncResult* pResult, IMFMediaEvent** ppEvent) override { return m_eventQueue->EndGetEvent(pResult, ppEvent); }
    IFACEMETHODIMP QueueEvent(MediaEventType met, REFGUID guidExtendedType, HRESULT hrStatus, const PROPVARIANT* pvValue) override {
        return m_eventQueue->QueueEventParamVar(met, guidExtendedType, hrStatus, pvValue);
    }

    // IMFMediaSource
    IFACEMETHODIMP GetCharacteristics(DWORD* pdwCharacteristics) override {
        if (!pdwCharacteristics) return E_POINTER;
        *pdwCharacteristics = MFMEDIASOURCE_CAN_SEEK | MFMEDIASOURCE_CAN_PAUSE;
        return S_OK;
    }
    IFACEMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** ppPresentationDescriptor) override {
        if (!m_presDesc) return E_UNEXPECTED;
        return m_presDesc->Clone(ppPresentationDescriptor);
    }
    IFACEMETHODIMP Start(IMFPresentationDescriptor*, const GUID*, const PROPVARIANT* pvarStartPosition) override {
        return QueueEvent(MESourceStarted, GUID_NULL, S_OK, pvarStartPosition);
    }
    IFACEMETHODIMP Stop() override {
        return QueueEvent(MESourceStopped, GUID_NULL, S_OK, nullptr);
    }
    IFACEMETHODIMP Pause() override {
        return QueueEvent(MESourcePaused, GUID_NULL, S_OK, nullptr);
    }
    IFACEMETHODIMP Shutdown() override {
        return m_eventQueue->Shutdown();
    }
};

IFACEMETHODIMP FFmpegByteStreamHandler::BeginCreateObject(
    IMFByteStream* pByteStream,
    LPCWSTR,
    DWORD dwFlags,
    IPropertyStore*,
    IUnknown** ppIUnknownCancelCookie,
    IMFAsyncCallback* pCallback,
    IUnknown* punkState) {

    if (!pByteStream || !pCallback) return E_POINTER;
    if (ppIUnknownCancelCookie) *ppIUnknownCancelCookie = nullptr;

    const int ioBufferSize = 32768;
    uint8_t* ioBuffer = static_cast<uint8_t*>(av_malloc(ioBufferSize));
    auto* ctx = new StreamContext{ pByteStream };

    AVIOContext* avioCtx = avio_alloc_context(
        ioBuffer, ioBufferSize, 0, ctx,
        &FFmpegByteStreamHandler::ReadPacketCallback,
        nullptr,
        &FFmpegByteStreamHandler::SeekCallback
    );

    AVFormatContext* fmtCtx = avformat_alloc_context();
    fmtCtx->pb = avioCtx;
    fmtCtx->flags |= AVFMT_FLAG_CUSTOM_IO;

    if (avformat_open_input(&fmtCtx, nullptr, nullptr, nullptr) < 0 ||
        avformat_find_stream_info(fmtCtx, nullptr) < 0) {
        if (fmtCtx) avformat_close_input(&fmtCtx);
        delete ctx;
        return MF_E_UNSUPPORTED_BYTESTREAM_TYPE;
    }

    Microsoft::WRL::ComPtr<FFmpegMediaSource> source;
    source.Attach(new FFmpegMediaSource(fmtCtx, avioCtx, pByteStream));
    HRESULT hr = source->BuildPresentationDescriptor();
    if (FAILED(hr)) return hr;

    Microsoft::WRL::ComPtr<IMFAsyncResult> result;
    hr = MFCreateAsyncResult(source.Get(), pCallback, punkState, &result);
    if (SUCCEEDED(hr)) {
        result->SetStatus(S_OK);
        MFInvokeCallback(result.Get());
    }
    return hr;
}

IFACEMETHODIMP FFmpegByteStreamHandler::EndCreateObject(
    IMFAsyncResult* pResult,
    MF_OBJECT_TYPE* pObjectType,
    IUnknown** ppObject) {

    if (!pResult || !pObjectType || !ppObject) return E_POINTER;
    *pObjectType = MF_OBJECT_MEDIASOURCE;
    HRESULT hr = pResult->GetStatus();
    if (SUCCEEDED(hr)) {
        hr = pResult->GetObject(ppObject);
    }
    return hr;
}

IFACEMETHODIMP FFmpegByteStreamHandler::CancelObjectCreation(IUnknown*) {
    return E_NOTIMPL;
}

IFACEMETHODIMP FFmpegByteStreamHandler::GetMaxNumberOfBytesRequiredForResolution(QWORD* pqwBytes) {
    if (!pqwBytes) return E_POINTER;
    *pqwBytes = 65536; // 64 KB probe window
    return S_OK;
}
