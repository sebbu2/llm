#include "../bridge_core.h"
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cwctype>
#include <string>

class RgssBridge : public IEngineBridge {
private:
    using VALUE = uintptr_t;
    using rb_eval_string_protect_t = VALUE(*)(const char* str, int* state);
    using rb_string_value_cstr_t   = char*(*)(volatile VALUE* ptr);
    using rb_funcall_t             = VALUE(*)(VALUE recv, uintptr_t mid, int n, ...);
    using rb_intern_t              = uintptr_t(*)(const char* name);

    HMODULE m_rgssModule = nullptr;
    rb_eval_string_protect_t fn_rb_eval_string_protect = nullptr;
    rb_string_value_cstr_t   fn_rb_string_value_cstr   = nullptr;
    rb_funcall_t             fn_rb_funcall             = nullptr;
    rb_intern_t              fn_rb_intern              = nullptr;

    static bool ContainsCaseInsensitive(const wchar_t* haystack, const wchar_t* needle) {
        if (!haystack || !needle) return false;
        std::wstring h(haystack);
        std::wstring n(needle);
        for (auto& c : h) c = static_cast<wchar_t>(towlower(c));
        for (auto& c : n) c = static_cast<wchar_t>(towlower(c));
        return h.find(n) != std::wstring::npos;
    }

    HMODULE FindRgssModule() {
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
        if (fn_rb_eval_string_protect) return true;
        if (!m_rgssModule) {
            m_rgssModule = FindRgssModule();
        }
        if (!m_rgssModule) return false;

        fn_rb_eval_string_protect = reinterpret_cast<rb_eval_string_protect_t>(
            GetProcAddress(m_rgssModule, "rb_eval_string_protect"));
        fn_rb_string_value_cstr = reinterpret_cast<rb_string_value_cstr_t>(
            GetProcAddress(m_rgssModule, "rb_string_value_cstr"));
        fn_rb_funcall = reinterpret_cast<rb_funcall_t>(
            GetProcAddress(m_rgssModule, "rb_funcall"));
        fn_rb_intern = reinterpret_cast<rb_intern_t>(
            GetProcAddress(m_rgssModule, "rb_intern"));

        return fn_rb_eval_string_protect != nullptr;
    }

public:
    EngineType GetType() const override { return EngineType::RGSS_XPVXAce; }
    const char* GetName() const override { return "RGSS (RPG Maker XP / VX / VX Ace)"; }

    bool Initialize() override {
        return BindSymbolsIfNeeded();
    }

    BridgeResponse Eval(const std::string& rubyCode) override {
        if (!BindSymbolsIfNeeded()) {
            return { false, "{\"error\":\"RGSS Ruby VM not initialized yet (RGSS*.dll not loaded)\"}" };
        }

        std::string wrapped = "(" + rubyCode + ").inspect";
        int state = 0;
        VALUE res = fn_rb_eval_string_protect(wrapped.c_str(), &state);

        if (state != 0) {
            VALUE err = fn_rb_eval_string_protect("$!.to_s", &state);
            const char* errMsg = (fn_rb_string_value_cstr && err) ? fn_rb_string_value_cstr(&err) : "Ruby exception";
            return { false, std::string("{\"error\":\"") + errMsg + "\"}" };
        }

        if (fn_rb_string_value_cstr && res) {
            const char* cstr = fn_rb_string_value_cstr(&res);
            return { true, std::string("{\"result\":") + (cstr ? cstr : "null") + "}" };
        }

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
