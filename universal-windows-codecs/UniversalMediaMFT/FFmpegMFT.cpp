#include "FFmpegMFT.hpp"
#include <cstring>
#include <algorithm>

// Custom Media Foundation Subtype GUIDs for formats lacking inbox GUIDs
// Opus: {7375704F-0000-0010-8000-00AA00389B71}
DEFINE_GUID(MFAudioFormat_Opus_Custom, 0x7375704F, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);
// Vorbis: {42524F56-0000-0010-8000-00AA00389B71}
DEFINE_GUID(MFAudioFormat_Vorbis_Custom, 0x42524F56, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);

FFmpegUniversalMFT::FFmpegUniversalMFT() {
    InitializeCriticalSection(&m_cs);
    m_frame = av_frame_alloc();
    m_packet = av_packet_alloc();
}

FFmpegUniversalMFT::~FFmpegUniversalMFT() {
    CleanupFFmpeg();
    if (m_frame) av_frame_free(&m_frame);
    if (m_packet) av_packet_free(&m_packet);
    DeleteCriticalSection(&m_cs);
}

void FFmpegUniversalMFT::CleanupFFmpeg() {
    if (m_swsCtx) { sws_freeContext(m_swsCtx); m_swsCtx = nullptr; }
    if (m_swrCtx) { swr_free(&m_swrCtx); m_swrCtx = nullptr; }
    if (m_codecCtx) { avcodec_free_context(&m_codecCtx); m_codecCtx = nullptr; }
}

IFACEMETHODIMP FFmpegUniversalMFT::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_INVALIDARG;
    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IMFTransform) {
        *ppvObject = static_cast<IMFTransform*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

IFACEMETHODIMP_(ULONG) FFmpegUniversalMFT::AddRef() { return ++m_refCount; }

IFACEMETHODIMP_(ULONG) FFmpegUniversalMFT::Release() {
    ULONG c = --m_refCount;
    if (c == 0) delete this;
    return c;
}

AVCodecID FFmpegUniversalMFT::MapSubtypeToAVCodecID(const GUID& majorType, const GUID& subtype) {
    if (majorType == MFMediaType_Video) {
        if (subtype == MFVideoFormat_HEVC || subtype == MFVideoFormat_H265) return AV_CODEC_ID_HEVC;
        if (subtype == MFVideoFormat_AV1) return AV_CODEC_ID_AV1;
        if (subtype == MFVideoFormat_VP9) return AV_CODEC_ID_VP9;
        if (subtype == MFVideoFormat_VP8) return AV_CODEC_ID_VP8;
        if (subtype == MFVideoFormat_MPEG2) return AV_CODEC_ID_MPEG2VIDEO;
        if (subtype == MFVideoFormat_MPG1) return AV_CODEC_ID_MPEG1VIDEO;
        if (subtype == MFVideoFormat_H264) return AV_CODEC_ID_H264;
        if (subtype == MFVideoFormat_WMV3) return AV_CODEC_ID_WMV3;
        if (subtype == MFVideoFormat_WVC1) return AV_CODEC_ID_VC1;
        if (subtype == MFVideoFormat_MJPG) return AV_CODEC_ID_MJPEG;
        // Fallback: interpret FourCC in Data1
        const AVCodecDescriptor* desc = avcodec_descriptor_get_by_name(reinterpret_cast<const char*>(&subtype.Data1));
        if (desc) return desc->id;
    } else if (majorType == MFMediaType_Audio) {
        if (subtype == MFAudioFormat_FLAC) return AV_CODEC_ID_FLAC;
        if (subtype == MFAudioFormat_ALAC) return AV_CODEC_ID_ALAC;
        if (subtype == MFAudioFormat_Dolby_AC3) return AV_CODEC_ID_AC3;
        if (subtype == MFAudioFormat_Dolby_DDPlus) return AV_CODEC_ID_EAC3;
        if (subtype == MFAudioFormat_DTS) return AV_CODEC_ID_DTS;
        if (subtype == MFAudioFormat_AAC) return AV_CODEC_ID_AAC;
        if (subtype == MFAudioFormat_MP3) return AV_CODEC_ID_MP3;
        if (subtype == MFAudioFormat_Opus || subtype == MFAudioFormat_Opus_Custom) return AV_CODEC_ID_OPUS;
        if (subtype == MFAudioFormat_Vorbis_Custom) return AV_CODEC_ID_VORBIS;
    }
    return AV_CODEC_ID_NONE;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetStreamLimits(DWORD* pdwInputMinimum, DWORD* pdwInputMaximum, DWORD* pdwOutputMinimum, DWORD* pdwOutputMaximum) {
    if (!pdwInputMinimum || !pdwInputMaximum || !pdwOutputMinimum || !pdwOutputMaximum) return E_POINTER;
    *pdwInputMinimum = *pdwInputMaximum = 1;
    *pdwOutputMinimum = *pdwOutputMaximum = 1;
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetStreamCount(DWORD* pcInputStreams, DWORD* pcOutputStreams) {
    if (!pcInputStreams || !pcOutputStreams) return E_POINTER;
    *pcInputStreams = 1;
    *pcOutputStreams = 1;
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetStreamIDs(DWORD, DWORD*, DWORD, DWORD*) {
    return E_NOTIMPL; // Fixed stream IDs 0 and 0
}

IFACEMETHODIMP FFmpegUniversalMFT::GetInputStreamInfo(DWORD dwInputStreamID, MFT_INPUT_STREAM_INFO* pStreamInfo) {
    if (dwInputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!pStreamInfo) return E_POINTER;
    ZeroMemory(pStreamInfo, sizeof(MFT_INPUT_STREAM_INFO));
    pStreamInfo->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_DOES_NOT_ADDREF;
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetOutputStreamInfo(DWORD dwOutputStreamID, MFT_OUTPUT_STREAM_INFO* pStreamInfo) {
    if (dwOutputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!pStreamInfo) return E_POINTER;
    ZeroMemory(pStreamInfo, sizeof(MFT_OUTPUT_STREAM_INFO));
    pStreamInfo->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE;
    if (m_isVideo) {
        pStreamInfo->cbSize = m_width * m_height * 3 / 2; // NV12 frame size
    } else {
        pStreamInfo->cbSize = m_sampleRate * m_channels * sizeof(float); // 1 second max buffer
    }
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetAttributes(IMFAttributes** pAttributes) { return E_NOTIMPL; }
IFACEMETHODIMP FFmpegUniversalMFT::GetInputStreamAttributes(DWORD, IMFAttributes**) { return E_NOTIMPL; }
IFACEMETHODIMP FFmpegUniversalMFT::GetOutputStreamAttributes(DWORD, IMFAttributes**) { return E_NOTIMPL; }
IFACEMETHODIMP FFmpegUniversalMFT::DeleteInputStream(DWORD) { return E_NOTIMPL; }
IFACEMETHODIMP FFmpegUniversalMFT::AddInputStreams(DWORD, DWORD*) { return E_NOTIMPL; }

IFACEMETHODIMP FFmpegUniversalMFT::GetInputAvailableType(DWORD dwInputStreamID, DWORD dwTypeIndex, IMFMediaType** ppType) {
    if (dwInputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!ppType) return E_POINTER;

    static const GUID supportedVideoSubtypes[] = {
        MFVideoFormat_HEVC, MFVideoFormat_AV1, MFVideoFormat_VP9,
        MFVideoFormat_VP8, MFVideoFormat_MPEG2, MFVideoFormat_H264, MFVideoFormat_MJPG
    };
    static const GUID supportedAudioSubtypes[] = {
        MFAudioFormat_FLAC, MFAudioFormat_ALAC, MFAudioFormat_Opus,
        MFAudioFormat_Dolby_AC3, MFAudioFormat_Dolby_DDPlus, MFAudioFormat_DTS
    };

    const DWORD videoCount = ARRAYSIZE(supportedVideoSubtypes);
    const DWORD audioCount = ARRAYSIZE(supportedAudioSubtypes);

    if (dwTypeIndex >= videoCount + audioCount) return MF_E_NO_MORE_TYPES;

    Microsoft::WRL::ComPtr<IMFMediaType> mediaType;
    HRESULT hr = MFCreateMediaType(&mediaType);
    if (FAILED(hr)) return hr;

    if (dwTypeIndex < videoCount) {
        mediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        mediaType->SetGUID(MF_MT_SUBTYPE, supportedVideoSubtypes[dwTypeIndex]);
    } else {
        mediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        mediaType->SetGUID(MF_MT_SUBTYPE, supportedAudioSubtypes[dwTypeIndex - videoCount]);
    }

    *ppType = mediaType.Detach();
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetOutputAvailableType(DWORD dwOutputStreamID, DWORD dwTypeIndex, IMFMediaType** ppType) {
    if (dwOutputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!ppType) return E_POINTER;
    if (!m_inputType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (dwTypeIndex > 0) return MF_E_NO_MORE_TYPES;

    Microsoft::WRL::ComPtr<IMFMediaType> outType;
    HRESULT hr = MFCreateMediaType(&outType);
    if (FAILED(hr)) return hr;

    if (m_isVideo) {
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, m_width, m_height);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        outType->SetUINT32(MF_MT_DEFAULT_STRIDE, m_width);
    } else {
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        outType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, m_channels);
        outType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, m_sampleRate);
        outType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
        outType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, m_channels * 4);
        outType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, m_sampleRate * m_channels * 4);
    }

    *ppType = outType.Detach();
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::SetInputType(DWORD dwInputStreamID, IMFMediaType* pType, DWORD dwFlags) {
    if (dwInputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!pType) return E_POINTER;

    GUID majorType{}, subtype{};
    if (FAILED(pType->GetGUID(MF_MT_MAJOR_TYPE, &majorType)) ||
        FAILED(pType->GetGUID(MF_MT_SUBTYPE, &subtype))) {
        return MF_E_INVALIDMEDIATYPE;
    }

    AVCodecID codecId = MapSubtypeToAVCodecID(majorType, subtype);
    if (codecId == AV_CODEC_ID_NONE) return MF_E_INVALIDMEDIATYPE;

    const AVCodec* codec = avcodec_find_decoder(codecId);
    if (!codec) return MF_E_INVALIDMEDIATYPE;

    if (dwFlags & MFT_SET_TYPE_TEST_ONLY) return S_OK;

    EnterCriticalSection(&m_cs);
    CleanupFFmpeg();

    m_isVideo = (majorType == MFMediaType_Video);
    m_codec = codec;
    m_codecCtx = avcodec_alloc_context3(m_codec);

    if (m_isVideo) {
        MFGetAttributeSize(pType, MF_MT_FRAME_SIZE, &m_width, &m_height);
        m_codecCtx->width = static_cast<int>(m_width);
        m_codecCtx->height = static_cast<int>(m_height);
    } else {
        pType->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &m_sampleRate);
        pType->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &m_channels);
        if (m_sampleRate == 0) m_sampleRate = 48000;
        if (m_channels == 0) m_channels = 2;
        m_codecCtx->sample_rate = static_cast<int>(m_sampleRate);
        av_channel_layout_default(&m_codecCtx->ch_layout, static_cast<int>(m_channels));
    }

    UINT32 extraSize = 0;
    if (SUCCEEDED(pType->GetBlobSize(MF_MT_USER_DATA, &extraSize)) && extraSize > 0) {
        m_codecCtx->extradata = static_cast<uint8_t*>(av_mallocz(extraSize + AV_INPUT_BUFFER_PADDING_SIZE));
        m_codecCtx->extradata_size = static_cast<int>(extraSize);
        pType->GetBlob(MF_MT_USER_DATA, m_codecCtx->extradata, extraSize, nullptr);
    }

    if (avcodec_open2(m_codecCtx, m_codec, nullptr) < 0) {
        CleanupFFmpeg();
        LeaveCriticalSection(&m_cs);
        return E_FAIL;
    }

    m_inputType = pType;
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::SetOutputType(DWORD dwOutputStreamID, IMFMediaType* pType, DWORD dwFlags) {
    if (dwOutputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!pType) return E_POINTER;
    if (!m_inputType) return MF_E_TRANSFORM_TYPE_NOT_SET;

    GUID majorType{}, subtype{};
    pType->GetGUID(MF_MT_MAJOR_TYPE, &majorType);
    pType->GetGUID(MF_MT_SUBTYPE, &subtype);

    if (m_isVideo && (majorType != MFMediaType_Video || subtype != MFVideoFormat_NV12)) {
        return MF_E_INVALIDMEDIATYPE;
    }
    if (!m_isVideo && (majorType != MFMediaType_Audio || subtype != MFAudioFormat_Float)) {
        return MF_E_INVALIDMEDIATYPE;
    }

    if (!(dwFlags & MFT_SET_TYPE_TEST_ONLY)) {
        m_outputType = pType;
    }
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetInputCurrentType(DWORD dwInputStreamID, IMFMediaType** ppType) {
    if (dwInputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!m_inputType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    return m_inputType.CopyTo(ppType);
}

IFACEMETHODIMP FFmpegUniversalMFT::GetOutputCurrentType(DWORD dwOutputStreamID, IMFMediaType** ppType) {
    if (dwOutputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!m_outputType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    return m_outputType.CopyTo(ppType);
}

IFACEMETHODIMP FFmpegUniversalMFT::GetInputStatus(DWORD dwInputStreamID, DWORD* pdwFlags) {
    if (dwInputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!pdwFlags) return E_POINTER;
    *pdwFlags = MFT_INPUT_STATUS_ACCEPT_DATA;
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::GetOutputStatus(DWORD* pdwFlags) {
    if (!pdwFlags) return E_POINTER;
    *pdwFlags = 0;
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::SetOutputBounds(LONGLONG, LONGLONG) { return E_NOTIMPL; }
IFACEMETHODIMP FFmpegUniversalMFT::ProcessEvent(DWORD, IMFMediaEvent*) { return E_NOTIMPL; }

IFACEMETHODIMP FFmpegUniversalMFT::ProcessMessage(MFT_MESSAGE_TYPE eMessage, ULONG_PTR) {
    EnterCriticalSection(&m_cs);
    if (m_codecCtx) {
        if (eMessage == MFT_MESSAGE_COMMAND_FLUSH) {
            avcodec_flush_buffers(m_codecCtx);
        } else if (eMessage == MFT_MESSAGE_COMMAND_DRAIN) {
            avcodec_send_packet(m_codecCtx, nullptr);
        }
    }
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::ProcessInput(DWORD dwInputStreamID, IMFSample* pSample, DWORD) {
    if (dwInputStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!pSample) return E_POINTER;
    if (!m_codecCtx) return MF_E_TRANSFORM_TYPE_NOT_SET;

    EnterCriticalSection(&m_cs);
    LONGLONG sampleTime = 0;
    if (SUCCEEDED(pSample->GetSampleTime(&sampleTime))) {
        m_lastTimestamp = sampleTime;
    }

    Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = pSample->ConvertToContiguousBuffer(&buffer);
    if (FAILED(hr)) {
        LeaveCriticalSection(&m_cs);
        return hr;
    }

    BYTE* data = nullptr;
    DWORD len = 0;
    buffer->Lock(&data, nullptr, &len);

    av_packet_unref(m_packet);
    if (av_new_packet(m_packet, static_cast<int>(len)) == 0) {
        std::memcpy(m_packet->data, data, len);
        m_packet->pts = m_lastTimestamp;
        avcodec_send_packet(m_codecCtx, m_packet);
    }

    buffer->Unlock();
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

IFACEMETHODIMP FFmpegUniversalMFT::ProcessOutput(DWORD, DWORD cOutputBufferCount, MFT_OUTPUT_DATA_BUFFER* pOutputSamples, DWORD* pdwStatus) {
    if (cOutputBufferCount < 1 || !pOutputSamples || !pOutputSamples[0].pSample) return E_INVALIDARG;
    if (!m_codecCtx) return MF_E_TRANSFORM_TYPE_NOT_SET;

    EnterCriticalSection(&m_cs);
    av_frame_unref(m_frame);
    int ret = avcodec_receive_frame(m_codecCtx, m_frame);
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
        LeaveCriticalSection(&m_cs);
        return MF_E_TRANSFORM_NEED_MORE_INPUT;
    }
    if (ret < 0) {
        LeaveCriticalSection(&m_cs);
        return E_FAIL;
    }

    IMFSample* outSample = pOutputSamples[0].pSample;
    Microsoft::WRL::ComPtr<IMFMediaBuffer> outBuffer;
    outSample->GetBufferByIndex(0, &outBuffer);

    BYTE* dstData = nullptr;
    DWORD maxLen = 0;
    outBuffer->Lock(&dstData, &maxLen, nullptr);

    if (m_isVideo) {
        UINT32 w = static_cast<UINT32>(m_frame->width);
        UINT32 h = static_cast<UINT32>(m_frame->height);
        DWORD nv12Size = w * h * 3 / 2;
        if (maxLen < nv12Size) {
            outBuffer->Unlock();
            LeaveCriticalSection(&m_cs);
            return MF_E_BUFFERTOOSMALL;
        }

        m_swsCtx = sws_getCachedContext(
            m_swsCtx, w, h, static_cast<AVPixelFormat>(m_frame->format),
            w, h, AV_PIX_FMT_NV12, SWS_BILINEAR, nullptr, nullptr, nullptr
        );

        uint8_t* dstPlanes[2] = { dstData, dstData + (w * h) };
        int dstStrides[2] = { static_cast<int>(w), static_cast<int>(w) };
        sws_scale(m_swsCtx, m_frame->data, m_frame->linesize, 0, h, dstPlanes, dstStrides);
        outBuffer->SetCurrentLength(nv12Size);
    } else {
        // Resample audio to interleaved 32-bit float PCM
        if (!m_swrCtx) {
            AVChannelLayout outLayout;
            av_channel_layout_default(&outLayout, static_cast<int>(m_channels));
            swr_alloc_set_opts2(
                &m_swrCtx, &outLayout, AV_SAMPLE_FMT_FLT, static_cast<int>(m_sampleRate),
                &m_frame->ch_layout, static_cast<AVSampleFormat>(m_frame->format), m_frame->sample_rate,
                0, nullptr
            );
            swr_init(m_swrCtx);
        }
        int outSamples = swr_get_out_samples(m_swrCtx, m_frame->nb_samples);
        DWORD outBytes = static_cast<DWORD>(outSamples * m_channels * sizeof(float));
        if (maxLen < outBytes) {
            outBuffer->Unlock();
            LeaveCriticalSection(&m_cs);
            return MF_E_BUFFERTOOSMALL;
        }
        int converted = swr_convert(m_swrCtx, &dstData, outSamples, const_cast<const uint8_t**>(m_frame->data), m_frame->nb_samples);
        outBuffer->SetCurrentLength(static_cast<DWORD>(std::max(0, converted) * m_channels * sizeof(float)));
    }

    outBuffer->Unlock();
    outSample->SetSampleTime(m_frame->pts != AV_NOPTS_VALUE ? m_frame->pts : m_lastTimestamp);
    if (pdwStatus) *pdwStatus = 0;

    LeaveCriticalSection(&m_cs);
    return S_OK;
}
