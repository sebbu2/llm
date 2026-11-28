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
    // RGSS3 exported API functions (present in RGSS301.dll)
    using RGSSEval_t           = int(*)(const char* script);
    using RGSSGetInt_t         = int(*)(const char* name);
    using RGSSGetDouble_t      = double(*)(const char* name);
    using RGSSGetBool_t        = int(*)(const char* name);
    using RGSSGetStringUTF8_t  = const char*(*)(const char* name);
    using RGSSErrorType_t      = int(*)();
    using RGSSErrorMessage_t   = const char*(*)();

    // Calling RGSSEval directly from a non-Ruby background pipe thread can race with
    // RGSS's Ruby VM / GVL / frame loop and crash the process. Instead, we queue
    // scripts to be executed safely when the game's window/message loop or RGSS
    // main thread pumps messages, or when explicitly requested.
    struct PendingEvalRequest {
        std::mutex mtx;
        bool hasRequest = false;
        bool completed = false;
        std::string script;
        bool success = false;
        std::string jsonResult;
    };

    PendingEvalRequest g_PendingEval;
    std::mutex g_EvalCallMutex;
    HHOOK g_MsgHook = nullptr;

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

    static RgssBridge* s_Instance;

    static LRESULT CALLBACK MainThreadMsgProc(int code, WPARAM wParam, LPARAM lParam) {
        if (code >= 0 && s_Instance) {
            s_Instance->DrainPendingEvalOnGameThread();
        }
        return CallNextHookEx(g_MsgHook, code, wParam, lParam);
    }

    void EnsureMainThreadHook() {
        if (g_MsgHook) return;
        HWND hwnd = FindWindowW(nullptr, nullptr);
        DWORD mainThreadId = 0;
        if (hwnd) {
            mainThreadId = GetWindowThreadProcessId(hwnd, nullptr);
        }
        if (mainThreadId == 0) {
            mainThreadId = GetCurrentThreadId();
        }
        g_MsgHook = SetWindowsHookExW(WH_GETMESSAGE, MainThreadMsgProc, nullptr, mainThreadId);
        if (hwnd && mainThreadId != 0) {
            PostMessageW(hwnd, WM_NULL, 0, 0);
        }
    }

    void DrainPendingEvalOnGameThread() {
        std::lock_guard<std::mutex> lock(g_PendingEval.mtx);
        if (!g_PendingEval.hasRequest || g_PendingEval.completed) return;

        BridgeResponse resp = ExecuteEvalDirect(g_PendingEval.script);
        g_PendingEval.success = resp.success;
        g_PendingEval.jsonResult = resp.jsonPayload;
        g_PendingEval.completed = true;
        g_PendingEval.hasRequest = false;
    }

    BridgeResponse ExecuteEvalDirect(const std::string& rubyCode) {
        if (!fn_RGSSEval) {
            return { false, "{\"error\":\"RGSSEval export not found in RGSS module\"}" };
        }

        // Guard against nil/uninitialized globals and wrap safely so undefined variables
        // return nil/false/0 cleanly rather than raising unhandled Ruby errors.
        const char* globalVarName = "$__rmb_last_result";
        std::string assignScript =
            "begin; " + std::string(globalVarName) + " = (" + rubyCode + "); "
            "rescue => e; " + std::string(globalVarName) + " = \"ERR: #{e.class}: #{e.message}\"; end";

        int evalCode = 0;
        DWORD exCode = 0;
        if (!InvokeRgssEvalSeh(fn_RGSSEval, assignScript.c_str(), &evalCode, &exCode)) {
            char buf[128]{};
            sprintf_s(buf, "RGSSEval SEH exception 0x%08X", static_cast<unsigned int>(exCode));
            return { false, "{\"error\":\"" + EscapeJsonString(buf) + "\"}" };
        }

        int errType = fn_RGSSErrorType ? fn_RGSSErrorType() : 0;
        if (errType != 0) {
            const char* errMsg = fn_RGSSErrorMessage ? fn_RGSSErrorMessage() : "RGSS eval error";
            return { false, "{\"error\":\"" + EscapeJsonString(errMsg ? errMsg : "RGSS eval error") + "\"}" };
        }

        if (fn_RGSSGetStringUTF8) {
            std::string strScript = std::string("$__rmb_str_result = (") + globalVarName + ").inspect.to_s";
            InvokeRgssEvalSeh(fn_RGSSEval, strScript.c_str(), &evalCode, &exCode);
            const char* outStr = nullptr;
            if (InvokeRgssGetStringSeh(fn_RGSSGetStringUTF8, "$__rmb_str_result", &outStr, &exCode) && outStr) {
                return { true, "{\"result\":\"" + EscapeJsonString(outStr) + "\"}" };
            }
        }

        if (fn_RGSSGetInt) {
            int iv = 0;
            if (InvokeRgssGetIntSeh(fn_RGSSGetInt, globalVarName, &iv, &exCode)) {
                return { true, "{\"result\":" + std::to_string(iv) + "}" };
            }
        }

        if (fn_RGSSGetBool) {
            int bv = 0;
            if (InvokeRgssGetBoolSeh(fn_RGSSGetBool, globalVarName, &bv, &exCode)) {
                return { true, std::string("{\"result\":") + (bv ? "true}" : "false}") };
            }
        }

        return { true, "{\"result\":\"ok\"}" };
    }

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
        s_Instance = this;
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
    RgssBridge() { s_Instance = this; }
    ~RgssBridge() override {
        if (g_MsgHook) {
            UnhookWindowsHookEx(g_MsgHook);
            g_MsgHook = nullptr;
        }
        if (s_Instance == this) s_Instance = nullptr;
    }

    EngineType GetType() const override { return EngineType::RGSS_XPVXAce; }
    const char* GetName() const override { return "RGSS (RPG Maker XP / VX / VX Ace)"; }

    bool Initialize() override {
        return BindSymbolsIfNeeded();
    }

    BridgeResponse Eval(const std::string& rubyCode) override {
        if (!BindSymbolsIfNeeded()) {
            return { false, "{\"error\":\"RGSS Ruby VM not initialized yet (RGSS*.dll not loaded)\"}" };
        }

        std::lock_guard<std::mutex> callLock(g_EvalCallMutex);
        EnsureMainThreadHook();

        {
            std::lock_guard<std::mutex> lock(g_PendingEval.mtx);
            g_PendingEval.script = rubyCode;
            g_PendingEval.hasRequest = true;
            g_PendingEval.completed = false;
            g_PendingEval.success = false;
            g_PendingEval.jsonResult.clear();
        }

        // Poke any top-level window so GetMessage/PeekMessage fires our hook on the GUI/main thread
        HWND hwnd = FindWindowW(nullptr, nullptr);
        for (int i = 0; i < 40; ++i) {
            {
                std::lock_guard<std::mutex> lock(g_PendingEval.mtx);
                if (g_PendingEval.completed) {
                    return { g_PendingEval.success, g_PendingEval.jsonResult };
                }
            }
            if (hwnd) {
                PostMessageW(hwnd, WM_NULL, 0, 0);
            }
            Sleep(25);
        }

        // If the RGSS main thread is inside Graphics.update without pumping Windows messages,
        // fall back to direct execution guarded by SEH + begin/rescue
        {
            std::lock_guard<std::mutex> lock(g_PendingEval.mtx);
            g_PendingEval.hasRequest = false;
        }
        return ExecuteEvalDirect(rubyCode);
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

RgssBridge* RgssBridge::s_Instance = nullptr;

std::unique_ptr<IEngineBridge> CreateRgssBridge() {
    return std::make_unique<RgssBridge>();
}
