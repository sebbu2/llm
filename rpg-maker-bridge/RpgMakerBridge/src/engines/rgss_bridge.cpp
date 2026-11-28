#include "../bridge_core.h"
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cwctype>
#include <mutex>
#include <string>

namespace {
    using RGSSEval_t           = int(*)(const char* script);
    using RGSSGetInt_t         = int(*)(const char* name);
    using RGSSGetDouble_t      = double(*)(const char* name);
    using RGSSGetBool_t        = int(*)(const char* name);
    using RGSSGetStringUTF8_t  = const char*(*)(const char* name);
    using RGSSErrorType_t      = int(*)();
    using RGSSErrorMessage_t   = const char*(*)();

    std::mutex g_LogMutex;
    std::mutex g_EvalMutex;

    void LogStep(const char* msg) {
        if (!msg) return;
        std::lock_guard<std::mutex> lock(g_LogMutex);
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
            "[%02u:%02u:%02u.%03u][tid=%u] %s\r\n",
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

    bool IsPointerInLoadedModule(const void* ptr, HMODULE expectedMod) {
        if (!ptr) return false;
        HMODULE actualMod = nullptr;
        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(ptr),
                &actualMod)) {
            return false;
        }
        if (expectedMod && actualMod != expectedMod) {
            return false;
        }
        return true;
    }

    std::string EscapeJsonString(const char* s) {
        if (!s) return "";
        std::string out;
        out.reserve(strlen(s) + 16);
        for (const char* p = s; *p; ++p) {
            switch (*p) {
                case '\\': out += "\\\\"; break;
                case '"':  out += "\\\""; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:   out.push_back(*p); break;
            }
        }
        return out;
    }

    // Pure POD SEH wrapper (no C++ objects with destructors in __try frames)
    bool PodInvokeEval(RGSSEval_t fn, const char* script, int* outCode, DWORD* outEx) {
        __try {
            int r = fn(script);
            if (outCode) *outCode = r;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outEx) *outEx = GetExceptionCode();
            return false;
        }
    }
}

class RgssBridge : public IEngineBridge {
private:
    HMODULE m_rgssModule = nullptr;
    RGSSEval_t fn_RGSSEval = nullptr;

    static bool ContainsCaseInsensitive(const wchar_t* haystack, const wchar_t* needle) {
        if (!haystack || !needle) return false;
        std::wstring h(haystack);
        std::wstring n(needle);
        for (auto& c : h) c = static_cast<wchar_t>(towlower(c));
        for (auto& c : n) c = static_cast<wchar_t>(towlower(c));
        return h.find(n) != std::wstring::npos;
    }

    HMODULE FindRgssModule() {
        const wchar_t* knownNames[] = {
            L"RGSS301.dll", L"RGSS300.dll", L"RGSS202E.dll", L"RGSS104E.dll"
        };
        for (const wchar_t* name : knownNames) {
            HMODULE h = GetModuleHandleW(name);
            if (h) return h;
        }

        HMODULE hMods[1024]{};
        DWORD cbNeeded = 0;
        if (EnumProcessModules(GetCurrentProcess(), hMods, sizeof(hMods), &cbNeeded)) {
            for (unsigned int i = 0; i < (cbNeeded / sizeof(HMODULE)); i++) {
                wchar_t modName[MAX_PATH]{};
                if (GetModuleBaseNameW(GetCurrentProcess(), hMods[i], modName, MAX_PATH)) {
                    if (ContainsCaseInsensitive(modName, L"rgss")) {
                        return hMods[i];
                    }
                }
            }
        }
        return nullptr;
    }

    bool BindSymbolsIfNeeded() {
        if (!m_rgssModule) {
            m_rgssModule = FindRgssModule();
        }
        if (!m_rgssModule) return false;

        wchar_t modPath[MAX_PATH]{};
        if (GetModuleFileNameW(m_rgssModule, modPath, MAX_PATH) == 0) {
            m_rgssModule = FindRgssModule();
            if (!m_rgssModule) return false;
        }

        if (!fn_RGSSEval) {
            FARPROC p = GetProcAddress(m_rgssModule, "RGSSEval");
            if (p && IsPointerInLoadedModule(reinterpret_cast<const void*>(p), m_rgssModule)) {
                fn_RGSSEval = reinterpret_cast<RGSSEval_t>(p);
            }
        }

        return fn_RGSSEval != nullptr;
    }

public:
    EngineType GetType() const override { return EngineType::RGSS_XPVXAce; }
    const char* GetName() const override { return "RGSS (RPG Maker XP / VX / VX Ace)"; }

    bool Initialize() override {
        return BindSymbolsIfNeeded();
    }

    BridgeResponse Eval(const std::string& rubyCode) override {
        std::lock_guard<std::mutex> lock(g_EvalMutex);
        LogStep(("Eval start: " + rubyCode).c_str());

        if (rubyCode.empty()) {
            LogStep("Empty rubyCode rejected");
            return { false, "{\"error\":\"Empty Ruby expression\"}" };
        }

        if (!BindSymbolsIfNeeded()) {
            LogStep("BindSymbolsIfNeeded failed");
            return { false, "{\"error\":\"RGSS Ruby VM not initialized yet (RGSS*.dll not loaded)\"}" };
        }

        if (!fn_RGSSEval || !IsPointerInLoadedModule(reinterpret_cast<const void*>(fn_RGSSEval), m_rgssModule)) {
            LogStep("fn_RGSSEval invalid or null");
            return { false, "{\"error\":\"RGSSEval export not found or invalid in RGSS module\"}" };
        }

        // Write result to a temp file from Ruby so we don't call any RGSSGet* / RGSSError*
        // functions that may expect a specific Ruby VM thread/context after RGSSEval returns.
        wchar_t tempPath[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, tempPath) == 0) {
            return { false, "{\"error\":\"GetTempPathW failed\"}" };
        }
        wchar_t outFileW[MAX_PATH]{};
        swprintf_s(outFileW, L"%s\\rmb_eval_%u.txt", tempPath, static_cast<unsigned int>(GetCurrentProcessId()));

        char outFileUtf8[MAX_PATH * 3]{};
        WideCharToMultiByte(CP_UTF8, 0, outFileW, -1, outFileUtf8, sizeof(outFileUtf8), nullptr, nullptr);

        // Escape backslashes and quotes for Ruby double-quoted path
        std::string rbPath;
        for (const char* p = outFileUtf8; *p; ++p) {
            if (*p == '\\') rbPath += "\\\\";
            else if (*p == '"') rbPath += "\\\"";
            else rbPath.push_back(*p);
        }

        // Delete stale output file before running script
        DeleteFileW(outFileW);

        std::string script =
            "begin; "
            "__v = (" + rubyCode + "); "
            "File.binwrite(\"" + rbPath + "\", \"OK:\" + (__v.respond_to?(:inspect) ? __v.inspect : __v.to_s).to_s); "
            "rescue => __e; "
            "File.binwrite(\"" + rbPath + "\", \"ERR:\" + __e.class.to_s + \": \" + __e.message.to_s); "
            "end";

        LogStep(("Calling RGSSEval: " + script).c_str());
        int evalCode = 0;
        DWORD exCode = 0;
        if (!PodInvokeEval(fn_RGSSEval, script.c_str(), &evalCode, &exCode)) {
            char buf[128]{};
            sprintf_s(buf, "RGSSEval SEH exception 0x%08X", static_cast<unsigned int>(exCode));
            LogStep(buf);
            return { false, "{\"error\":\"" + EscapeJsonString(buf) + "\"}" };
        }

        char codeBuf[128]{};
        sprintf_s(codeBuf, "RGSSEval returned %d (no RGSSErrorType/RGSSGet* called)", evalCode);
        LogStep(codeBuf);

        HANDLE hOut = CreateFileW(
            outFileW,
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );

        if (hOut != INVALID_HANDLE_VALUE) {
            char readBuf[16384]{};
            DWORD bytesRead = 0;
            if (ReadFile(hOut, readBuf, sizeof(readBuf) - 1, &bytesRead, nullptr) && bytesRead > 0) {
                readBuf[bytesRead] = '\0';
                CloseHandle(hOut);
                DeleteFileW(outFileW);

                std::string content(readBuf, bytesRead);
                if (content.rfind("OK:", 0) == 0) {
                    std::string val = content.substr(3);
                    LogStep(("Eval result: " + val).c_str());
                    return { true, "{\"result\":\"" + EscapeJsonString(val.c_str()) + "\"}" };
                } else if (content.rfind("ERR:", 0) == 0) {
                    std::string err = content.substr(4);
                    LogStep(("Ruby rescued error: " + err).c_str());
                    return { false, "{\"error\":\"" + EscapeJsonString(err.c_str()) + "\"}" };
                }
            }
            CloseHandle(hOut);
            DeleteFileW(outFileW);
        }

        LogStep("Eval finished without output file (check if script ran)");
        return { true, "{\"result\":\"ok\"}" };
    }

    BridgeResponse GetSwitch(int id) override {
        return Eval("$game_switches[" + std::to_string(id) + "]");
    }

    BridgeResponse SetSwitch(int id, bool value) override {
        return Eval("$game_switches[" + std::to_string(id) + "] = " + (value ? "true" : "false"));
    }

    BridgeResponse GetVariable(int id) override {
        return Eval("$game_variables[" + std::to_string(id) + "]");
    }

    BridgeResponse SetVariable(int id, int value) override {
        return Eval("$game_variables[" + std::to_string(id) + "] = " + std::to_string(value));
    }

    BridgeResponse InspectObject(const std::string& expression) override {
        return Eval(expression);
    }
};

std::unique_ptr<IEngineBridge> CreateRgssBridge() {
    return std::make_unique<RgssBridge>();
}
