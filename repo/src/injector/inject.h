#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace vp {

struct TargetProcess {
    DWORD pid = 0;
    std::string title;
    std::string exeName;

    bool valid() const { return pid != 0; }
};

struct InjectResult {
    bool ok = false;
    std::string message;
};

// Locates the running Minecraft JVM (works for vanilla, Fabric and most launchers).
TargetProcess findMinecraft();

// Every running Minecraft JVM with a game window, one entry per process.
std::vector<TargetProcess> findAllMinecraft();

// Classic CreateRemoteThread + LoadLibraryW injection, using the target's own
// kernel32 base so ASLR cannot break the remote call.
InjectResult injectDll(const TargetProcess& target, const std::wstring& dllPath);

// Resolves the client DLL that sits next to the injector.
std::wstring defaultDllPath();

} // namespace vp
