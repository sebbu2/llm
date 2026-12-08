#include "7z_interfaces.h"
#include "QspParser.hpp"
#include <atomic>
#include <vector>
#include <string>
#include <cstring>

struct VirtualFile {
    std::wstring name;
    std::string content;
};

class CQspHandler : public IInArchive {
private:
    std::atomic<ULONG> _refCount{1};
    QspParser _parser;
    std::vector<VirtualFile> _items;
    uint64_t _rawSize = 0;

    static void SetPropString(PROPVARIANT* prop, const std::wstring& str) {
        prop->vt = VT_BSTR;
#ifdef _WIN32
        prop->bstrVal = SysAllocStringLen(str.c_str(), static_cast<UINT>(str.size()));
#else
        prop->bstrVal = nullptr;
#endif
    }

	static void SetPropU64(PROPVARIANT* prop, uint64_t v) {
        prop->vt = VT_UI8;
#ifdef _WIN32
        prop->uhVal.QuadPart = v;
#else
        prop->uhVal = v;
#endif
    }

    static bool IsGuidEqual(REFIID a, REFIID b) {
        return std::memcmp(&a, &b, sizeof(GUID)) == 0;
    }

public:
    ULONG STDMETHODCALLTYPE AddRef() override { return ++_refCount; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG res = --_refCount;
        if (res == 0) delete this;
        return res;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_INVALIDARG;
        if (IsGuidEqual(riid, IID_IInArchive)) {
            *ppvObject = static_cast<IInArchive*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE Open(IInStream* stream, const uint64_t* /*maxCheckStartPosition*/, IArchiveOpenCallback* /*openCallback*/) override {
        Close();
        if (!stream) return E_INVALIDARG;

        uint64_t endPos = 0;
        if (stream->Seek(0, 2 /*STREAM_SEEK_END*/, &endPos) != S_OK) return S_FALSE;
        if (endPos == 0 || endPos > 256 * 1024 * 1024) return S_FALSE; // Limite sécurité 256 Mo
        stream->Seek(0, 0 /*STREAM_SEEK_SET*/, nullptr);

        std::vector<uint8_t> buffer(static_cast<size_t>(endPos));
        size_t totalRead = 0;
        while (totalRead < buffer.size()) {
            uint32_t readNow = 0;
            uint32_t toRead = static_cast<uint32_t>(std::min<size_t>(buffer.size() - totalRead, 65536));
            if (stream->Read(buffer.data() + totalRead, toRead, &readNow) != S_OK || readNow == 0) break;
            totalRead += readNow;
        }
        buffer.resize(totalRead);
        _rawSize = totalRead;

        if (!_parser.Parse(buffer)) {
            return S_FALSE; // Indique à 7-Zip que ce n'est pas une archive QSP valide
        }

        // Création des fichiers virtuels exposés dans 7-Zip
        if (_parser.fileType == QspFileType::QspModern || _parser.fileType == QspFileType::QspOldGam) {
            _items.push_back({ L"game.qsps", _parser.GenerateQsps() });
            _items.push_back({ L"game.txt",  _parser.GenerateNormalTxt() });
        } else if (_parser.fileType == QspFileType::QspsScript) {
            _items.push_back({ L"script.txt", _parser.GenerateNormalTxt() });
        } else if (_parser.fileType == QspFileType::QspSavedGame) {
            _items.push_back({ L"savegame.txt", _parser.GenerateNormalTxt() });
        }

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Close() override {
        _items.clear();
        _parser = QspParser{};
        _rawSize = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetNumberOfItems(uint32_t* numItems) override {
        if (!numItems) return E_INVALIDARG;
        *numItems = static_cast<uint32_t>(_items.size());
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetProperty(uint32_t index, uint32_t propID, PROPVARIANT* value) override {
        if (!value || index >= _items.size()) return E_INVALIDARG;
        value->vt = VT_EMPTY;

        const auto& item = _items[index];
        switch (propID) {
            case kpidPath:
                SetPropString(value, item.name);
                break;
            case kpidIsDir:
                value->vt = VT_BOOL;
                value->boolVal = VARIANT_FALSE;
                break;
            case kpidSize:
                SetPropU64(value, item.content.size());
                break;
            case kpidPackSize:
                SetPropU64(value, _rawSize / (_items.empty() ? 1 : _items.size()));
                break;
            case kpidEncrypted:
                value->vt = VT_BOOL;
                value->boolVal = _parser.isEncrypted ? VARIANT_TRUE : VARIANT_FALSE;
                break;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Extract(const uint32_t* indices, uint32_t numItems, int32_t testMode, IArchiveExtractCallback* extractCallback) override {
        if (!extractCallback) return E_INVALIDARG;

        bool allFilesMode = (numItems == static_cast<uint32_t>(-1));
        uint32_t count = allFilesMode ? static_cast<uint32_t>(_items.size()) : numItems;

        // Vérification du mot de passe si le fichier .qsp en exige un
        if (false && _parser.isEncrypted) {
            ICryptoGetTextPassword* getTextPassword = nullptr;
            if (extractCallback->QueryInterface(IID_ICryptoGetTextPassword, reinterpret_cast<void**>(&getTextPassword)) == S_OK && getTextPassword) {
                BSTR userPassBstr = nullptr;
                HRESULT pwRes = getTextPassword->CryptoGetTextPassword(&userPassBstr);
                getTextPassword->Release();

                if (pwRes != S_OK || !userPassBstr) {
                    return E_ABORT;
                }

                std::u16string userPass(reinterpret_cast<const char16_t*>(userPassBstr));
#ifdef _WIN32
                SysFreeString(userPassBstr);
#endif
                if (userPass != _parser.password) {
                    // Signale à 7-Zip un mot de passe erroné sur chaque fichier demandé
                    for (uint32_t i = 0; i < count; ++i) {
                        uint32_t idx = allFilesMode ? i : indices[i];
                        ISequentialOutStream* outStream = nullptr;
                        extractCallback->GetStream(idx, &outStream, testMode ? NArchive::NExtract::NAskMode::kTest : NArchive::NExtract::NAskMode::kExtract);
                        if (outStream) outStream->Release();
                        extractCallback->PrepareOperation(testMode ? NArchive::NExtract::NAskMode::kTest : NArchive::NExtract::NAskMode::kExtract);
                        extractCallback->SetOperationResult(NArchive::NExtract::NOperationResult::kWrongPassword);
                    }
                    return S_OK;
                }
            } else {
                return E_ABORT;
            }
        }

        uint64_t totalSize = 0;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t idx = allFilesMode ? i : indices[i];
            if (idx < _items.size()) totalSize += _items[idx].content.size();
        }
        extractCallback->SetTotal(totalSize);

        uint64_t completed = 0;
        int32_t askMode = testMode ? NArchive::NExtract::NAskMode::kTest : NArchive::NExtract::NAskMode::kExtract;

        for (uint32_t i = 0; i < count; ++i) {
            uint32_t idx = allFilesMode ? i : indices[i];
            if (idx >= _items.size()) continue;

            ISequentialOutStream* outStream = nullptr;
            HRESULT res = extractCallback->GetStream(idx, &outStream, askMode);
            if (res != S_OK) return res;

            if (!testMode && !outStream) continue;

            extractCallback->PrepareOperation(askMode);

            const std::string& data = _items[idx].content;
            if (!testMode && outStream && !data.empty()) {
                uint32_t written = 0;
                outStream->Write(data.data(), static_cast<uint32_t>(data.size()), &written);
            }
            if (outStream) outStream->Release();

            completed += data.size();
            extractCallback->SetCompleted(&completed);
            extractCallback->SetOperationResult(NArchive::NExtract::NOperationResult::kOK);
        }

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetArchiveProperty(uint32_t propID, PROPVARIANT* value) override {
        if (!value) return E_INVALIDARG;
        value->vt = VT_EMPTY;
        if (propID == kpidComment && !_parser.generatorInfo.empty()) {
            std::wstring comment(_parser.generatorInfo.begin(), _parser.generatorInfo.end());
            SetPropString(value, comment);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetNumberOfProperties(uint32_t* numProps) override {
        if (!numProps) return E_INVALIDARG;
        *numProps = 5;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPropertyInfo(uint32_t index, BSTR* name, uint32_t* propID, uint16_t* varType) override {
        if (name) *name = nullptr;
        switch (index) {
            case 0: *propID = kpidPath; *varType = VT_BSTR; break;
            case 1: *propID = kpidIsDir; *varType = VT_BOOL; break;
            case 2: *propID = kpidSize; *varType = VT_UI8; break;
            case 3: *propID = kpidPackSize; *varType = VT_UI8; break;
            case 4: *propID = kpidEncrypted; *varType = VT_BOOL; break;
            default: return E_INVALIDARG;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetNumberOfArchiveProperties(uint32_t* numProps) override {
        if (!numProps) return E_INVALIDARG;
        *numProps = 1;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetArchivePropertyInfo(uint32_t index, BSTR* name, uint32_t* propID, uint16_t* varType) override {
        if (index != 0) return E_INVALIDARG;
        if (name) *name = nullptr;
        *propID = kpidComment;
        *varType = VT_BSTR;
        return S_OK;
    }
};

IInArchive* CreateQspArchiveHandler() {
    return new CQspHandler();
}
