#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>
#include <atomic>

enum class OpticalDiscType {
    Unknown,
    CDVideo_VCD_SVCD,
    DVD_Video,
    BluRay_BDMV,
    HD_DVD_HVDVD,
    TransportStream_DVB
};

struct MenuButtonDescriptor {
    uint32_t buttonId = 0;
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::wstring label;
    uint32_t targetTitle = 0;
    uint32_t targetChapter = 0;
    uint32_t targetPlaylist = 0;
};

struct DiscMenuState {
    OpticalDiscType discType = OpticalDiscType::Unknown;
    std::wstring discTitle;
    std::wstring menuDomain; // e.g., "TopMenu", "RootMenu", "PopupMenu", "VCD_PBC", "HDDVD_AdvMenu"
    uint32_t titleCount = 0;
    uint32_t currentTitle = 0;
    uint32_t chapterCount = 0;
    uint32_t currentChapter = 0;
    uint32_t highlightedButton = 0;
    bool aacsActive = false;
    bool bdplusActive = false;
    bool dvdcssActive = false;
    bool dvbcsaActive = false;
    std::vector<MenuButtonDescriptor> buttons;
    std::vector<uint8_t> menuOverlayBgra;
    uint32_t overlayWidth = 0;
    uint32_t overlayHeight = 0;
};

class OpticalDiscMenuEngine {
private:
    std::atomic<ULONG> m_refCount{ 1 };
    CRITICAL_SECTION m_cs;
    std::wstring m_sourcePath;
    DiscMenuState m_state;

    // Opaque handles managed when ENABLE_OPTICAL_DISC_STACK=1
    void* m_dvdnavCtx = nullptr;
    void* m_dvdreadCtx = nullptr;
    void* m_dvdcssHandle = nullptr;
    void* m_bdHandle = nullptr;
    void* m_aacsHandle = nullptr;
    void* m_bdplusHandle = nullptr;
    void* m_dvbpsiHandle = nullptr;
    void* m_dvbcsaKey = nullptr;

    void ReleaseStackHandles();
    OpticalDiscType DetectDiscType(const std::wstring& path);
    void InitializeCdVideoMenus(const std::wstring& path);
    void InitializeDvdMenus(const std::wstring& path);
    void InitializeBluRayMenus(const std::wstring& path);
    void InitializeHdDvdMenus(const std::wstring& path);
    void InitializeDvbStream(const std::wstring& path);
    void RasterizeMenuOverlay();

public:
    OpticalDiscMenuEngine();
    virtual ~OpticalDiscMenuEngine();

    HRESULT OpenSource(const std::wstring& pathOrIso);
    HRESULT GetMenuState(DiscMenuState* outState);
    HRESULT SelectMenuButton(uint32_t buttonId);
    HRESULT ActivateMenuButton(uint32_t buttonId);
    HRESULT JumpToTitle(uint32_t titleIndex);
    HRESULT JumpToChapter(uint32_t chapterIndex);
    HRESULT ReturnToRootMenu();
    HRESULT DecryptDvbTsPacket(uint8_t* tsPacket188, size_t len);
};
