#include "bridge_core.h"
#include <windows.h>
#include <thread>
#include <memory>

void RunIpcServer(IEngineBridge* bridge);

namespace {
    std::unique_ptr<IEngineBridge> g_ActiveBridge;

    void BootstrapWorker() {
        for (int attempt = 0; attempt < 30; ++attempt) {
            auto nwjs = CreateNwjsBridge();
            if (nwjs->Initialize()) {
                g_ActiveBridge = std::move(nwjs);
                break;
            }

            auto rgss = CreateRgssBridge();
            if (rgss->Initialize()) {
                g_ActiveBridge = std::move(rgss);
                break;
            }

            auto rm2k = CreateRm2kBridge();
            if (rm2k->Initialize()) {
                g_ActiveBridge = std::move(rm2k);
                break;
            }

            Sleep(250);
        }

        if (g_ActiveBridge) {
            RunIpcServer(g_ActiveBridge.get());
        }
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        std::thread(BootstrapWorker).detach();
    }
    return TRUE;
}
