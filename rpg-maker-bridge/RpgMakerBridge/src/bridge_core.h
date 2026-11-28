#pragma once
#include <string>
#include <memory>

enum class EngineType {
    Unknown,
    NWJS_MVMZ,
    RGSS_XPVXAce,
    RM2K_2K3,
    Unity_Unite
};

struct BridgeResponse {
    bool success = false;
    std::string jsonPayload;
};

class IEngineBridge {
public:
    virtual ~IEngineBridge() = default;
    virtual EngineType GetType() const = 0;
    virtual const char* GetName() const = 0;

    virtual bool Initialize() = 0;
    virtual BridgeResponse Eval(const std::string& code) = 0;

    virtual BridgeResponse GetSwitch(int id) = 0;
    virtual BridgeResponse SetSwitch(int id, bool value) = 0;
    virtual BridgeResponse GetVariable(int id) = 0;
    virtual BridgeResponse SetVariable(int id, int value) = 0;

    virtual BridgeResponse InspectObject(const std::string& expression) = 0;
};

std::unique_ptr<IEngineBridge> CreateNwjsBridge();
std::unique_ptr<IEngineBridge> CreateRgssBridge();
std::unique_ptr<IEngineBridge> CreateRm2kBridge();
void RefreshBridgeCommandLineHooks();
