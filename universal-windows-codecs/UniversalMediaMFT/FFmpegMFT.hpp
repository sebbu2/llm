#pragma once
#include <mfapi.h>
#include <mftransform.h>
#include <mfidl.h>
#include <mferror.h>
#include <wrl/client.h>
#include <atomic>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}

// {C9E3D05F-6B23-4A9C-8F42-8E5D0B2C3F01}
DEFINE_GUID(CLSID_FFmpegUniversalMFT,
    0xc9e3d05f, 0x6b23, 0x4a9c, 0x8f, 0x42, 0x8e, 0x5d, 0x0b, 0x2c, 0x3f, 0x01);

class FFmpegUniversalMFT : public IMFTransform {
private:
    std::atomic<ULONG> m_refCount{ 1 };
    CRITICAL_SECTION m_cs;

    Microsoft::WRL::ComPtr<IMFMediaType> m_inputType;
    Microsoft::WRL::ComPtr<IMFMediaType> m_outputType;

    bool m_isVideo = true;
    const AVCodec* m_codec = nullptr;
    AVCodecContext* m_codecCtx = nullptr;
    SwsContext* m_swsCtx = nullptr;
    SwrContext* m_swrCtx = nullptr;
    AVFrame* m_frame = nullptr;
    AVPacket* m_packet = nullptr;

    UINT32 m_width = 0;
    UINT32 m_height = 0;
    UINT32 m_sampleRate = 48000;
    UINT32 m_channels = 2;
    LONGLONG m_lastTimestamp = 0;

    AVCodecID MapSubtypeToAVCodecID(const GUID& majorType, const GUID& subtype);
    void CleanupFFmpeg();

public:
    FFmpegUniversalMFT();
    virtual ~FFmpegUniversalMFT();

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override;
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;

    // IMFTransform
    IFACEMETHODIMP GetStreamLimits(DWORD* pdwInputMinimum, DWORD* pdwInputMaximum, DWORD* pdwOutputMinimum, DWORD* pdwOutputMaximum) override;
    IFACEMETHODIMP GetStreamCount(DWORD* pcInputStreams, DWORD* pcOutputStreams) override;
    IFACEMETHODIMP GetStreamIDs(DWORD dwInputIDArraySize, DWORD* pdwInputIDs, DWORD dwOutputIDArraySize, DWORD* pdwOutputIDs) override;
    IFACEMETHODIMP GetInputStreamInfo(DWORD dwInputStreamID, MFT_INPUT_STREAM_INFO* pStreamInfo) override;
    IFACEMETHODIMP GetOutputStreamInfo(DWORD dwOutputStreamID, MFT_OUTPUT_STREAM_INFO* pStreamInfo) override;
    IFACEMETHODIMP GetAttributes(IMFAttributes** pAttributes) override;
    IFACEMETHODIMP GetInputStreamAttributes(DWORD dwInputStreamID, IMFAttributes** pAttributes) override;
    IFACEMETHODIMP GetOutputStreamAttributes(DWORD dwOutputStreamID, IMFAttributes** pAttributes) override;
    IFACEMETHODIMP DeleteInputStream(DWORD dwStreamID) override;
    IFACEMETHODIMP AddInputStreams(DWORD cStreams, DWORD* adwStreamIDs) override;
    IFACEMETHODIMP GetInputAvailableType(DWORD dwInputStreamID, DWORD dwTypeIndex, IMFMediaType** ppType) override;
    IFACEMETHODIMP GetOutputAvailableType(DWORD dwOutputStreamID, DWORD dwTypeIndex, IMFMediaType** ppType) override;
    IFACEMETHODIMP SetInputType(DWORD dwInputStreamID, IMFMediaType* pType, DWORD dwFlags) override;
    IFACEMETHODIMP SetOutputType(DWORD dwOutputStreamID, IMFMediaType* pType, DWORD dwFlags) override;
    IFACEMETHODIMP GetInputCurrentType(DWORD dwInputStreamID, IMFMediaType** ppType) override;
    IFACEMETHODIMP GetOutputCurrentType(DWORD dwOutputStreamID, IMFMediaType** ppType) override;
    IFACEMETHODIMP GetInputStatus(DWORD dwInputStreamID, DWORD* pdwFlags) override;
    IFACEMETHODIMP GetOutputStatus(DWORD* pdwFlags) override;
    IFACEMETHODIMP SetOutputBounds(LONGLONG hnsLowerBound, LONGLONG hnsUpperBound) override;
    IFACEMETHODIMP ProcessEvent(DWORD dwInputStreamID, IMFMediaEvent* pEvent) override;
    IFACEMETHODIMP ProcessMessage(MFT_MESSAGE_TYPE eMessage, ULONG_PTR ulParam) override;
    IFACEMETHODIMP ProcessInput(DWORD dwInputStreamID, IMFSample* pSample, DWORD dwFlags) override;
    IFACEMETHODIMP ProcessOutput(DWORD dwFlags, DWORD cOutputBufferCount, MFT_OUTPUT_DATA_BUFFER* pOutputSamples, DWORD* pdwStatus) override;
};
