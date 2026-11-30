#pragma once
#include "Guid.h"
#include "SaveCodec.h"
#include <atomic>
#include <string>
#include <vector>

namespace RpgMakerPlugin {

// Opens one RPG Maker save file (.rxdata/.rvdata/.rvdata2, .rpgsave, .rmmzsave) as a tiny archive:
//   <name>.<ext>   the save file itself (extracts byte-for-byte)
//   <name>.json    its readable JSON conversion (editing it and updating the archive converts it back)
class CRpgSaveHandler final : public IInArchive, public IOutArchive {
public:
    explicit CRpgSaveHandler(SaveKind kind) noexcept;
    virtual ~CRpgSaveHandler() noexcept = default;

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
    SaveKind _kind;
    bool _opened = false;
    SaveArchive _archive;

    size_t ItemCount() const noexcept { return _opened ? (_archive.hasJson ? 2u : 1u) : 0u; }
};

} // namespace RpgMakerPlugin
