#include "shared/log.h"

#include <windows.h>
#include <shlobj.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace vp {
namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
std::string g_path;

std::string logDirectory() {
    char buffer[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buffer))) {
        return std::string(buffer) + "\\Vesper";
    }
    return ".";
}

} // namespace

void logOpen(const char* fileName) {
    std::lock_guard lock(g_mutex);
    if (g_file) {
        return;
    }
    const std::string dir = logDirectory();
    CreateDirectoryA(dir.c_str(), nullptr);
    const std::string parent = logDirectory() + "\\..";
    (void)parent;
    CreateDirectoryA((dir).c_str(), nullptr);
    g_path = dir + "\\" + (fileName ? fileName : "vesper") + ".log";
    fopen_s(&g_file, g_path.c_str(), "w");
}

void logClose() {
    std::lock_guard lock(g_mutex);
    if (g_file) {
        fclose(g_file);
        g_file = nullptr;
    }
}

void logf(const char* fmt, ...) {
    char line[2048];

    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);

    SYSTEMTIME st;
    GetLocalTime(&st);

    char stamped[2304];
    snprintf(stamped, sizeof(stamped), "[%02u:%02u:%02u.%03u] %s\n", st.wHour, st.wMinute, st.wSecond,
             st.wMilliseconds, line);

    std::lock_guard lock(g_mutex);
    if (g_file) {
        fputs(stamped, g_file);
        fflush(g_file);
    }
    OutputDebugStringA(stamped);
}

} // namespace vp
