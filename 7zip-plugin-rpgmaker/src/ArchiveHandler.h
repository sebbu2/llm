#pragma once
#include "Guid.h"
#include "RgssContainer.h"
#include <atomic>
#include <string>
#include <vector>

namespace RpgMakerPlugin {

class CRpgArchiveHandler final : public IInArchive, public IOutArchive {
public:
    explicit CRpgArchiveHandler(RgssVersion version);
    ~CRpgArchiveHandler() override = default;

    // IUnknown
    HRESULT QueryInterface(REFIID iid, void** outObject) override;
    ULONG AddRef() override;
    ULONG Release() override;

    // IInArchive
    HRESULT Open(IInStream* stream, const uint64_t* maxCheckStartPosition, IArchiveOpenCallback* openCallback) override;
    HRESULT Close() override;
    HRESULT GetNumberOfItems(UInt32* numItems) override;
    HRESULT GetProperty(UInt32 index, PROPID propID, PROPVARIANT* value) override;
    HRESULT Extract(const UInt32* indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback* extractCallback) override;
    HRESULT GetArchiveProperty(PROPID propID, PROPVARIANT* value) override;
    HRESULT GetNumberOfProperties(UInt32* numProps) override;
    HRESULT GetPropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) override;
    HRESULT GetNumberOfArchiveProperties(UInt32* numProps) override;
    HRESULT GetArchivePropertyInfo(UInt32 index, BSTR* name, PROPID* propID, VARTYPE* varType) override;

    // IOutArchive
    HRESULT UpdateItems(ISequentialOutStream* outStream, UInt32 numItems, IArchiveUpdateCallback* updateCallback) override;
    HRESULT GetFileTimeType(UInt32* type) override;

private:
    std::atomic<ULONG> _refCount{1};
    RgssVersion _version;
    uint64_t _archiveFileTime = 0;
    RgssContainer _container;
    std::vector<VirtualListingItem> _listing;

    void RefreshListing();
};

} // namespace RpgMakerPlugin
