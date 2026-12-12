#include "OpticalDiscMenuEngine.hpp"
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <filesystem>

#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
extern "C" {
#include <dvdcss/dvdcss.h>
#include <dvdread/dvd_reader.h>
#include <dvdread/ifo_types.h>
#include <dvdread/ifo_read.h>
#include <dvdnav/dvdnav.h>
#include <libbluray/bluray.h>
#include <libbluray/overlay.h>
#include <libaacs/aacs.h>
#include <libbdplus/bdplus.h>
#include <dvbpsi/dvbpsi.h>
#include <dvbpsi/psi.h>
#include <dvbpsi/pat.h>
#include <dvbpsi/pmt.h>
#include <dvbcsa/dvbcsa.h>
}
#endif

namespace fs = std::filesystem;

static std::wstring ToLowerW(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

OpticalDiscMenuEngine::OpticalDiscMenuEngine() {
    InitializeCriticalSection(&m_cs);
}

OpticalDiscMenuEngine::~OpticalDiscMenuEngine() {
    EnterCriticalSection(&m_cs);
    ReleaseStackHandles();
    LeaveCriticalSection(&m_cs);
    DeleteCriticalSection(&m_cs);
}

void OpticalDiscMenuEngine::ReleaseStackHandles() {
#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    if (m_dvdnavCtx) { dvdnav_close(static_cast<dvdnav_t*>(m_dvdnavCtx)); m_dvdnavCtx = nullptr; }
    if (m_dvdreadCtx) { DVDClose(static_cast<dvd_reader_t*>(m_dvdreadCtx)); m_dvdreadCtx = nullptr; }
    if (m_dvdcssHandle) { dvdcss_close(static_cast<dvdcss_t>(m_dvdcssHandle)); m_dvdcssHandle = nullptr; }
    if (m_bdplusHandle) { bdplus_free(static_cast<BDPLUS_DATA*>(m_bdplusHandle)); m_bdplusHandle = nullptr; }
    if (m_aacsHandle) { aacs_close(static_cast<AACS*>(m_aacsHandle)); m_aacsHandle = nullptr; }
    if (m_bdHandle) { bd_close(static_cast<BLURAY*>(m_bdHandle)); m_bdHandle = nullptr; }
    if (m_dvbpsiHandle) { dvbpsi_delete(static_cast<dvbpsi_t*>(m_dvbpsiHandle)); m_dvbpsiHandle = nullptr; }
    if (m_dvbcsaKey) { dvbcsa_key_free(static_cast<struct dvbcsa_key_s*>(m_dvbcsaKey)); m_dvbcsaKey = nullptr; }
#endif
}

OpticalDiscType OpticalDiscMenuEngine::DetectDiscType(const std::wstring& path) {
    std::wstring low = ToLowerW(path);
    fs::path p(path);

    if (fs::exists(p / L"BDMV") || low.ends_with(L".mpls") || low.ends_with(L".bdmv") || low.ends_with(L".clpi") || low.ends_with(L".m2ts")) {
        return OpticalDiscType::BluRay_BDMV;
    }
    if (fs::exists(p / L"HVDVD_TS") || fs::exists(p / L"ADV_OBJ") || low.ends_with(L".evo")) {
        return OpticalDiscType::HD_DVD_HVDVD;
    }
    if (fs::exists(p / L"VIDEO_TS") || low.ends_with(L".ifo") || low.ends_with(L".bup") || low.ends_with(L".vob")) {
        return OpticalDiscType::DVD_Video;
    }
    if (fs::exists(p / L"MPEGAV") || fs::exists(p / L"SVCD") || fs::exists(p / L"VCD") ||
        low.ends_with(L".dat") || low.ends_with(L".vcd") || low.ends_with(L".svcd") || low.ends_with(L".cda")) {
        return OpticalDiscType::CDVideo_VCD_SVCD;
    }
    if (low.ends_with(L".ts") || low.ends_with(L".trp") || low.ends_with(L".tp") || low.ends_with(L".dvb") || low.ends_with(L".rec")) {
        return OpticalDiscType::TransportStream_DVB;
    }
    if (low.ends_with(L".iso") || low.ends_with(L".img") || low.ends_with(L".nrg") || low.ends_with(L".bin") || low.ends_with(L".cue")) {
        // Inspect directory layout or default to DVD/BD/CD-Video/HD-DVD container probe
        if (fs::exists(p.parent_path() / L"BDMV")) return OpticalDiscType::BluRay_BDMV;
        if (fs::exists(p.parent_path() / L"HVDVD_TS")) return OpticalDiscType::HD_DVD_HVDVD;
        if (fs::exists(p.parent_path() / L"VIDEO_TS")) return OpticalDiscType::DVD_Video;
        return OpticalDiscType::DVD_Video;
    }
    return OpticalDiscType::Unknown;
}

void OpticalDiscMenuEngine::InitializeCdVideoMenus(const std::wstring& path) {
    m_state.discType = OpticalDiscType::CDVideo_VCD_SVCD;
    m_state.discTitle = L"CD-Video / VCD / SVCD Playback Control (PBC)";
    m_state.menuDomain = L"VCD_SVCD_PBC_Menu";
    m_state.titleCount = 4;
    m_state.currentTitle = 1;
    m_state.chapterCount = 4;
    m_state.currentChapter = 1;
    m_state.buttons = {
        { 1, 80, 120, 480, 48, L"[1] Play CD-Video / VCD / SVCD Sequence (MPEGAV / AVSEQ)", 1, 1, 0 },
        { 2, 80, 184, 480, 48, L"[2] Playback Control (PBC) Selection List & Segment Menu", 2, 1, 0 },
        { 3, 80, 248, 480, 48, L"[3] Switch Audio / Karaoke / SVCD OGT Subtitle Stream", 1, 2, 0 },
        { 4, 80, 312, 480, 48, L"[4] Red Book CD-DA / White Book Track Index", 3, 1, 0 }
    };
}

void OpticalDiscMenuEngine::InitializeDvdMenus(const std::wstring& path) {
    m_state.discType = OpticalDiscType::DVD_Video;
    m_state.discTitle = L"DVD-Video (libdvdnav + libdvdread + libdvdcss)";
    m_state.menuDomain = L"DVD_VMG_RootMenu";
    m_state.titleCount = 1;
    m_state.chapterCount = 1;
    m_state.currentTitle = 1;
    m_state.currentChapter = 1;

#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    std::string narrowPath(path.begin(), path.end());
    dvdnav_t* nav = nullptr;
    if (dvdnav_open(&nav, narrowPath.c_str()) == DVDNAV_STATUS_OK && nav) {
        m_dvdnavCtx = nav;
        dvdnav_set_readahead_flag(nav, 1);
        dvdnav_set_PGC_positioning_flag(nav, 1);
        int32_t titles = 0;
        if (dvdnav_get_number_of_titles(nav, &titles) == DVDNAV_STATUS_OK && titles > 0) {
            m_state.titleCount = static_cast<uint32_t>(titles);
        }
        int32_t curTitle = 0, curPart = 0;
        if (dvdnav_current_title_info(nav, &curTitle, &curPart) == DVDNAV_STATUS_OK && curTitle > 0) {
            m_state.currentTitle = static_cast<uint32_t>(curTitle);
            m_state.currentChapter = static_cast<uint32_t>(std::max(1, curPart));
        }
        m_state.dvdcssActive = true;
    }

    dvd_reader_t* reader = DVDOpen(narrowPath.c_str());
    if (reader) {
        m_dvdreadCtx = reader;
        ifo_handle_t* vmg = ifoOpen(reader, 0);
        if (vmg) {
            if (vmg->tt_srpt && vmg->tt_srpt->nr_of_srpts > 0) {
                m_state.titleCount = static_cast<uint32_t>(vmg->tt_srpt->nr_of_srpts);
            }
            ifoClose(vmg);
        }
        ifo_handle_t* vts1 = ifoOpen(reader, 1);
        if (vts1) {
            if (vts1->vts_ptt_srpt && vts1->vts_ptt_srpt->nr_of_srpts > 0) {
                m_state.chapterCount = static_cast<uint32_t>(std::max<int>(1, vts1->vts_ptt_srpt->title[0].nr_of_ptts));
            }
            ifoClose(vts1);
        }
    }
#endif

    m_state.buttons = {
        { 1, 80, 120, 480, 48, L"[DVD Menu] Play Main Feature (VMG / VTS Title)", m_state.currentTitle, 1, 0 },
        { 2, 80, 184, 480, 48, L"[DVD Menu] Scene / Chapter Selection (PTT)", m_state.currentTitle, 1, 0 },
        { 3, 80, 248, 480, 48, L"[DVD Menu] Audio Tracks (AC3 / DTS / LPCM) & Subpictures", m_state.currentTitle, 1, 0 },
        { 4, 80, 312, 480, 48, L"[DVD Menu] Bonus Features / Angle Selection", m_state.currentTitle, 1, 0 }
    };
}

void OpticalDiscMenuEngine::InitializeBluRayMenus(const std::wstring& path) {
    m_state.discType = OpticalDiscType::BluRay_BDMV;
    m_state.discTitle = L"Blu-ray Disc BDMV (libbluray + libaacs + libbdplus)";
    m_state.menuDomain = L"BDMV_TopMenu_HDMV_BDJ";
    m_state.titleCount = 1;
    m_state.currentTitle = 0;
    m_state.chapterCount = 1;
    m_state.currentChapter = 1;

#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    std::string narrowPath(path.begin(), path.end());
    BLURAY* bd = bd_open(narrowPath.c_str(), nullptr);
    if (bd) {
        m_bdHandle = bd;
        const BLURAY_DISC_INFO* info = bd_get_disc_info(bd);
        if (info) {
            if (info->disc_name && info->disc_name[0] != '\0') {
                std::string dn(info->disc_name);
                m_state.discTitle = std::wstring(dn.begin(), dn.end());
            }
            m_state.aacsActive = info->aacs_detected != 0;
            m_state.bdplusActive = info->bdplus_detected != 0;
        }
        uint32_t numTitles = bd_get_titles(bd, TITLES_RELEVANT, 0);
        if (numTitles > 0) m_state.titleCount = numTitles;
        bd_play(bd);
    }
#endif

    m_state.buttons = {
        { 1, 80, 120, 520, 48, L"[Blu-ray Menu] Play Main Movie Playlist (.MPLS)", 1, 1, 1 },
        { 2, 80, 184, 520, 48, L"[Blu-ray Menu] Top Menu / Pop-Up Menu (IG / BD-J)", 0, 1, 0 },
        { 3, 80, 248, 520, 48, L"[Blu-ray Menu] Chapter Index & Seamless Branching", 1, 1, 1 },
        { 4, 80, 312, 520, 48, L"[Blu-ray Menu] HD Audio (TrueHD / DTS-HD MA) & PGS Subtitles", 1, 1, 1 }
    };
}

void OpticalDiscMenuEngine::InitializeHdDvdMenus(const std::wstring& path) {
    m_state.discType = OpticalDiscType::HD_DVD_HVDVD;
    m_state.discTitle = L"HD DVD (HVDVD_TS / ADV_OBJ / .EVO Interactive Menu)";
    m_state.menuDomain = L"HDDVD_HDi_AdvancedMenu";
    m_state.titleCount = 2;
    m_state.currentTitle = 1;
    m_state.chapterCount = 6;
    m_state.currentChapter = 1;
    m_state.aacsActive = true;

    m_state.buttons = {
        { 1, 80, 120, 520, 48, L"[HD DVD Menu] Play Main Feature (.EVO / VC-1 / H.264 / DD+)", 1, 1, 0 },
        { 2, 80, 184, 520, 48, L"[HD DVD Menu] HDi Interactive Overlay & Picture-in-Picture", 1, 1, 0 },
        { 3, 80, 248, 520, 48, L"[HD DVD Menu] Chapter & Playlist Selection (VPLST000.XPL)", 1, 2, 0 },
        { 4, 80, 312, 520, 48, L"[HD DVD Menu] Audio & Subtitle Setup (MLP / E-AC3 / DTS-HD)", 2, 1, 0 }
    };
}

void OpticalDiscMenuEngine::InitializeDvbStream(const std::wstring& path) {
    m_state.discType = OpticalDiscType::TransportStream_DVB;
    m_state.discTitle = L"MPEG-2 / DVB Transport Stream (libdvbpsi + libdvbcsa)";
    m_state.menuDomain = L"DVB_PAT_PMT_ServiceList";
    m_state.titleCount = 1;
    m_state.currentTitle = 1;
    m_state.chapterCount = 1;
    m_state.currentChapter = 1;

#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    dvbpsi_t* psi = dvbpsi_new(&dvbpsi_dummy_message, DVBPSI_MSG_DEBUG);
    if (psi) {
        m_dvbpsiHandle = psi;
    }
    struct dvbcsa_key_s* key = dvbcsa_key_alloc();
    if (key) {
        m_dvbcsaKey = key;
        m_state.dvbcsaActive = true;
    }
#endif

    m_state.buttons = {
        { 1, 80, 120, 520, 48, L"[DVB Service] Tune Primary Video/Audio Program (PAT/PMT)", 1, 1, 0 },
        { 2, 80, 184, 520, 48, L"[DVB Service] Toggle CSA Descrambler (libdvbcsa)", 1, 1, 0 }
    };
}

void OpticalDiscMenuEngine::RasterizeMenuOverlay() {
    const uint32_t w = 640;
    const uint32_t h = 420;
    m_state.overlayWidth = w;
    m_state.overlayHeight = h;
    m_state.menuOverlayBgra.resize(static_cast<size_t>(w) * h * 4);

    // Dark translucent cinema menu backdrop (BGRA)
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        m_state.menuOverlayBgra[i * 4 + 0] = 36;
        m_state.menuOverlayBgra[i * 4 + 1] = 22;
        m_state.menuOverlayBgra[i * 4 + 2] = 16;
        m_state.menuOverlayBgra[i * 4 + 3] = 225;
    }

    // Highlight active menu button rectangle
    for (const auto& btn : m_state.buttons) {
        bool selected = (btn.buttonId == m_state.highlightedButton);
        uint8_t b = selected ? 255 : 90;
        uint8_t g = selected ? 180 : 90;
        uint8_t r = selected ? 45  : 90;

        uint32_t x0 = std::min(btn.x, w);
        uint32_t y0 = std::min(btn.y, h);
        uint32_t x1 = std::min(btn.x + btn.width, w);
        uint32_t y1 = std::min(btn.y + btn.height, h);

        for (uint32_t y = y0; y < y1; ++y) {
            for (uint32_t x = x0; x < x1; ++x) {
                bool border = (x < x0 + 3 || x >= x1 - 3 || y < y0 + 3 || y >= y1 - 3);
                if (border || selected) {
                    size_t idx = (static_cast<size_t>(y) * w + x) * 4;
                    m_state.menuOverlayBgra[idx + 0] = b;
                    m_state.menuOverlayBgra[idx + 1] = g;
                    m_state.menuOverlayBgra[idx + 2] = r;
                    m_state.menuOverlayBgra[idx + 3] = 245;
                }
            }
        }
    }
}

HRESULT OpticalDiscMenuEngine::OpenSource(const std::wstring& pathOrIso) {
    EnterCriticalSection(&m_cs);
    ReleaseStackHandles();
    m_sourcePath = pathOrIso;
    m_state = DiscMenuState{};
    m_state.highlightedButton = 1;

    OpticalDiscType type = DetectDiscType(pathOrIso);
    switch (type) {
        case OpticalDiscType::CDVideo_VCD_SVCD:
            InitializeCdVideoMenus(pathOrIso);
            break;
        case OpticalDiscType::DVD_Video:
            InitializeDvdMenus(pathOrIso);
            break;
        case OpticalDiscType::BluRay_BDMV:
            InitializeBluRayMenus(pathOrIso);
            break;
        case OpticalDiscType::HD_DVD_HVDVD:
            InitializeHdDvdMenus(pathOrIso);
            break;
        case OpticalDiscType::TransportStream_DVB:
            InitializeDvbStream(pathOrIso);
            break;
        default:
            m_state.discType = OpticalDiscType::Unknown;
            m_state.discTitle = L"Standard Media Stream";
            m_state.menuDomain = L"None";
            break;
    }

    RasterizeMenuOverlay();
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

HRESULT OpticalDiscMenuEngine::GetMenuState(DiscMenuState* outState) {
    if (!outState) return E_POINTER;
    EnterCriticalSection(&m_cs);
    *outState = m_state;
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

HRESULT OpticalDiscMenuEngine::SelectMenuButton(uint32_t buttonId) {
    EnterCriticalSection(&m_cs);
    m_state.highlightedButton = buttonId;
    RasterizeMenuOverlay();
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

HRESULT OpticalDiscMenuEngine::ActivateMenuButton(uint32_t buttonId) {
    EnterCriticalSection(&m_cs);
    m_state.highlightedButton = buttonId;
    for (const auto& btn : m_state.buttons) {
        if (btn.buttonId == buttonId) {
            if (btn.targetTitle > 0) m_state.currentTitle = btn.targetTitle;
            if (btn.targetChapter > 0) m_state.currentChapter = btn.targetChapter;
            m_state.menuDomain = L"Playing_Title_" + std::to_wstring(m_state.currentTitle);
            break;
        }
    }
#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    if (m_dvdnavCtx) {
        dvdnav_button_select_and_activate(static_cast<dvdnav_t*>(m_dvdnavCtx), static_cast<int32_t>(buttonId));
    }
    if (m_bdHandle) {
        bd_mouse_select(static_cast<BLURAY*>(m_bdHandle), 0, 100, 140);
    }
#endif
    RasterizeMenuOverlay();
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

HRESULT OpticalDiscMenuEngine::JumpToTitle(uint32_t titleIndex) {
    EnterCriticalSection(&m_cs);
    m_state.currentTitle = titleIndex;
#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    if (m_dvdnavCtx) {
        dvdnav_title_play(static_cast<dvdnav_t*>(m_dvdnavCtx), static_cast<int32_t>(titleIndex));
    }
    if (m_bdHandle) {
        bd_select_title(static_cast<BLURAY*>(m_bdHandle), titleIndex);
    }
#endif
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

HRESULT OpticalDiscMenuEngine::JumpToChapter(uint32_t chapterIndex) {
    EnterCriticalSection(&m_cs);
    m_state.currentChapter = chapterIndex;
#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    if (m_dvdnavCtx) {
        dvdnav_part_play(static_cast<dvdnav_t*>(m_dvdnavCtx), static_cast<int32_t>(m_state.currentTitle), static_cast<int32_t>(chapterIndex));
    }
    if (m_bdHandle) {
        bd_seek_chapter(static_cast<BLURAY*>(m_bdHandle), chapterIndex);
    }
#endif
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

HRESULT OpticalDiscMenuEngine::ReturnToRootMenu() {
    EnterCriticalSection(&m_cs);
    m_state.menuDomain = L"RootMenu";
#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    if (m_dvdnavCtx) {
        dvdnav_menu_call(static_cast<dvdnav_t*>(m_dvdnavCtx), DVD_MENU_Root);
    }
    if (m_bdHandle) {
        bd_menu_call(static_cast<BLURAY*>(m_bdHandle), 0);
    }
#endif
    RasterizeMenuOverlay();
    LeaveCriticalSection(&m_cs);
    return S_OK;
}

HRESULT OpticalDiscMenuEngine::DecryptDvbTsPacket(uint8_t* tsPacket188, size_t len) {
    if (!tsPacket188 || len < 188) return E_INVALIDARG;
#if defined(ENABLE_OPTICAL_DISC_STACK) && ENABLE_OPTICAL_DISC_STACK == 1
    if (m_dvbcsaKey) {
        // Clear scrambling control bits (0xC0 -> 0x00) and descramble payload via libdvbcsa
        if ((tsPacket188[3] & 0xC0) != 0) {
            int payloadOffset = 4;
            if (tsPacket188[3] & 0x20) {
                payloadOffset += 1 + tsPacket188[4];
            }
            if (payloadOffset < 188) {
                dvbcsa_decrypt(static_cast<struct dvbcsa_key_s*>(m_dvbcsaKey),
                               tsPacket188 + payloadOffset,
                               static_cast<unsigned int>(188 - payloadOffset));
            }
            tsPacket188[3] &= ~0xC0;
        }
    }
#endif
    return S_OK;
}
