#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <string>
#include <vector>

#include "strata/app.h"
#include "strata/auth.h"
#include "strata/mc.h"

#include <chrono>
#include <thread>

namespace {

int g_argc = 0;
wchar_t** g_argv = nullptr;

bool hasFlag(const wchar_t* flag) {
    for (int i = 1; i < g_argc; ++i) {
        if (_wcsicmp(g_argv[i], flag) == 0) return true;
    }
    return false;
}

const wchar_t* valueFor(const wchar_t* flag) {
    for (int i = 1; i + 1 < g_argc; ++i) {
        if (_wcsicmp(g_argv[i], flag) == 0) return g_argv[i + 1];
    }
    return nullptr;
}

std::string toUtf8(const wchar_t* text) {
    if (!text) return "";
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
    return out;
}

int probe() {
    st::loadSettings();
    std::printf("mcDir: %s\n", st::settings().mcDir.c_str());
    std::printf("user: %s  memory: %d MB\n", st::settings().userName.c_str(), st::settings().memoryMb);

    const auto versions = st::listVersionIds();
    std::printf("versions (%zu):", versions.size());
    for (const auto& id : versions) std::printf(" %s", id.c_str());
    std::printf("\n");

    std::string source;
    const std::string java = st::detectJava(source);
    std::printf("java (%s): %s\n", source.c_str(), java.empty() ? "<none>" : java.c_str());

    std::printf("picked base: %s\n", st::pickBaseVersion().c_str());

    std::vector<st::Installation> list = st::strataInstallations();
    if (list.empty()) {
        std::printf("no strata installation yet\n");
        if (hasFlag(L"--create")) {
            st::Installation created;
            std::string err;
            if (st::createInstallation(st::pickBaseVersion(), created, err)) {
                std::printf("created: %s (%s)\n", created.id.c_str(), created.jarPath.c_str());
                list.push_back(created);
            } else {
                std::printf("create failed: %s\n", err.c_str());
            }
        }
    }

    for (const auto& ins : list) {
        std::printf("installation %s  display=%s  base=%s  loader=%s\n", ins.id.c_str(), ins.display.c_str(),
                    ins.base.c_str(), ins.loader.c_str());
        std::string why;
        std::printf("  healthy: %s%s\n", st::installationHealthy(ins, why) ? "yes" : "no", why.empty() ? "" : (" (" + why + ")").c_str());
        st::LaunchPlan plan;
        std::string err;
        if (!st::buildPlan(ins, plan, err)) {
            std::printf("  plan failed: %s\n", err.c_str());
            continue;
        }
        std::printf("  java: %s\n", plan.javaPath.c_str());
        std::printf("  main: %s\n", plan.mainClass.c_str());
        std::printf("  libs: %d  natives jars: %d\n", plan.libraryCount, plan.nativeJars);
        for (const auto& w : plan.warnings) std::printf("  warning: %s\n", w.c_str());
        const std::string& cmd = plan.command;
        if (hasFlag(L"--full")) {
            std::printf("  command: %s\n", cmd.c_str());
        } else {
            std::printf("  command (%zu chars): %s ...\n", cmd.size(), cmd.substr(0, 320).c_str());
        }
    }
    return 0;
}

int signInTest() {
    st::loadSettings();
    st::DeviceCode code;
    std::string err;
    if (!st::startDeviceCode(code, err)) {
        std::printf("device code failed: %s\n", err.c_str());
        return 1;
    }
    std::printf("code: %s\nurl:  %s\n", code.userCode.c_str(), code.verificationUri.c_str());
    std::fflush(stdout);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(hasFlag(L"--nowait") ? 0 : 120);
    int interval = code.interval > 0 ? code.interval : 5;
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::seconds(interval));
        std::string msToken;
        std::string pollErr;
        const st::PollResult result = st::pollDeviceCode(code, msToken, pollErr);
        if (result == st::PollResult::Success) {
            std::string finishErr;
            if (!st::finishSignIn(msToken, finishErr)) {
                std::printf("sign-in failed: %s\n", finishErr.c_str());
                return 1;
            }
            std::printf("signed in as %s (%s)\n", st::settings().userName.c_str(), st::settings().uuid.c_str());
            return 0;
        }
        if (result == st::PollResult::Pending) continue;
        if (result == st::PollResult::SlowDown) {
            interval += 5;
            continue;
        }
        std::printf("sign-in failed: %s\n", pollErr.c_str());
        return 1;
    }
    std::printf("stopped waiting (the code stays valid for %ds)\n", code.expiresIn);
    return 0;
}

int launchTest() {
    st::loadSettings();
    std::vector<st::Installation> list = st::strataInstallations();
    if (list.empty()) {
        st::Installation created;
        std::string err;
        if (!st::createInstallation(st::pickBaseVersion(), created, err)) {
            std::printf("create failed: %s\n", err.c_str());
            return 1;
        }
        list.push_back(created);
    }

    st::LaunchPlan plan;
    std::string err;
    if (!st::buildPlan(list.front(), plan, err)) {
        std::printf("plan failed: %s\n", err.c_str());
        return 1;
    }
    DWORD pid = 0;
    if (!st::spawnGame(list.front(), plan, pid, err)) {
        std::printf("spawn failed: %s\n", err.c_str());
        return 1;
    }
    std::printf("spawned pid %lu, log %s\n", pid, st::logPath().c_str());

    const int seconds = hasFlag(L"--wait") ? 20 : 45;
    for (int i = 0; i < seconds; ++i) {
        Sleep(1000);
        if (!st::gameRunning(pid)) {
            std::printf("process exited after %ds\n", i + 1);
            break;
        }
        if (i == 12) std::printf("still running at 13s (window should be up)\n");
    }
    if (st::gameRunning(pid)) {
        std::string injectErr;
        const bool injected = hasFlag(L"--no-inject") ? false : st::injectClient(pid, injectErr);
        std::printf("inject: %s\n", injected ? "ok" : injectErr.c_str());
        if (hasFlag(L"--hold")) {
            std::printf("holding pid %lu (leaving it running)\n", pid);
        } else {
            std::printf("stopping pid %lu\n", pid);
            st::stopGame(pid);
        }
    }
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    g_argv = CommandLineToArgvW(GetCommandLineW(), &g_argc);

    if (hasFlag(L"--signin")) {
        const int result = signInTest();
        LocalFree(g_argv);
        return result;
    }

    if (hasFlag(L"--launch")) {
        const int result = launchTest();
        LocalFree(g_argv);
        return result;
    }

    if (hasFlag(L"--probe")) {
        const int result = probe();
        LocalFree(g_argv);
        return result;
    }

    const int result = st::runApp(GetModuleHandleW(nullptr));
    LocalFree(g_argv);
    return result;
}
