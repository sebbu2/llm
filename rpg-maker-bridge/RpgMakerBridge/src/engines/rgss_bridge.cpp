#include "../bridge_core.h"
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cwctype>
#include <fstream>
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
        std::lock_guard<std::mutex> lock(g_LogMutex);
        wchar_t tempPath[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, tempPath) == 0) return;
        wchar_t logFile[MAX_PATH]{};
        swprintf_s(logFile, L"%s\\RpgMakerBridge_%u.log", tempPath, static_cast<unsigned int>(GetCurrentProcessId()));
        FILE* f = nullptr;
        if (_wfopen_s(&f, logFile, L"a, ccs=UTF-8") == 0 && f) {
            SYSTEMTIME st{};
            GetLocalTime(&st);
            fprintf(f, "[%02u:%02u:%02u.%03u][tid=%u] %s\n",
                    st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                    static_cast<unsigned int>(GetCurrentThreadId()), msg);
            fclose(f);
        }
    }

    std::string EscapeJsonString(const char* s) {
        if (!s) return "";
        std::string out;
        out.reserve(strlen(s) + 8);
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

    bool InvokeRgssEvalSeh(RGSSEval_t fn, const char* script, int* outCode, DWORD* outException) {
        __try {
            int code = fn(script);
            if (outCode) *outCode = code;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outException) *outException = GetExceptionCode();
            return false;
        }
    }

    bool InvokeRgssGetStringSeh(RGSSGetStringUTF8_t fn, const char* name, const char** outStr, DWORD* outException) {
        __try {
            const char* s = fn(name);
            if (outStr) *outStr = s;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outException) *outException = GetExceptionCode();
            return false;
        }
    }

    bool InvokeRgssGetIntSeh(RGSSGetInt_t fn, const char* name, int* outVal, DWORD* outException) {
        __try {
            int v = fn(name);
            if (outVal) *outVal = v;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outException) *outException = GetExceptionCode();
            return false;
        }
    }

    bool InvokeRgssGetBoolSeh(RGSSGetBool_t fn, const char* name, int* outVal, DWORD* outException) {
        __try {
            int v = fn(name);
            if (outVal) *outVal = v;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outException) *outException = GetExceptionCode();
            return false;
        }
    }
}

class RgssBridge : public IEngineBridge {
private:
    HMODULE m_rgssModule = nullptr;

    RGSSEval_t          fn_RGSSEval          = nullptr;
    RGSSGetInt_t        fn_RGSSGetInt        = nullptr;
    RGSSGetDouble_t     fn_RGSSGetDouble     = nullptr;
    RGSSGetBool_t       fn_RGSSGetBool       = nullptr;
    RGSSGetStringUTF8_t fn_RGSSGetStringUTF8 = nullptr;
    RGSSErrorType_t     fn_RGSSErrorType     = nullptr;
    RGSSErrorMessage_t  fn_RGSSErrorMessage  = nullptr;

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

        if (!fn_RGSSEval) {
            fn_RGSSEval = reinterpret_cast<RGSSEval_t>(
                GetProcAddress(m_rgssModule, "RGSSEval"));
        }
        if (!fn_RGSSGetInt) {
            fn_RGSSGetInt = reinterpret_cast<RGSSGetInt_t>(
                GetProcAddress(m_rgssModule, "RGSSGetInt"));
        }
        if (!fn_RGSSGetDouble) {
            fn_RGSSGetDouble = reinterpret_cast<RGSSGetDouble_t>(
                GetProcAddress(m_rgssModule, "RGSSGetDouble"));
        }
        if (!fn_RGSSGetBool) {
            fn_RGSSGetBool = reinterpret_cast<RGSSGetBool_t>(
                GetProcAddress(m_rgssModule, "RGSSGetBool"));
        }
        if (!fn_RGSSGetStringUTF8) {
            fn_RGSSGetStringUTF8 = reinterpret_cast<RGSSGetStringUTF8_t>(
                GetProcAddress(m_rgssModule, "RGSSGetStringUTF8"));
        }
        if (!fn_RGSSErrorType) {
            fn_RGSSErrorType = reinterpret_cast<RGSSErrorType_t>(
                GetProcAddress(m_rgssModule, "RGSSErrorType"));
        }
        if (!fn_RGSSErrorMessage) {
            fn_RGSSErrorMessage = reinterpret_cast<RGSSErrorMessage_t>(
                GetProcAddress(m_rgssModule, "RGSSErrorMessage"));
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

        if (!BindSymbolsIfNeeded()) {
            LogStep("BindSymbolsIfNeeded failed");
            return { false, "{\"error\":\"RGSS Ruby VM not initialized yet (RGSS*.dll not loaded)\"}" };
        }

        if (!fn_RGSSEval) {
            LogStep("fn_RGSSEval is null");
            return { false, "{\"error\":\"RGSSEval export not found in RGSS module\"}" };
        }

        // Do NOT chain another RGSSEval or call .inspect on large RPG objects like $game_actors[1]
        // directly when they may crash RGSS301's Ruby runtime; assign to a global and query via RGSSGet*.
        const char* globalVarName = "$__rmb_last_result";
        std::string assignScript = std::string(globalVarName) + " = (" + rubyCode + ")";

        LogStep("Calling RGSSEval assignScript");
        int evalCode = 0;
        DWORD exCode = 0;
        if (!InvokeRgssEvalSeh(fn_RGSSEval, assignScript.c_str(), &evalCode, &exCode)) {
            char buf[128]{};
            sprintf_s(buf, "RGSSEval SEH exception 0x%08X", static_cast<unsigned int>(exCode));
            LogStep(buf);
            return { false, "{\"error\":\"" + EscapeJsonString(buf) + "\"}" };
        }

        LogStep("Checking RGSSErrorType");
        int errType = fn_RGSSErrorType ? fn_RGSSErrorType() : 0;
        if (errType != 0) {
            const char* errMsg = fn_RGSSErrorMessage ? fn_RGSSErrorMessage() : "RGSS eval error";
            LogStep(errMsg ? errMsg : "RGSS eval error");
            return { false, "{\"error\":\"" + EscapeJsonString(errMsg ? errMsg : "RGSS eval error") + "\"}" };
        }

        // Try RGSSGetInt first for integer results (such as $game_party.gold)
        if (fn_RGSSGetInt) {
            LogStep("Trying RGSSGetInt");
            int iv = 0;
            if (InvokeRgssGetIntSeh(fn_RGSSGetInt, globalVarName, &iv, &exCode)) {
                char buf[128]{};
                sprintf_s(buf, "RGSSGetInt -> %d", iv);
                LogStep(buf);
                return { true, "{\"result\":" + std::to_string(iv) + "}" };
            }
        }

        // Try RGSSGetStringUTF8 directly on $__rmb_last_result without running a second RGSSEval
        if (fn_RGSSGetStringUTF8) {
            LogStep("Trying RGSSGetStringUTF8");
            const char* outStr = nullptr;
            if (InvokeRgssGetStringSeh(fn_RGSSGetStringUTF8, globalVarName, &outStr, &exCode) && outStr) {
                LogStep("RGSSGetStringUTF8 succeeded");
                return { true, "{\"result\":\"" + EscapeJsonString(outStr) + "\"}" };
            }
        }

        if (fn_RGSSGetBool) {
            LogStep("Trying RGSSGetBool");
            int bv = 0;
            if (InvokeRgssGetBoolSeh(fn_RGSSGetBool, globalVarName, &bv, &exCode)) {
                LogStep("RGSSGetBool succeeded");
                return { true, std::string("{\"result\":") + (bv ? "true}" : "false}") };
            }
        }

        LogStep("Eval finished with ok");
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
