#include "../bridge_core.h"
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cwctype>
#include <condition_variable>
#include <mutex>
#include <string>

namespace {
    using RGSSEval_t = int(*)(const char* script);

    std::mutex g_LogMutex;
    std::mutex g_JobMutex;
    std::condition_variable g_JobCv;

    struct EvalJob {
        uint64_t id = 0;
        bool pending = false;
        bool done = false;
        std::string script;
        int evalCode = 0;
        DWORD sehCode = 0;
        bool sehOk = false;
    };

    EvalJob g_Job;
    HHOOK g_GetMsgHook = nullptr;
    HHOOK g_CallWndHook = nullptr;
    DWORD g_HookedThreadId = 0;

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

    HWND FindGameWindowForCurrentProcess() {
        struct EnumCtx {
            DWORD pid;
            HWND hwnd;
        } ctx{ GetCurrentProcessId(), nullptr };

        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<EnumCtx*>(lp);
            DWORD wPid = 0;
            GetWindowThreadProcessId(h, &wPid);
            if (wPid == c->pid && IsWindowVisible(h)) {
                c->hwnd = h;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));

        if (!ctx.hwnd) {
            EnumWindows([](HWND h, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<EnumCtx*>(lp);
                DWORD wPid = 0;
                GetWindowThreadProcessId(h, &wPid);
                if (wPid == c->pid) {
                    c->hwnd = h;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ctx));
        }
        return ctx.hwnd;
    }
}

class RgssBridge : public IEngineBridge {
private:
    HMODULE m_rgssModule = nullptr;
    RGSSEval_t fn_RGSSEval = nullptr;
    uint64_t m_nextJobId = 1;

    static RgssBridge* s_BridgeInstance;

    static LRESULT CALLBACK GameThreadGetMsgProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode >= 0 && s_BridgeInstance) {
            s_BridgeInstance->TryProcessQueuedJobOnGameThread("WH_GETMESSAGE");
        }
        return CallNextHookEx(g_GetMsgHook, nCode, wParam, lParam);
    }

    static LRESULT CALLBACK GameThreadCallWndProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode >= 0 && s_BridgeInstance) {
            s_BridgeInstance->TryProcessQueuedJobOnGameThread("WH_CALLWNDPROC");
        }
        return CallNextHookEx(g_CallWndHook, nCode, wParam, lParam);
    }

    void EnsureGameThreadHooks() {
        HWND hwnd = FindGameWindowForCurrentProcess();
        DWORD tid = hwnd ? GetWindowThreadProcessId(hwnd, nullptr) : 0;
        if (tid == 0) return;

        if (g_HookedThreadId != 0 && g_HookedThreadId != tid) {
            if (g_GetMsgHook) { UnhookWindowsHookEx(g_GetMsgHook); g_GetMsgHook = nullptr; }
            if (g_CallWndHook) { UnhookWindowsHookEx(g_CallWndHook); g_CallWndHook = nullptr; }
            g_HookedThreadId = 0;
        }

        if (g_HookedThreadId == 0) {
            g_HookedThreadId = tid;
            g_GetMsgHook = SetWindowsHookExW(WH_GETMESSAGE, GameThreadGetMsgProc, nullptr, tid);
            g_CallWndHook = SetWindowsHookExW(WH_CALLWNDPROC, GameThreadCallWndProc, nullptr, tid);
            char buf[192]{};
            snprintf(buf, sizeof(buf), "Installed hooks on game thread tid=%u (getmsg=%p, callwnd=%p)",
                     static_cast<unsigned int>(tid), g_GetMsgHook, g_CallWndHook);
            LogStep(buf);
        }

        if (hwnd) {
            // SendMessageW dispatches synchronously on the window's thread via WH_CALLWNDPROC
            // without requiring the game loop to hit GetMessageW/PeekMessageW right away.
            SendMessageTimeoutW(hwnd, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 100, nullptr);
        }
    }

    void TryProcessQueuedJobOnGameThread(const char* sourceHook) {
        uint64_t jobId = 0;
        std::string scriptCopy;
        {
            std::lock_guard<std::mutex> lock(g_JobMutex);
            if (!g_Job.pending || g_Job.done) return;
            jobId = g_Job.id;
            scriptCopy = g_Job.script;
        }

        if (!fn_RGSSEval || !IsPointerInLoadedModule(reinterpret_cast<const void*>(fn_RGSSEval), m_rgssModule)) {
            std::lock_guard<std::mutex> lock(g_JobMutex);
            if (g_Job.id == jobId && g_Job.pending && !g_Job.done) {
                g_Job.sehOk = false;
                g_Job.sehCode = ERROR_INVALID_FUNCTION;
                g_Job.done = true;
                g_Job.pending = false;
                g_JobCv.notify_all();
            }
            return;
        }

        char startBuf[192]{};
        snprintf(startBuf, sizeof(startBuf), "[%s] Job #%llu: Calling RGSSEval",
                 sourceHook ? sourceHook : "HOOK", static_cast<unsigned long long>(jobId));
        LogStep(startBuf);

        int code = 0;
        DWORD ex = 0;
        bool ok = PodInvokeEval(fn_RGSSEval, scriptCopy.c_str(), &code, &ex);

        {
            std::lock_guard<std::mutex> lock(g_JobMutex);
            if (g_Job.id == jobId && !g_Job.done) {
                g_Job.evalCode = code;
                g_Job.sehCode = ex;
                g_Job.sehOk = ok;
                g_Job.done = true;
                g_Job.pending = false;
                g_JobCv.notify_all();
            }
        }

        char doneBuf[192]{};
        snprintf(doneBuf, sizeof(doneBuf), "[%s] Job #%llu: RGSSEval finished (ok=%d, code=%d, seh=0x%08X)",
                 sourceHook ? sourceHook : "HOOK", static_cast<unsigned long long>(jobId),
                 ok ? 1 : 0, code, static_cast<unsigned int>(ex));
        LogStep(doneBuf);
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
    RgssBridge() { s_BridgeInstance = this; }
    ~RgssBridge() override {
        if (g_GetMsgHook) { UnhookWindowsHookEx(g_GetMsgHook); g_GetMsgHook = nullptr; }
        if (g_CallWndHook) { UnhookWindowsHookEx(g_CallWndHook); g_CallWndHook = nullptr; }
        if (s_BridgeInstance == this) {
            s_BridgeInstance = nullptr;
        }
    }

    EngineType GetType() const override { return EngineType::RGSS_XPVXAce; }
    const char* GetName() const override { return "RGSS (RPG Maker XP / VX / VX Ace)"; }

    bool Initialize() override {
        return BindSymbolsIfNeeded();
    }

    BridgeResponse Eval(const std::string& rubyCode) override {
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

        wchar_t tempPath[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, tempPath) == 0) {
            return { false, "{\"error\":\"GetTempPathW failed\"}" };
        }
        wchar_t outFileW[MAX_PATH]{};
        swprintf_s(outFileW, L"%s\\rmb_eval_%u.txt", tempPath, static_cast<unsigned int>(GetCurrentProcessId()));

        char outFileUtf8[MAX_PATH * 3]{};
        WideCharToMultiByte(CP_UTF8, 0, outFileW, -1, outFileUtf8, sizeof(outFileUtf8), nullptr, nullptr);

        std::string rbPath;
        for (const char* p = outFileUtf8; *p; ++p) {
            if (*p == '\\') rbPath += "\\\\";
            else if (*p == '"') rbPath += "\\\"";
            else rbPath.push_back(*p);
        }

        DeleteFileW(outFileW);

        // Use safe to_s/class fallback for complex objects like $game_actors[1] so huge inspect dumps
        // don't stall or fail on custom/C-level Ruby objects.
        std::string script =
            "begin; "
            "__v = (" + rubyCode + "); "
            "__str = if __v.nil? then 'nil' "
            "elsif __v.is_a?(Integer) || __v.is_a?(Float) || __v.is_a?(TrueClass) || __v.is_a?(FalseClass) || __v.is_a?(String) || __v.is_a?(Symbol) || __v.is_a?(Array) || __v.is_a?(Hash) then __v.inspect "
            "else \"#<#{__v.class}:0x#{(__v.__id__ << 1).to_s(16)}>\" end; "
            "File.open(\"" + rbPath + "\", \"wb\") { |f| f.write(\"OK:\" + __str.to_s[0, 12000]) }; "
            "rescue => __e; "
            "File.open(\"" + rbPath + "\", \"wb\") { |f| f.write(\"ERR:\" + __e.class.to_s + \": \" + __e.message.to_s[0, 4000]) }; "
            "end";

        uint64_t jobId = 0;
        {
            std::lock_guard<std::mutex> lock(g_JobMutex);
            jobId = m_nextJobId++;
            g_Job.id = jobId;
            g_Job.script = script;
            g_Job.evalCode = 0;
            g_Job.sehCode = 0;
            g_Job.sehOk = false;
            g_Job.done = false;
            g_Job.pending = true;
        }

        bool completedOnGameThread = false;
        for (int attempt = 0; attempt < 20; ++attempt) {
            EnsureGameThreadHooks();

            std::unique_lock<std::mutex> lock(g_JobMutex);
            if (g_JobCv.wait_for(lock, std::chrono::milliseconds(150), [&]() {
                return g_Job.id == jobId && g_Job.done;
            })) {
                completedOnGameThread = true;
                break;
            }
        }

        if (!completedOnGameThread) {
            std::lock_guard<std::mutex> lock(g_JobMutex);
            if (g_Job.id == jobId) {
                g_Job.pending = false;
            }
            LogStep("Timed out waiting for game thread to run RGSSEval");
            return { false, "{\"error\":\"Timed out waiting for RGSS main thread (game may be in modal/blocking state)\"}" };
        }

        bool sehOk = false;
        int evalCode = 0;
        DWORD sehCode = 0;
        {
            std::lock_guard<std::mutex> lock(g_JobMutex);
            sehOk = g_Job.sehOk;
            evalCode = g_Job.evalCode;
            sehCode = g_Job.sehCode;
        }

        if (!sehOk) {
            char buf[128]{};
            sprintf_s(buf, "RGSSEval SEH exception 0x%08X on game thread", static_cast<unsigned int>(sehCode));
            LogStep(buf);
            return { false, "{\"error\":\"" + EscapeJsonString(buf) + "\"}" };
        }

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

        char okBuf[128]{};
        snprintf(okBuf, sizeof(okBuf), "Eval finished on game thread (code=%d, no file output)", evalCode);
        LogStep(okBuf);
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

RgssBridge* RgssBridge::s_BridgeInstance = nullptr;

std::unique_ptr<IEngineBridge> CreateRgssBridge() {
    return std::make_unique<RgssBridge>();
}
