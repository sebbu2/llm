#include "bridge_core.h"
#include <windows.h>
#include <thread>
#include <memory>
#include <string>
#include <cwchar>

void RunIpcServer(IEngineBridge* bridge);

namespace {
    std::unique_ptr<IEngineBridge> g_ActiveBridge;
    std::wstring g_InjectedCmdLineW;
    std::string g_InjectedCmdLineA;

    using GetCommandLineW_t = LPWSTR(WINAPI*)();
    using GetCommandLineA_t = LPSTR(WINAPI*)();

    GetCommandLineW_t g_OrigGetCommandLineW = nullptr;
    GetCommandLineA_t g_OrigGetCommandLineA = nullptr;

    LPWSTR WINAPI HookedGetCommandLineW() {
        if (!g_OrigGetCommandLineW) return GetCommandLineW();
        LPWSTR raw = g_OrigGetCommandLineW();
        if (!raw) return raw;
        if (wcsstr(raw, L"--remote-debugging-port") != nullptr) {
            return raw;
        }
        if (g_InjectedCmdLineW.empty()) {
            g_InjectedCmdLineW = std::wstring(raw) + L" --remote-debugging-port=9222";
        }
        return g_InjectedCmdLineW.data();
    }

    LPSTR WINAPI HookedGetCommandLineA() {
        if (!g_OrigGetCommandLineA) return GetCommandLineA();
        LPSTR raw = g_OrigGetCommandLineA();
        if (!raw) return raw;
        if (strstr(raw, "--remote-debugging-port") != nullptr) {
            return raw;
        }
        if (g_InjectedCmdLineA.empty()) {
            g_InjectedCmdLineA = std::string(raw) + " --remote-debugging-port=9222";
        }
        return g_InjectedCmdLineA.data();
    }

    bool PatchIatFunction(HMODULE hModule, const char* targetDll, const char* funcName, void* hookFunc, void** origOut) {
        if (!hModule) return false;
        auto dos = reinterpret_cast<PIMAGE_DOS_HEADER>(hModule);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto nt = reinterpret_cast<PIMAGE_NT_HEADERS>(reinterpret_cast<uint8_t*>(hModule) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        DWORD importRva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
        if (!importRva) return false;

        auto impDesc = reinterpret_cast<PIMAGE_IMPORT_DESCRIPTOR>(reinterpret_cast<uint8_t*>(hModule) + importRva);
        for (; impDesc->Name != 0; ++impDesc) {
            const char* dllName = reinterpret_cast<const char*>(reinterpret_cast<uint8_t*>(hModule) + impDesc->Name);
            if (_stricmp(dllName, targetDll) != 0) continue;

            auto origThunk = reinterpret_cast<PIMAGE_THUNK_DATA>(reinterpret_cast<uint8_t*>(hModule) + impDesc->OriginalFirstThunk);
            auto firstThunk = reinterpret_cast<PIMAGE_THUNK_DATA>(reinterpret_cast<uint8_t*>(hModule) + impDesc->FirstThunk);

            for (; origThunk->u1.AddressOfData != 0; ++origThunk, ++firstThunk) {
                if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) continue;
                auto byName = reinterpret_cast<PIMAGE_IMPORT_BY_NAME>(reinterpret_cast<uint8_t*>(hModule) + origThunk->u1.AddressOfData);
                if (strcmp(byName->Name, funcName) == 0) {
                    DWORD oldProtect = 0;
                    if (VirtualProtect(&firstThunk->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &oldProtect)) {
                        if (origOut && !*origOut) {
                            *origOut = reinterpret_cast<void*>(firstThunk->u1.Function);
                        }
                        firstThunk->u1.Function = reinterpret_cast<ULONG_PTR>(hookFunc);
                        VirtualProtect(&firstThunk->u1.Function, sizeof(ULONG_PTR), oldProtect, &oldProtect);
                        return true;
                    }
                }
            }
        }
        return false;
    }

    void InstallCmdLineHooks() {
        HMODULE hExe = GetModuleHandleW(nullptr);
        PatchIatFunction(hExe, "kernel32.dll", "GetCommandLineW", &HookedGetCommandLineW, reinterpret_cast<void**>(&g_OrigGetCommandLineW));
        PatchIatFunction(hExe, "kernel32.dll", "GetCommandLineA", &HookedGetCommandLineA, reinterpret_cast<void**>(&g_OrigGetCommandLineA));
    }

    void BootstrapWorker() {
        for (int attempt = 0; attempt < 240; ++attempt) {
            auto nwjs = CreateNwjsBridge();
            if (nwjs->Initialize()) {
                g_ActiveBridge = std::move(nwjs);
                break;
            }

            auto rgss = CreateRgssBridge();
            if (rgss->Initialize()) {
                g_ActiveBridge = std::move(rgss);
                break;
            }

            auto rm2k = CreateRm2kBridge();
            if (rm2k->Initialize()) {
                g_ActiveBridge = std::move(rm2k);
                break;
            }

            Sleep(250);
        }

        if (!g_ActiveBridge) {
            g_ActiveBridge = CreateNwjsBridge();
        }

        RunIpcServer(g_ActiveBridge.get());
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        InstallCmdLineHooks();
        std::thread(BootstrapWorker).detach();
    }
    return TRUE;
}
