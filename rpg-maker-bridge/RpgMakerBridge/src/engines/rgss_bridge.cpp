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

    // Pure POD SEH wrappers (no C++ objects with destructors in __try frames)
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

    bool PodInvokeErrType(RGSSErrorType_t fn, int* outType, DWORD* outEx) {
        __try {
            int t = fn();
            if (outType) *outType = t;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outEx) *outEx = GetExceptionCode();
            return false;
        }
    }

    bool PodInvokeErrMsg(RGSSErrorMessage_t fn, const char** outMsg, DWORD* outEx) {
        __try {
            const char* m = fn();
            if (outMsg) *outMsg = m;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outEx) *outEx = GetExceptionCode();
            return false;
        }
    }

    bool PodInvokeGetInt(RGSSGetInt_t fn, const char* name, int* outVal, DWORD* outEx) {
        __try {
            int v = fn(name);
            if (outVal) *outVal = v;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outEx) *outEx = GetExceptionCode();
            return false;
        }
    }

    bool PodInvokeGetStr(RGSSGetStringUTF8_t fn, const char* name, const char** outStr, DWORD* outEx) {
        __try {
            const char* s = fn(name);
            if (outStr) *outStr = s;
            return true;
        }
        __except (GetExceptionCode()) {
            if (outEx) *outEx = GetExceptionCode();
            return false;
        }
    }

    bool PodInvokeGetBool(RGSSGetBool_t fn, const char* name, int* outVal, DWORD* outEx) {
        __try {
            int v = fn(name);
            if (outVal) *outVal = v;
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

    template <typename T>
    T ResolveExport(HMODULE mod, const char* procName) {
        if (!mod || !procName) return nullptr;
        FARPROC p = GetProcAddress(mod, procName);
        if (!p || !IsPointerInLoadedModule(reinterpret_cast<const void*>(p), mod)) {
            return nullptr;
        }
        return reinterpret_cast<T>(p);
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

        if (!fn_RGSSEval)          fn_RGSSEval          = ResolveExport<RGSSEval_t>(m_rgssModule, "RGSSEval");
        if (!fn_RGSSGetInt)        fn_RGSSGetInt        = ResolveExport<RGSSGetInt_t>(m_rgssModule, "RGSSGetInt");
        if (!fn_RGSSGetDouble)     fn_RGSSGetDouble     = ResolveExport<RGSSGetDouble_t>(m_rgssModule, "RGSSGetDouble");
        if (!fn_RGSSGetBool)       fn_RGSSGetBool       = ResolveExport<RGSSGetBool_t>(m_rgssModule, "RGSSGetBool");
        if (!fn_RGSSGetStringUTF8) fn_RGSSGetStringUTF8 = ResolveExport<RGSSGetStringUTF8_t>(m_rgssModule, "RGSSGetStringUTF8");
        if (!fn_RGSSErrorType)     fn_RGSSErrorType     = ResolveExport<RGSSErrorType_t>(m_rgssModule, "RGSSErrorType");
        if (!fn_RGSSErrorMessage)  fn_RGSSErrorMessage  = ResolveExport<RGSSErrorMessage_t>(m_rgssModule, "RGSSErrorMessage");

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

        const char* globalVarName = "$__rmb_last_result";
        std::string assignScript = std::string(globalVarName) + " = (" + rubyCode + ")";

        LogStep(("Calling RGSSEval: " + assignScript).c_str());
        int evalCode = 0;
        DWORD exCode = 0;
        if (!PodInvokeEval(fn_RGSSEval, assignScript.c_str(), &evalCode, &exCode)) {
            char buf[128]{};
            sprintf_s(buf, "RGSSEval SEH exception 0x%08X", static_cast<unsigned int>(exCode));
            LogStep(buf);
            return { false, "{\"error\":\"" + EscapeJsonString(buf) + "\"}" };
        }

        char codeBuf[128]{};
        sprintf_s(codeBuf, "RGSSEval returned %d; calling RGSSErrorType", evalCode);
        LogStep(codeBuf);

        int errType = 0;
        if (fn_RGSSErrorType && IsPointerInLoadedModule(reinterpret_cast<const void*>(fn_RGSSErrorType), m_rgssModule)) {
            if (!PodInvokeErrType(fn_RGSSErrorType, &errType, &exCode)) {
                char buf[128]{};
                sprintf_s(buf, "RGSSErrorType SEH exception 0x%08X", static_cast<unsigned int>(exCode));
                LogStep(buf);
                return { false, "{\"error\":\"" + EscapeJsonString(buf) + "\"}" };
            }
        }

        char errTypeBuf[128]{};
        sprintf_s(errTypeBuf, "RGSSErrorType = %d", errType);
        LogStep(errTypeBuf);

        if (errType != 0) {
            const char* errMsg = nullptr;
            if (fn_RGSSErrorMessage && IsPointerInLoadedModule(reinterpret_cast<const void*>(fn_RGSSErrorMessage), m_rgssModule)) {
                if (!PodInvokeErrMsg(fn_RGSSErrorMessage, &errMsg, &exCode)) {
                    char buf[128]{};
                    sprintf_s(buf, "RGSSErrorMessage SEH exception 0x%08X", static_cast<unsigned int>(exCode));
                    LogStep(buf);
                    return { false, "{\"error\":\"" + EscapeJsonString(buf) + "\"}" };
                }
            }
            LogStep(errMsg ? errMsg : "RGSS eval error");
            return { false, "{\"error\":\"" + EscapeJsonString(errMsg ? errMsg : "RGSS eval error") + "\"}" };
        }

        if (fn_RGSSGetInt && IsPointerInLoadedModule(reinterpret_cast<const void*>(fn_RGSSGetInt), m_rgssModule)) {
            LogStep("Trying RGSSGetInt");
            int iv = 0;
            if (PodInvokeGetInt(fn_RGSSGetInt, globalVarName, &iv, &exCode)) {
                char buf[128]{};
                sprintf_s(buf, "RGSSGetInt -> %d", iv);
                LogStep(buf);
                return { true, "{\"result\":" + std::to_string(iv) + "}" };
            }
            char buf[128]{};
            sprintf_s(buf, "RGSSGetInt SEH exception 0x%08X", static_cast<unsigned int>(exCode));
            LogStep(buf);
        }

        if (fn_RGSSGetStringUTF8 && IsPointerInLoadedModule(reinterpret_cast<const void*>(fn_RGSSGetStringUTF8), m_rgssModule)) {
            LogStep("Trying RGSSGetStringUTF8");
            const char* outStr = nullptr;
            if (PodInvokeGetStr(fn_RGSSGetStringUTF8, globalVarName, &outStr, &exCode) && outStr) {
                LogStep("RGSSGetStringUTF8 succeeded");
                return { true, "{\"result\":\"" + EscapeJsonString(outStr) + "\"}" };
            }
            char buf[128]{};
            sprintf_s(buf, "RGSSGetStringUTF8 failed/SEH 0x%08X", static_cast<unsigned int>(exCode));
            LogStep(buf);
        }

        if (fn_RGSSGetBool && IsPointerInLoadedModule(reinterpret_cast<const void*>(fn_RGSSGetBool), m_rgssModule)) {
            LogStep("Trying RGSSGetBool");
            int bv = 0;
            if (PodInvokeGetBool(fn_RGSSGetBool, globalVarName, &bv, &exCode)) {
                LogStep("RGSSGetBool succeeded");
                return { true, std::string("{\"result\":") + (bv ? "true}" : "false}") };
            }
            char buf[128]{};
            sprintf_s(buf, "RGSSGetBool SEH exception 0x%08X", static_cast<unsigned int>(exCode));
            LogStep(buf);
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
