#include "injector/inject.h"

#include "shared/log.h"

#include <psapi.h>
#include <tlhelp32.h>

#include <cstdio>
#include <vector>

namespace vp {
namespace {

std::string narrow(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size > 0 ? size - 1 : 0), '\0');
    if (size > 1) {
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), size, nullptr, nullptr);
    }
    return out;
}

bool enableDebugPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }
    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &luid)) {
        CloseHandle(token);
        return false;
    }
    TOKEN_PRIVILEGES privileges{};
    privileges.PrivilegeCount = 1;
    privileges.Privileges[0].Luid = luid;
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    const BOOL adjusted = AdjustTokenPrivileges(token, FALSE, &privileges, sizeof(privileges), nullptr, nullptr);
    const bool ok = adjusted && GetLastError() == ERROR_SUCCESS;
    CloseHandle(token);
    return ok;
}

bool processHasModule(DWORD pid, const wchar_t* moduleName) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szModule, moduleName) == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

uintptr_t remoteModuleBase(HANDLE process, const wchar_t* moduleName) {
    HMODULE modules[512]{};
    DWORD needed = 0;
    if (!EnumProcessModulesEx(process, modules, sizeof(modules), &needed, LIST_MODULES_ALL)) {
        return 0;
    }
    const DWORD count = needed / sizeof(HMODULE);
    wchar_t name[MAX_PATH]{};
    for (DWORD i = 0; i < count && i < 512; ++i) {
        if (!GetModuleBaseNameW(process, modules[i], name, MAX_PATH)) {
            continue;
        }
        if (_wcsicmp(name, moduleName) == 0) {
            return reinterpret_cast<uintptr_t>(modules[i]);
        }
    }
    return 0;
}

struct WindowSearch {
    TargetProcess best;
    int bestScore = -1;
};

BOOL CALLBACK windowCallback(HWND window, LPARAM parameter) {
    auto* search = reinterpret_cast<WindowSearch*>(parameter);

    wchar_t title[512]{};
    wchar_t className[256]{};
    GetWindowTextW(window, title, 512);
    GetClassNameW(window, className, 256);

    const std::wstring titleText(title);
    const std::wstring classText(className);

    int score = -1;
    if (classText == L"LWJGL") {
        score = 60;
    } else if (titleText.find(L"Minecraft") != std::wstring::npos) {
        score = 50;
    } else if (classText.find(L"LWJGL") != std::wstring::npos) {
        score = 40;
    }
    if (score < 0) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == 0) {
        return TRUE;
    }
    // The process must be a JVM: that rules out launchers and tools with similar titles.
    if (!processHasModule(pid, L"jvm.dll")) {
        return TRUE;
    }
    if (IsWindowVisible(window)) {
        score += 20;
    }
    if (score <= search->bestScore) {
        return TRUE;
    }

    search->bestScore = score;
    search->best.pid = pid;
    search->best.title = narrow(titleText);
    char exeName[MAX_PATH]{};
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        if (GetModuleBaseNameA(process, nullptr, exeName, MAX_PATH)) {
            search->best.exeName = exeName;
        }
        CloseHandle(process);
    }
    return TRUE;
}

} // namespace

namespace {

// Every visible game window owned by a JVM, one entry per process.
BOOL CALLBACK collectCallback(HWND window, LPARAM parameter) {
    auto* list = reinterpret_cast<std::vector<TargetProcess>*>(parameter);
    wchar_t title[512]{};
    wchar_t className[256]{};
    GetWindowTextW(window, title, 512);
    GetClassNameW(window, className, 256);
    const std::wstring titleText(title);
    const std::wstring classText(className);
    const bool candidate = classText.find(L"LWJGL") != std::wstring::npos ||
                           (titleText.find(L"Minecraft") != std::wstring::npos && IsWindowVisible(window));
    if (!candidate) {
        return TRUE;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == 0) {
        return TRUE;
    }
    for (const TargetProcess& known : *list) {
        if (known.pid == pid) return TRUE;
    }
    if (!processHasModule(pid, L"jvm.dll")) {
        return TRUE;
    }
    TargetProcess target;
    target.pid = pid;
    target.title = narrow(titleText);
    char exeName[MAX_PATH]{};
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        if (GetModuleBaseNameA(process, nullptr, exeName, MAX_PATH)) {
            target.exeName = exeName;
        }
        CloseHandle(process);
    }
    list->push_back(target);
    return TRUE;
}

} // namespace

std::vector<TargetProcess> findAllMinecraft() {
    std::vector<TargetProcess> list;
    EnumWindows(&collectCallback, reinterpret_cast<LPARAM>(&list));
    return list;
}

TargetProcess findMinecraft() {
    WindowSearch search;
    EnumWindows(&windowCallback, reinterpret_cast<LPARAM>(&search));
    if (search.best.valid()) {
        vp::logf("[inject] found %s (pid %lu) via window '%s'", search.best.exeName.c_str(), search.best.pid,
                 search.best.title.c_str());
        return search.best;
    }

    // Fallback: scan for a JVM process that has the game's libraries mapped.
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) {
            do {
                const std::wstring exe(entry.szExeFile);
                if (exe != L"javaw.exe" && exe != L"java.exe") {
                    continue;
                }
                if (processHasModule(entry.th32ProcessID, L"jvm.dll") &&
                    processHasModule(entry.th32ProcessID, L"lwjgl.dll")) {
                    search.best.pid = entry.th32ProcessID;
                    search.best.exeName = narrow(exe);
                    break;
                }
            } while (Process32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
    }
    return search.best;
}

InjectResult injectDll(const TargetProcess& target, const std::wstring& dllPath) {
    if (target.pid == 0) {
        return {false, "Minecraft is not running"};
    }
    if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return {false, "client DLL not found next to the injector"};
    }

    enableDebugPrivilege();

    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                     PROCESS_VM_WRITE | PROCESS_VM_READ,
                                 FALSE, target.pid);
    if (!process) {
        return {false, "OpenProcess failed - try running as administrator"};
    }

    InjectResult result{false, "unknown failure"};
    const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remoteBuffer = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteBuffer) {
        result.message = "VirtualAllocEx failed";
        CloseHandle(process);
        return result;
    }

    bool ok = false;
    if (!WriteProcessMemory(process, remoteBuffer, dllPath.c_str(), bytes, nullptr)) {
        result.message = "WriteProcessMemory failed";
    } else {
        const HMODULE localKernel = GetModuleHandleW(L"kernel32.dll");
        const auto localLoadLibrary = reinterpret_cast<uintptr_t>(GetProcAddress(localKernel, "LoadLibraryW"));
        const uintptr_t remoteKernel = remoteModuleBase(process, L"kernel32.dll");

        if (!localLoadLibrary || !remoteKernel) {
            result.message = "could not resolve remote LoadLibraryW";
        } else {
            const auto remoteLoadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
                localLoadLibrary - reinterpret_cast<uintptr_t>(localKernel) + remoteKernel);

            HANDLE thread = CreateRemoteThread(process, nullptr, 0, remoteLoadLibrary, remoteBuffer, 0, nullptr);
            if (!thread) {
                result.message = "CreateRemoteThread failed";
            } else {
                WaitForSingleObject(thread, 8000);
                DWORD exitCode = 0;
                GetExitCodeThread(thread, &exitCode);
                CloseHandle(thread);

                if (exitCode == 0) {
                    result.message = "LoadLibraryW returned NULL inside the game";
                } else if (!processHasModule(target.pid, L"vesper-client.dll")) {
                    result.message = "module did not appear in the target process";
                } else {
                    ok = true;
                    result.message = "injected";
                }
            }
        }
    }

    VirtualFreeEx(process, remoteBuffer, 0, MEM_RELEASE);
    CloseHandle(process);

    result.ok = ok;
    vp::logf("[inject] %s -> %s", ok ? "success" : "failure", result.message.c_str());
    return result;
}

std::wstring defaultDllPath() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring full(path);
    const size_t slash = full.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        full = full.substr(0, slash + 1);
    }
    return full + L"vesper-client.dll";
}

} // namespace vp
