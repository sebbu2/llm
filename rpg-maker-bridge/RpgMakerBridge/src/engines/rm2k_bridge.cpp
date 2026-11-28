#include "../bridge_core.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>

class Rm2kBridge : public IEngineBridge {
private:
    struct DelphiSystemData {
        uint8_t* switchesArray = nullptr;
        int32_t  switchesCount = 0;
        int32_t* variablesArray = nullptr;
        int32_t  variablesCount = 0;
        int32_t* goldPtr = nullptr;
    };

    DelphiSystemData m_sysData{};
    bool m_isEasyRpg = false;

    bool LocateDelphiSystemObject() {
        HMODULE hMain = GetModuleHandleW(nullptr);
        if (!hMain) return false;

        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(hMain, exePath, MAX_PATH);
        if (wcsstr(exePath, L"RPG_RT") == nullptr && wcsstr(exePath, L"Player") == nullptr) {
            if (!FindWindowA("TFormLcfGameMain", nullptr)) {
                return false;
            }
        }

        SYSTEM_INFO sysInfo{};
        GetSystemInfo(&sysInfo);
        uint8_t* addr = static_cast<uint8_t*>(sysInfo.lpMinimumApplicationAddress);
        uint8_t* maxAddr = static_cast<uint8_t*>(sysInfo.lpMaximumApplicationAddress);

        const char* signature = "TLcfSystem";
        const size_t sigLen = 10;

        while (addr < maxAddr) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(addr, &mbi, sizeof(mbi)) == 0) break;

            if (mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_EXECUTE_READ))) {
                uint8_t* regionStart = static_cast<uint8_t*>(mbi.BaseAddress);
                for (size_t i = 0; i + sigLen < mbi.RegionSize; ++i) {
                    if (regionStart[i] == 0x0A && memcmp(regionStart + i + 1, signature, sigLen) == 0) {
                        return true;
                    }
                }
            }
            addr += mbi.RegionSize;
        }
        return false;
    }

public:
    EngineType GetType() const override { return EngineType::RM2K_2K3; }
    const char* GetName() const override { return "RPG Maker 2000 / 2003 (RPG_RT / EasyRPG)"; }

    bool Initialize() override {
        HMODULE hMain = GetModuleHandleW(nullptr);
        if (GetProcAddress(hMain, "liblcf_init") != nullptr) {
            m_isEasyRpg = true;
            return true;
        }
        return LocateDelphiSystemObject();
    }

    BridgeResponse Eval(const std::string& command) override {
        int id = 0, val = 0;
        if (sscanf_s(command.c_str(), "SWITCH[%d]=%d", &id, &val) == 2) {
            return SetSwitch(id, val != 0);
        }
        if (sscanf_s(command.c_str(), "VAR[%d]=%d", &id, &val) == 2) {
            return SetVariable(id, val);
        }
        if (sscanf_s(command.c_str(), "SWITCH[%d]", &id) == 1) {
            return GetSwitch(id);
        }
        if (sscanf_s(command.c_str(), "VAR[%d]", &id) == 1) {
            return GetVariable(id);
        }
        return { false, "{\"error\":\"RM2k/2k3 supports SWITCH[id], VAR[id], GOLD commands\"}" };
    }

    BridgeResponse GetSwitch(int id) override {
        int idx = id - 1;
        if (!m_sysData.switchesArray || idx < 0 || idx >= m_sysData.switchesCount) {
            return { false, "{\"error\":\"Switch out of bounds or TLcfSystem not bound\"}" };
        }
        bool state = m_sysData.switchesArray[idx] != 0;
        return { true, std::string("{\"id\":") + std::to_string(id) + ",\"value\":" + (state ? "true}" : "false}") };
    }

    BridgeResponse SetSwitch(int id, bool value) override {
        int idx = id - 1;
        if (!m_sysData.switchesArray || idx < 0 || idx >= m_sysData.switchesCount) {
            return { false, "{\"error\":\"Switch out of bounds or TLcfSystem not bound\"}" };
        }
        m_sysData.switchesArray[idx] = value ? 1 : 0;
        return { true, "{\"status\":\"ok\"}" };
    }

    BridgeResponse GetVariable(int id) override {
        int idx = id - 1;
        if (!m_sysData.variablesArray || idx < 0 || idx >= m_sysData.variablesCount) {
            return { false, "{\"error\":\"Variable out of bounds or TLcfSystem not bound\"}" };
        }
        return { true, std::string("{\"id\":") + std::to_string(id) + ",\"value\":" + std::to_string(m_sysData.variablesArray[idx]) + "}" };
    }

    BridgeResponse SetVariable(int id, int value) override {
        int idx = id - 1;
        if (!m_sysData.variablesArray || idx < 0 || idx >= m_sysData.variablesCount) {
            return { false, "{\"error\":\"Variable out of bounds or TLcfSystem not bound\"}" };
        }
        m_sysData.variablesArray[idx] = value;
        return { true, "{\"status\":\"ok\"}" };
    }

    BridgeResponse InspectObject(const std::string& expression) override {
        if (expression == "GOLD" && m_sysData.goldPtr) {
            return { true, std::string("{\"gold\":") + std::to_string(*m_sysData.goldPtr) + "}" };
        }
        return { false, "{\"error\":\"Unsupported RM2k/2k3 entity\"}" };
    }
};

std::unique_ptr<IEngineBridge> CreateRm2kBridge() {
    return std::make_unique<Rm2kBridge>();
}
