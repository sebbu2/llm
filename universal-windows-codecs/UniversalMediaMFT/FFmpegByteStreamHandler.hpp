#pragma once
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <wrl/client.h>
#include <atomic>
#include <vector>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}

// {D0F4E160-7C34-4B0D-9A53-9F6E1C3D4A02}
DEFINE_GUID(CLSID_FFmpegByteStreamHandler,
    0xd0f4e160, 0x7c34, 0x4b0d, 0x9a, 0x53, 0x9f, 0x6e, 0x1c, 0x3d, 0x4a, 0x02);

class FFmpegByteStreamHandler : public IMFByteStreamHandler {
private:
    std::atomic<ULONG> m_refCount{ 1 };

    struct StreamContext {
        IMFByteStream* byteStream;
    };

    static int ReadPacketCallback(void* opaque, uint8_t* buf, int buf_size);
    static int64_t SeekCallback(void* opaque, int64_t offset, int whence);

public:
    FFmpegByteStreamHandler() = default;
    virtual ~FFmpegByteStreamHandler() = default;

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override;
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;

    // IMFByteStreamHandler
    IFACEMETHODIMP BeginCreateObject(
        IMFByteStream* pByteStream,
        LPCWSTR pwszURL,
        DWORD dwFlags,
        IPropertyStore* pProps,
        IUnknown** ppIUnknownCancelCookie,
        IMFAsyncCallback* pCallback,
        IUnknown* punkState) override;

    IFACEMETHODIMP EndCreateObject(
        IMFAsyncResult* pResult,
        MF_OBJECT_TYPE* pObjectType,
        IUnknown** ppObject) override;

    IFACEMETHODIMP CancelObjectCreation(IUnknown* pIUnknownCancelCookie) override;
    IFACEMETHODIMP GetMaxNumberOfBytesRequiredForResolution(QWORD* pqwBytes) override;
};
