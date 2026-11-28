#include "bridge_core.h"
#include <windows.h>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace {
    std::mutex g_IpcLogMutex;

    void LogIpc(const char* msg) {
        if (!msg) return;
        std::lock_guard<std::mutex> lock(g_IpcLogMutex);
        wchar_t tempPath[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, tempPath) == 0) return;

        wchar_t logFile[MAX_PATH]{};
        swprintf_s(logFile, L"%s\\RpgMakerBridge_%u.log", tempPath, static_cast<unsigned int>(GetCurrentProcessId()));

        HANDLE hFile = CreateFileW(
            logFile,
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );
        if (hFile == INVALID_HANDLE_VALUE) return;

        LARGE_INTEGER fileSize{};
        if (GetFileSizeEx(hFile, &fileSize) && fileSize.QuadPart == 0) {
            const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
            DWORD writtenBom = 0;
            WriteFile(hFile, bom, sizeof(bom), &writtenBom, nullptr);
        }

        SYSTEMTIME st{};
        GetLocalTime(&st);
        char line[1024]{};
        int len = snprintf(
            line,
            sizeof(line),
            "[%02u:%02u:%02u.%03u][tid=%u][IPC] %s\r\n",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            static_cast<unsigned int>(GetCurrentThreadId()),
            msg
        );
        if (len > 0) {
            DWORD written = 0;
            WriteFile(hFile, line, static_cast<DWORD>(len), &written, nullptr);
        }
        CloseHandle(hFile);
    }

    std::string EscapeJson(const std::string& s) {
        std::string out;
        out.reserve(s.size() + 16);
        for (char c : s) {
            switch (c) {
                case '\\': out += "\\\\"; break;
                case '"':  out += "\\\""; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:   out.push_back(c); break;
            }
        }
        return out;
    }

    bool IsValidJsonPayload(const std::string& payload) {
        if (payload.empty()) return false;
        size_t first = payload.find_first_not_of(" \t\r\n");
        size_t last = payload.find_last_not_of(" \t\r\n");
        if (first == std::string::npos || last == std::string::npos) return false;
        char c0 = payload[first];
        char c1 = payload[last];
        return (c0 == '{' && c1 == '}') || (c0 == '[' && c1 == ']');
    }

    void HandleClient(HANDLE hPipe, IEngineBridge* bridge) {
        if (!hPipe || hPipe == INVALID_HANDLE_VALUE) return;

        if (!bridge) {
            const char* err = "{\"error\":\"Engine bridge is null\"}";
            DWORD written = 0;
            WriteFile(hPipe, err, static_cast<DWORD>(strlen(err)), &written, nullptr);
            FlushFileBuffers(hPipe);
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
            return;
        }

        char buffer[32768]{};
        DWORD bytesRead = 0;
        BOOL okRead = ReadFile(hPipe, buffer, sizeof(buffer) - 1, &bytesRead, nullptr);
        if (okRead && bytesRead > 0) {
            std::string request(buffer, bytesRead);
            while (!request.empty() && (request.back() == '\0' || request.back() == '\r' || request.back() == '\n')) {
                request.pop_back();
            }

            char reqLog[512]{};
            snprintf(reqLog, sizeof(reqLog), "Request received (%u bytes): %.256s",
                     static_cast<unsigned int>(bytesRead), request.c_str());
            LogIpc(reqLog);

            BridgeResponse resp;
            if (request.empty()) {
                resp = { false, "{\"error\":\"Empty command\"}" };
            } else if (request == "ENGINE") {
                bool initOk = bridge->Initialize();
                const char* engName = bridge->GetName();
                resp = {
                    initOk,
                    std::string("{\"engine\":\"") + EscapeJson(engName ? engName : "Unknown") +
                    "\",\"initialized\":" + (initOk ? "true" : "false") + "}"
                };
            } else if (request.rfind("EVAL ", 0) == 0) {
                resp = bridge->Eval(request.substr(5));
            } else if (request.rfind("INSPECT ", 0) == 0) {
                resp = bridge->InspectObject(request.substr(8));
            } else {
                resp = bridge->Eval(request);
            }

            std::string payload = resp.jsonPayload;
            if (!IsValidJsonPayload(payload)) {
                payload = std::string("{\"success\":") + (resp.success ? "true" : "false") +
                          ",\"result\":\"" + EscapeJson(payload) + "\"}";
            }

            DWORD totalWritten = 0;
            while (totalWritten < payload.size()) {
                DWORD chunkWritten = 0;
                BOOL okWrite = WriteFile(
                    hPipe,
                    payload.data() + totalWritten,
                    static_cast<DWORD>(payload.size() - totalWritten),
                    &chunkWritten,
                    nullptr
                );
                if (!okWrite || chunkWritten == 0) {
                    char wErr[128]{};
                    snprintf(wErr, sizeof(wErr), "WriteFile failed with GetLastError=%u",
                             static_cast<unsigned int>(GetLastError()));
                    LogIpc(wErr);
                    break;
                }
                totalWritten += chunkWritten;
            }
        } else {
            char rErr[128]{};
            snprintf(rErr, sizeof(rErr), "ReadFile failed or 0 bytes (ok=%d, bytes=%u, err=%u)",
                     okRead ? 1 : 0, static_cast<unsigned int>(bytesRead),
                     static_cast<unsigned int>(GetLastError()));
            LogIpc(rErr);
        }

        FlushFileBuffers(hPipe);
        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }
}

void RunIpcServer(IEngineBridge* bridge) {
    std::wstring pipeName = L"\\\\.\\pipe\\RpgMakerBridge_" + std::to_wstring(GetCurrentProcessId());
    LogIpc("Starting NamedPipe IPC server loop");

    while (true) {
        HANDLE hPipe = CreateNamedPipeW(
            pipeName.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            65536, 65536, 0, nullptr
        );

        if (hPipe == INVALID_HANDLE_VALUE) {
            char pErr[128]{};
            snprintf(pErr, sizeof(pErr), "CreateNamedPipeW failed with GetLastError=%u",
                     static_cast<unsigned int>(GetLastError()));
            LogIpc(pErr);
            Sleep(500);
            continue;
        }

        BOOL connected = ConnectNamedPipe(hPipe, nullptr);
        DWORD lastErr = GetLastError();
        if (connected || lastErr == ERROR_PIPE_CONNECTED) {
            std::thread(HandleClient, hPipe, bridge).detach();
        } else {
            CloseHandle(hPipe);
        }
    }
}
