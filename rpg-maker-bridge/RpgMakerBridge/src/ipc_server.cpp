#include "bridge_core.h"
#include <windows.h>
#include <string>
#include <thread>

namespace {
    void HandleClient(HANDLE hPipe, IEngineBridge* bridge) {
        char buffer[32768]{};
        DWORD bytesRead = 0;
        if (ReadFile(hPipe, buffer, sizeof(buffer) - 1, &bytesRead, nullptr) && bytesRead > 0) {
            std::string request(buffer, bytesRead);
            BridgeResponse resp;

            if (request == "ENGINE") {
                bridge->Initialize();
                resp = { true, std::string("{\"engine\":\"") + bridge->GetName() + "\"}" };
            } else if (request.rfind("EVAL ", 0) == 0) {
                resp = bridge->Eval(request.substr(5));
            } else if (request.rfind("INSPECT ", 0) == 0) {
                resp = bridge->InspectObject(request.substr(8));
            } else {
                resp = bridge->Eval(request);
            }

            DWORD bytesWritten = 0;
            WriteFile(hPipe, resp.jsonPayload.data(), static_cast<DWORD>(resp.jsonPayload.size()), &bytesWritten, nullptr);
        }

        FlushFileBuffers(hPipe);
        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }
}

void RunIpcServer(IEngineBridge* bridge) {
    std::wstring pipeName = L"\\\\.\\pipe\\RpgMakerBridge_" + std::to_wstring(GetCurrentProcessId());

    while (true) {
        HANDLE hPipe = CreateNamedPipeW(
            pipeName.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            65536, 65536, 0, nullptr
        );

        if (hPipe == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }

        if (ConnectNamedPipe(hPipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
            std::thread(HandleClient, hPipe, bridge).detach();
        } else {
            CloseHandle(hPipe);
        }
    }
}
