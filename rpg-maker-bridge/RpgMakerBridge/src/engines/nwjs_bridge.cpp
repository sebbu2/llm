#include "../bridge_core.h"
#include <windows.h>
#include <winhttp.h>
#include <string>

class NwjsBridge : public IEngineBridge {
private:
    int m_debugPort = 9222;
    std::wstring m_wsPath;

    static std::string ExtractJsonStringValue(const std::string& json, const std::string& key) {
        auto pos = json.find(key);
        if (pos == std::string::npos) return "";
        auto colon = json.find(':', pos + key.size());
        if (colon == std::string::npos) return "";
        auto quote1 = json.find('"', colon + 1);
        if (quote1 == std::string::npos) return "";
        std::string out;
        for (size_t i = quote1 + 1; i < json.size(); ++i) {
            char c = json[i];
            if (c == '\\' && i + 1 < json.size()) {
                out.push_back(json[++i]);
            } else if (c == '"') {
                break;
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    bool DiscoverTargetPage() {
        HINTERNET hSession = WinHttpOpen(L"RpgMakerBridge/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        if (!hSession) return false;

        WinHttpSetTimeouts(hSession, 400, 400, 600, 600);
        HINTERNET hConnect = WinHttpConnect(hSession, L"127.0.0.1", static_cast<INTERNET_PORT>(m_debugPort), 0);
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

            std::string wsUrl = ExtractJsonStringValue(body, "webSocketDebuggerUrl");
            const std::string prefix = "ws://127.0.0.1:" + std::to_string(m_debugPort);
            if (wsUrl.rfind(prefix, 0) == 0) {
                std::string path = wsUrl.substr(prefix.size());
                m_wsPath = std::wstring(path.begin(), path.end());
                found = !m_wsPath.empty();
            }
        }

        if (hRequest) WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return found;
    }

    std::string SendCdpEvaluate(const std::string& jsCode) {
        if (m_wsPath.empty() && !DiscoverTargetPage()) {
            return "{\"error\":\"CDP target not ready (ensure NW.js launched with --remote-debugging-port=9222)\"}";
        }

        HINTERNET hSession = WinHttpOpen(L"RpgMakerBridge/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        if (!hSession) return "{\"error\":\"WinHttpOpen failed\"}";
        WinHttpSetTimeouts(hSession, 500, 500, 800, 800);

        HINTERNET hConnect = WinHttpConnect(hSession, L"127.0.0.1", static_cast<INTERNET_PORT>(m_debugPort), 0);
        if (!hConnect) { WinHttpCloseHandle(hSession); return "{\"error\":\"WinHttpConnect failed\"}"; }

        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", m_wsPath.c_str(), nullptr, nullptr, nullptr, 0);
        if (!hRequest) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return "{\"error\":\"WinHttpOpenRequest failed\"}"; }

        WinHttpSetOption(hRequest, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);
        if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(hRequest, nullptr)) {
            m_wsPath.clear();
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return "{\"error\":\"WebSocket upgrade failed\"}";
        }

        HINTERNET hWebSocket = WinHttpWebSocketCompleteUpgrade(hRequest, 0);
        WinHttpCloseHandle(hRequest);

        std::string escaped;
        escaped.reserve(jsCode.size() * 2);
        for (char c : jsCode) {
            if (c == '\\' || c == '"') escaped.push_back('\\');
            if (c == '\n') { escaped += "\\n"; continue; }
            if (c == '\r') { escaped += "\\r"; continue; }
            escaped.push_back(c);
        }

        std::string payload = std::string("{\"id\":1,\"method\":\"Runtime.evaluate\",\"params\":{\"expression\":\"") +
                              escaped + "\",\"returnByValue\":true}}";

        WinHttpWebSocketSend(hWebSocket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                             (PVOID)payload.data(), static_cast<DWORD>(payload.size()));

        std::string fullResponse;
        char buffer[8192]{};
        DWORD bytesRead = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE bufferType;
        while (WinHttpWebSocketReceive(hWebSocket, buffer, sizeof(buffer) - 1, &bytesRead, &bufferType) == ERROR_SUCCESS && bytesRead > 0) {
            fullResponse.append(buffer, bytesRead);
            if (bufferType == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE ||
                bufferType == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) {
                // Check if JSON braces are balanced
                int depth = 0;
                bool inStr = false;
                for (size_t i = 0; i < fullResponse.size(); ++i) {
                    char ch = fullResponse[i];
                    if (ch == '"' && (i == 0 || fullResponse[i - 1] != '\\')) inStr = !inStr;
                    if (!inStr) {
                        if (ch == '{') ++depth;
                        else if (ch == '}') --depth;
                    }
                }
                if (depth == 0 && !fullResponse.empty()) break;
            }
        }

        WinHttpWebSocketClose(hWebSocket, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
        WinHttpCloseHandle(hWebSocket);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        return fullResponse.empty() ? "{\"error\":\"Empty CDP response\"}" : fullResponse;
    }

public:
    EngineType GetType() const override { return EngineType::NWJS_MVMZ; }
    const char* GetName() const override { return "NW.js (RPG Maker MV/MZ)"; }

    bool Initialize() override {
        if (GetModuleHandleW(L"nw.dll") == nullptr && GetModuleHandleW(L"node.dll") == nullptr) {
            return false;
        }
        return DiscoverTargetPage();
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
