#include <filesystem>
#include <mutex>

#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <windows.h>
#include <unknwn.h>

// Non-eliminated signature marker so the installer can detect Living Curse's proxy
// vs. third-party dinput8.dll proxies during upgrades/reinstalls.
extern "C" __declspec(dllexport) extern const char kLivingCurseProxySignature[] = "LIVING_CURSE_DINPUT8_PROXY_V1";

namespace {

using DirectInput8CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using DllCanUnloadNowFn = HRESULT(WINAPI*)();
using DllGetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
using DllRegisterServerFn = HRESULT(WINAPI*)();
using DllUnregisterServerFn = HRESULT(WINAPI*)();
using GetdfDIJoystickFn = const void*(WINAPI*)();

HMODULE g_self_module = nullptr;
HMODULE g_real_dinput8 = nullptr;

DirectInput8CreateFn g_orig_DirectInput8Create = nullptr;
DllCanUnloadNowFn g_orig_DllCanUnloadNow = nullptr;
DllGetClassObjectFn g_orig_DllGetClassObject = nullptr;
DllRegisterServerFn g_orig_DllRegisterServer = nullptr;
DllUnregisterServerFn g_orig_DllUnregisterServer = nullptr;
GetdfDIJoystickFn g_orig_GetdfDIJoystick = nullptr;

std::once_flag g_real_once;
std::once_flag g_hook_once;

void load_real_dinput8() {
    wchar_t sys_dir[MAX_PATH]{};
    const UINT len = GetSystemDirectoryW(sys_dir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return;
    }

    // Load strictly from System32 to guarantee zero recursive self-loading.
    const std::filesystem::path real_path = std::filesystem::path(sys_dir) / L"dinput8.dll";
    g_real_dinput8 = LoadLibraryW(real_path.c_str());
    if (g_real_dinput8 == nullptr) {
        return;
    }

    g_orig_DirectInput8Create = reinterpret_cast<DirectInput8CreateFn>(
        GetProcAddress(g_real_dinput8, "DirectInput8Create"));
    g_orig_DllCanUnloadNow = reinterpret_cast<DllCanUnloadNowFn>(
        GetProcAddress(g_real_dinput8, "DllCanUnloadNow"));
    g_orig_DllGetClassObject = reinterpret_cast<DllGetClassObjectFn>(
        GetProcAddress(g_real_dinput8, "DllGetClassObject"));
    g_orig_DllRegisterServer = reinterpret_cast<DllRegisterServerFn>(
        GetProcAddress(g_real_dinput8, "DllRegisterServer"));
    g_orig_DllUnregisterServer = reinterpret_cast<DllUnregisterServerFn>(
        GetProcAddress(g_real_dinput8, "DllUnregisterServer"));
    g_orig_GetdfDIJoystick = reinterpret_cast<GetdfDIJoystickFn>(
        GetProcAddress(g_real_dinput8, "GetdfDIJoystick"));
}

void ensure_real_dinput8() {
    std::call_once(g_real_once, load_real_dinput8);
}

void load_living_curse_hook() {
    if (g_self_module == nullptr) {
        return;
    }

    wchar_t self_path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(g_self_module, self_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return;
    }

    const std::filesystem::path loader_dir = std::filesystem::path(self_path).parent_path();
    const std::filesystem::path primary_hook = loader_dir / L"LivingCurse" / L"LivingCurse.Hook.dll";
    const std::filesystem::path fallback_hook = loader_dir / L"LivingCurse.Hook.dll";

    std::error_code ec;
    if (std::filesystem::exists(primary_hook, ec)) {
        LoadLibraryW(primary_hook.c_str());
    } else if (std::filesystem::exists(fallback_hook, ec)) {
        LoadLibraryW(fallback_hook.c_str());
    }
}

} // namespace

extern "C" HRESULT WINAPI Proxy_DirectInput8Create(
    HINSTANCE hinst,
    DWORD dwVersion,
    REFIID riidltf,
    LPVOID* ppvOut,
    LPUNKNOWN punkOuter) {
    ensure_real_dinput8();
    std::call_once(g_hook_once, load_living_curse_hook);

    if (g_orig_DirectInput8Create == nullptr) {
        return E_FAIL;
    }
    return g_orig_DirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
}

extern "C" HRESULT WINAPI Proxy_DllCanUnloadNow() {
    ensure_real_dinput8();
    if (g_orig_DllCanUnloadNow == nullptr) {
        return S_FALSE;
    }
    return g_orig_DllCanUnloadNow();
}

extern "C" HRESULT WINAPI Proxy_DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    ensure_real_dinput8();
    if (g_orig_DllGetClassObject == nullptr) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    return g_orig_DllGetClassObject(rclsid, riid, ppv);
}

extern "C" HRESULT WINAPI Proxy_DllRegisterServer() {
    ensure_real_dinput8();
    if (g_orig_DllRegisterServer == nullptr) {
        return E_FAIL;
    }
    return g_orig_DllRegisterServer();
}

extern "C" HRESULT WINAPI Proxy_DllUnregisterServer() {
    ensure_real_dinput8();
    if (g_orig_DllUnregisterServer == nullptr) {
        return E_FAIL;
    }
    return g_orig_DllUnregisterServer();
}

extern "C" const void* WINAPI Proxy_GetdfDIJoystick() {
    ensure_real_dinput8();
    if (g_orig_GetdfDIJoystick == nullptr) {
        return nullptr;
    }
    return g_orig_GetdfDIJoystick();
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_self_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}
