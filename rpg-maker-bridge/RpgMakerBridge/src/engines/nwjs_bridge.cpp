#include "../bridge_core.h"
#include <windows.h>
#include <winhttp.h>
#include <string>

class NwjsBridge : public IEngineBridge {
private:
    int m_debugPort = 9222;
    std::wstring m_wsPath;

    bool DiscoverTargetPage() {
        HINTERNET hSession = WinHttpOpen(L"RpgMakerBridge/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        if (!hSession) return false;

        HINTERNET hConnect = WinHttpConnect(hSession, L"127.0.0.1", m_debugPort, 0);
        if (!hConnect) { WinHttpCloseHandle(hSession); return false; }

        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", L"/json", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
        bool found = false;

        if (hRequest && WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
            WinHttpReceiveResponse(hRequest, nullptr)) {
            std::string body;
            DWORD bytesAvailable = 0;
            while (WinHttpQueryDataAvailable(hRequest, &bytesAvailable) && bytesAvailable > 0) {
                std::string chunk(bytesAvailable, '\0');
                DWORD bytesRead = 0;
                WinHttpReadData(hRequest, chunk.data(), bytesAvailable, &bytesRead);
                body.append(chunk.data(), bytesRead);
            }

            const std::string key = "\"webSocketDebuggerUrl\": \"ws://127.0.0.1:9222";
            auto pos = body.find(key);
            if (pos != std::string::npos) {
                auto start = pos + key.length();
                auto end = body.find('"', start);
                std::string path = body.substr(start, end - start);
                m_wsPath = std::wstring(path.begin(), path.end());
                found = true;
            }
        }

        if (hRequest) WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return found;
    }

    std::string SendCdpEvaluate(const std::string& jsCode) {
        if (m_wsPath.empty() && !DiscoverTargetPage()) {
            return R"({"error":"CDP target not ready"})";
        }

        HINTERNET hSession = WinHttpOpen(L"RpgMakerBridge/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        HINTERNET hConnect = WinHttpConnect(hSession, L"127.0.0.1", m_debugPort, 0);
        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", m_wsPath.c_str(), nullptr, nullptr, nullptr, 0);

        WinHttpSetOption(hRequest, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);
        if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(hRequest, nullptr)) {
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return R"({"error":"WebSocket upgrade failed"})";
        }

        HINTERNET hWebSocket = WinHttpWebSocketCompleteUpgrade(hRequest, 0);
        WinHttpCloseHandle(hRequest);

        std::string escaped;
        for (char c : jsCode) {
            if (c == '\\' || c == '"') escaped += '\\';
            if (c == '\n') { escaped += "\\n"; continue; }
            escaped += c;
        }

        std::string payload = std::string("{\"id\":1,\"method\":\"Runtime.evaluate\",\"params\":{\"expression\":\"") +
                              escaped + "\",\"returnByValue\":true}}";

        WinHttpWebSocketSend(hWebSocket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                             (PVOID)payload.data(), static_cast<DWORD>(payload.size()));

        char buffer[16384]{};
        DWORD bytesRead = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE bufferType;
        WinHttpWebSocketReceive(hWebSocket, buffer, sizeof(buffer) - 1, &bytesRead, &bufferType);

        WinHttpWebSocketClose(hWebSocket, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
        WinHttpCloseHandle(hWebSocket);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        return std::string(buffer, bytesRead);
    }

public:
    EngineType GetType() const override { return EngineType::NWJS_MVMZ; }
    const char* GetName() const override { return "NW.js (RPG Maker MV/MZ)"; }

    bool Initialize() override {
        return GetModuleHandleW(L"nw.dll") != nullptr || GetModuleHandleW(L"node.dll") != nullptr;
    }

    BridgeResponse Eval(const std::string& code) override {
        return { true, SendCdpEvaluate(code) };
    }

    BridgeResponse GetSwitch(int id) override {
        return Eval("$gameSwitches ? $gameSwitches.value(" + std::to_string(id) + ") : null");
    }

    BridgeResponse SetSwitch(int id, bool value) override {
        return Eval("$gameSwitches && $gameSwitches.setValue(" + std::to_string(id) + ", " + (value ? "true" : "false") + ")");
    }

    BridgeResponse GetVariable(int id) override {
        return Eval("$gameVariables ? $gameVariables.value(" + std::to_string(id) + ") : null");
    }

    BridgeResponse SetVariable(int id, int value) override {
        return Eval("$gameVariables && $gameVariables.setValue(" + std::to_string(id) + ", " + std::to_string(value) + ")");
    }

    BridgeResponse InspectObject(const std::string& expression) override {
        return Eval("JSON.stringify((() => { return " + expression + "; })())");
    }
};

std::unique_ptr<IEngineBridge> CreateNwjsBridge() {
    return std::make_unique<NwjsBridge>();
}
