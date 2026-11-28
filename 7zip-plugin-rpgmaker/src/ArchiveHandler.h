#pragma once
#include "Guid.h"
#include "RgssContainer.h"
#include <atomic>
#include <string>
#include <vector>

namespace RpgMakerPlugin {

class CRpgArchiveHandler final : public IInArchive, public IOutArchive {
public:
    explicit CRpgArchiveHandler(RgssVersion version) noexcept;
    virtual ~CRpgArchiveHandler() noexcept = default;

    // IUnknown (all COM / 7-Zip interface methods are noexcept in 7-Zip SDK >= 23)
    HRESULT QueryInterface(REFIID iid, void** outObject) noexcept override;
    ULONG AddRef() noexcept override;
    ULONG Release() noexcept override;

    // IInArchive
    HRESULT Open(IInStream* stream, const UInt64* maxCheckStartPosition, IArchiveOpenCallback* openCallback) noexcept override;
    HRESULT Close() noexcept override;
    HRESULT GetNumberOfItems(UInt32* numItems) noexcept override;
    HRESULT GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) noexcept override;
    HRESULT Extract(const UInt32* indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback* extractCallback) noexcept override;
    HRESULT GetArchiveProperty(PROPID propID, PROPVARIANT* value) noexcept override;
    HRESULT GetNumberOfProperties(UInt32* numProps) noexcept override;
    HRESULT GetPropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) noexcept override;
    HRESULT GetNumberOfArchiveProperties(UInt32* numProps) noexcept override;
    HRESULT GetArchivePropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) noexcept override;

    // IOutArchive
    HRESULT UpdateItems(ISequentialOutStream* outStream, UInt32 numItems, IArchiveUpdateCallback* updateCallback) noexcept override;
    HRESULT GetFileTimeType(UInt32* type) noexcept override;

private:
    std::atomic<ULONG> _refCount{1};
    RgssVersion _version;
    uint64_t _archiveFileTime = 0;
    RgssContainer _container;
    std::vector<VirtualListingItem> _listing;

    void RefreshListing();
};

} // namespace RpgMakerPlugin
