#include "crash_handler.hpp"

#include <cstdio>
#include <cstring>
#include <cwchar>

#include <windows.h>
#include <dbghelp.h>

namespace lc::hook {

namespace {

wchar_t g_logs_dir[MAX_PATH]{};
LPTOP_LEVEL_EXCEPTION_FILTER g_prev_filter = nullptr;

LONG WINAPI unhandled_exception_filter(EXCEPTION_POINTERS* exc) {
    if (g_logs_dir[0] != L'\0') {
        SYSTEMTIME st{};
        GetLocalTime(&st);

        wchar_t base_name[96]{};
        _snwprintf_s(
            base_name,
            _countof(base_name),
            _TRUNCATE,
            L"crash_%04u%02u%02u_%02u%02u%02u_%03u",
            st.wYear,
            st.wMonth,
            st.wDay,
            st.wHour,
            st.wMinute,
            st.wSecond,
            st.wMilliseconds);

        wchar_t dmp_path[MAX_PATH]{};
        wchar_t txt_path[MAX_PATH]{};
        _snwprintf_s(dmp_path, _countof(dmp_path), _TRUNCATE, L"%s\\%s.dmp", g_logs_dir, base_name);
        _snwprintf_s(txt_path, _countof(txt_path), _TRUNCATE, L"%s\\%s.txt", g_logs_dir, base_name);

        // 1. Write minidump
        HANDLE dmp_file = CreateFileW(
            dmp_path,
            GENERIC_WRITE,
            FILE_SHARE_READ,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (dmp_file != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION mei{};
            mei.ThreadId = GetCurrentThreadId();
            mei.ExceptionPointers = exc;
            mei.ClientPointers = FALSE;
            MiniDumpWriteDump(
                GetCurrentProcess(),
                GetCurrentProcessId(),
                dmp_file,
                static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory),
                exc ? &mei : nullptr,
                nullptr,
                nullptr);
            CloseHandle(dmp_file);
        }

        // 2. Write concise crash summary text (no heap allocations)
        const DWORD code = (exc && exc->ExceptionRecord) ? exc->ExceptionRecord->ExceptionCode : 0;
        void* fault_addr = (exc && exc->ExceptionRecord) ? exc->ExceptionRecord->ExceptionAddress : nullptr;

        HMODULE fault_mod = nullptr;
        wchar_t mod_path[MAX_PATH] = L"<unknown>";
        ULONG_PTR rva = 0;
        if (fault_addr != nullptr) {
            if (GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    static_cast<LPCWSTR>(fault_addr),
                    &fault_mod) &&
                fault_mod != nullptr) {
                GetModuleFileNameW(fault_mod, mod_path, MAX_PATH);
                rva = reinterpret_cast<ULONG_PTR>(fault_addr) - reinterpret_cast<ULONG_PTR>(fault_mod);
            }
        }

        char report[1024]{};
        const int report_len = snprintf(
            report,
            sizeof(report),
            "LivingCurse Crash Report\r\n"
            "ExceptionCode: 0x%08lX\r\n"
            "FaultAddress:  0x%p\r\n"
            "ModuleBase:    0x%p\r\n"
            "RVA:           0x%llX\r\n"
            "ModulePath:    %ls\r\n",
            code,
            fault_addr,
            static_cast<void*>(fault_mod),
            static_cast<unsigned long long>(rva),
            mod_path);

        HANDLE txt_file = CreateFileW(
            txt_path,
            GENERIC_WRITE,
            FILE_SHARE_READ,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (txt_file != INVALID_HANDLE_VALUE) {
            if (report_len > 0) {
                DWORD written = 0;
                WriteFile(txt_file, report, static_cast<DWORD>(report_len), &written, nullptr);
            }
            CloseHandle(txt_file);
        }
    }

    if (g_prev_filter) {
        return g_prev_filter(exc);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void install_crash_handler(const std::filesystem::path& logs_dir) {
    std::error_code ec;
    std::filesystem::create_directories(logs_dir, ec);

    const std::wstring wdir = logs_dir.wstring();
    wcsncpy_s(g_logs_dir, wdir.c_str(), _TRUNCATE);
    g_prev_filter = SetUnhandledExceptionFilter(unhandled_exception_filter);
}

} // namespace lc::hook
