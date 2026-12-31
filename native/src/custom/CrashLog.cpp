#include "custom/CrashLog.h"
#include "custom/FirstRun.h"

#include <windows.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

#include "core/Log.h"

namespace otb::custom {
namespace {
std::wstring& logPath = *new std::wstring;  // never freed: a crash may come while the program ends
std::string Where(DWORD64 address) {
    char text[96];
    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(address), &module) && module) {
        wchar_t path[MAX_PATH] = L"";
        GetModuleFileNameW(module, path, MAX_PATH);
        std::wstring file = path;
        size_t slash = file.find_last_of(L'\\');
        file = slash == std::wstring::npos ? file : file.substr(slash + 1);
        std::string name;
        const int needed = WideCharToMultiByte(CP_UTF8, 0, file.c_str(), int(file.size()), nullptr, 0, nullptr, nullptr);
        if (needed > 0) {
            name.resize(size_t(needed));
            WideCharToMultiByte(CP_UTF8, 0, file.c_str(), int(file.size()), name.data(), needed, nullptr, nullptr);
        }
        snprintf(text, sizeof(text), "%s+0x%llx", name.c_str(), static_cast<unsigned long long>(address - reinterpret_cast<DWORD64>(module)));
    } else {
        snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(address));
    }
    return text;
}

// The instruction the context stands at, and the step out of a function without unwind data (a leaf).
#if defined(__aarch64__)
DWORD64& Instruction(CONTEXT& context) { return context.Pc; }
bool LeaveLeaf(CONTEXT& context) {
    // A leaf leaves its return address in the link register; the same address again would go round for ever.
    if (!context.Lr || context.Pc == context.Lr) return false;
    context.Pc = context.Lr;
    return true;
}
#else
DWORD64& Instruction(CONTEXT& context) { return context.Rip; }
bool LeaveLeaf(CONTEXT& context) {
    if (!context.Rsp) return false;
    DWORD64 nextRip = 0;
    SIZE_T read = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(context.Rsp), &nextRip, sizeof(nextRip), &read) || read != sizeof(nextRip) || !nextRip)
        return false;
    context.Rip = nextRip;
    context.Rsp += 8;
    return true;
}
#endif

// The call stack from `context` (the unwind data: no symbols needed).
std::string Stack(CONTEXT context) {
    std::string stack;
    for (int frame = 0; frame < 24 && Instruction(context); ++frame) {
        stack += (frame ? " < " : "") + Where(Instruction(context));
        DWORD64 base = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(Instruction(context), &base, nullptr);
        if (!function) {
            if (!LeaveLeaf(context)) break;
            continue;
        }
        void* handler = nullptr;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, Instruction(context), function, &context, &handler, &establisher, nullptr);
    }
    return stack;
}

// Written without the log's lock: the crash may have happened while it was held.
void Write(const std::string& head, const std::string& stack) {
    if (FILE* file = _wfopen(logPath.c_str(), L"ab")) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        std::fprintf(file, "%04d-%02d-%02dT%02d:%02d:%02d.%03d [crash] %s (thread %lu)\r\n%04d-%02d-%02dT%02d:%02d:%02d.%03d [crash] stack %s\r\n", now.wYear,
                     now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, head.c_str(), GetCurrentThreadId(), now.wYear, now.wMonth,
                     now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, stack.c_str());
        std::fclose(file);
    }
}

LONG WINAPI Crashed(EXCEPTION_POINTERS* info) {
    char head[160];
    snprintf(head, sizeof(head), "exception 0x%08lx at %s", info->ExceptionRecord->ExceptionCode,
             Where(reinterpret_cast<DWORD64>(info->ExceptionRecord->ExceptionAddress)).c_str());
    Write(head, Stack(*info->ContextRecord));
    return EXCEPTION_CONTINUE_SEARCH;
}

// the ends the filter above never sees — an exception nobody caught (std::terminate), abort(), a pure
// virtual call — are written down too, with the stack of the thread that ended it.
void Ended(const char* why) {
    static volatile LONG once = 0;
    if (InterlockedExchange(&once, 1)) return;
    CONTEXT context{};
    RtlCaptureContext(&context);
    std::string head = why;
    if (std::exception_ptr pending = std::current_exception()) {
        try {
            std::rethrow_exception(pending);
        } catch (const std::exception& error) {
            head += std::string(": ") + error.what();
        } catch (...) {
            head += ": unknown exception";
        }
    }
    Write(head, Stack(context));
}

// Windows' own crash dumps (Windows Error Reporting LocalDumps) for this program, in Native\dumps — they
// catch what no handler in the app can (a corrupted heap ends the process at once). Needs an elevated start; set once.
void AskForDumps() {
    std::wstring folder = DataFolder() + L"\\dumps";
    CreateDirectoryW(folder.c_str(), nullptr);
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Windows Error Reporting\\LocalDumps\\OneTaskBarNative.exe", 0, nullptr, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    wchar_t current[MAX_PATH * 2] = L"";
    DWORD size = sizeof(current), type = 0;
    bool same = RegQueryValueExW(key, L"DumpFolder", nullptr, &type, reinterpret_cast<BYTE*>(current), &size) == ERROR_SUCCESS && folder == current;
    if (!same) {
        DWORD count = 5, kind = 1;  // five mini dumps
        RegSetValueExW(key, L"DumpFolder", 0, REG_EXPAND_SZ, reinterpret_cast<const BYTE*>(folder.c_str()), DWORD((folder.size() + 1) * sizeof(wchar_t)));
        RegSetValueExW(key, L"DumpCount", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&count), sizeof(count));
        RegSetValueExW(key, L"DumpType", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&kind), sizeof(kind));
        Log("app", "crash dumps go to Native\\dumps");
    }
    RegCloseKey(key);
}
}  // namespace

void InstallCrashLog() {
    logPath = DataFolder() + L"\\native.log";
    SetUnhandledExceptionFilter(&Crashed);
    std::set_terminate([] {
        Ended("terminate");
        std::abort();
    });
    std::signal(SIGABRT, [](int) { Ended("abort"); });
    _set_purecall_handler([] {
        Ended("pure virtual call");
        std::abort();
    });
    // Elevated starts get no package identity (no Windows notifications): worth seeing in the log.
    AccountState account = ReadAccount();
    if (account.elevated) AskForDumps();
    // The helper always runs that way, and shares this log.
    if (account.elevated && std::wstring(GetCommandLineW()).find(L"--admin-helper") == std::wstring::npos)
        Log("app", std::string("running elevated (administrator): Windows notifications need a normal start; ") +
                       (account.fullOnly ? "no limited token (" : "limited token exists (") + (account.builtIn ? "built-in Administrator, " : "") +
                       "EnableLUA=" + std::to_string(account.enableLua) + ", FilterAdministratorToken=" + std::to_string(account.filterAdmin) + ")");
}
}  // namespace otb::custom
