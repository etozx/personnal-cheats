#include "mc.h"

#include "injector/inject.h"
#include "json/json.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace st {

namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string env(const char* name) {
    char buf[32767];
    DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (n == 0 || n >= sizeof(buf)) return "";
    return std::string(buf, n);
}

Settings g_settings;
std::string g_logPath;

std::string quote(const std::string& arg) {
    if (arg.empty()) return "\"\"";
    if (arg.find_first_of(" \t\"") == std::string::npos) return arg;
    std::string out = "\"";
    for (char c : arg) {
        if (c == '"') out += '\\';
        out += c;
    }
    out += '"';
    return out;
}

bool readJson(const fs::path& p, json& out, std::string& err) {
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        err = "cannot open " + p.string();
        return false;
    }
    try {
        f >> out;
    } catch (const std::exception& e) {
        err = std::string("invalid json in ") + p.string() + ": " + e.what();
        return false;
    }
    return true;
}

bool rulesAllow(const json& rules) {
    if (!rules.is_array() || rules.empty()) return true;
    bool allowed = false;
    for (const auto& rule : rules) {
        bool match = true;
        if (rule.contains("os")) {
            const auto& os = rule["os"];
            if (os.contains("name") && os["name"].get<std::string>() != "windows") match = false;
            if (os.contains("arch")) {
                const std::string arch = os["arch"].get<std::string>();
                if (arch != "x86_64" && arch != "amd64") match = false;
            }
        }
        // Demo users, custom resolution and quick-play features are not enabled.
        if (rule.contains("features") && !rule["features"].empty()) match = false;
        if (!match) continue;
        allowed = rule.value("action", "allow") == "allow";
    }
    return allowed;
}

std::string libraryPath(const json& lib) {
    if (lib.contains("downloads") && lib["downloads"].contains("artifact")) {
        const auto& art = lib["downloads"]["artifact"];
        if (art.contains("path")) return art["path"].get<std::string>();
    }
    const std::string name = lib.value("name", "");
    if (name.empty()) return "";
    std::vector<std::string> parts;
    std::stringstream ss(name);
    std::string part;
    while (std::getline(ss, part, ':')) parts.push_back(part);
    if (parts.size() < 3) return "";
    std::string group = parts[0];
    std::replace(group.begin(), group.end(), '.', '/');
    std::string classifier = parts.size() > 3 ? "-" + parts[3] : "";
    return group + "/" + parts[1] + "/" + parts[2] + "/" + parts[1] + "-" + parts[2] + classifier + ".jar";
}

json loadVersion(const fs::path& mcDir, const std::string& id, std::string& err) {
    json out;
    if (!readJson(mcDir / "versions" / id / (id + ".json"), out, err)) return json::object();
    return out;
}

json resolveMerged(const fs::path& mcDir, const std::string& id, std::string& err, int depth) {
    if (depth > 8) {
        err = "version inheritance is too deep at " + id;
        return json::object();
    }
    json child = loadVersion(mcDir, id, err);
    if (child.is_null() || child.empty()) return json::object();
    if (!child.contains("inheritsFrom")) {
        child["id"] = id;
        return child;
    }
    json merged = resolveMerged(mcDir, child["inheritsFrom"].get<std::string>(), err, depth + 1);
    if (merged.is_null() || merged.empty()) return json::object();

    for (auto it = child.begin(); it != child.end(); ++it) {
        const std::string& key = it.key();
        if (key == "libraries" || key == "arguments" || key == "inheritsFrom" || key == "id") continue;
        merged[key] = it.value();
    }
    if (!merged.contains("arguments")) merged["arguments"] = json::object();
    if (child.contains("arguments")) {
        for (auto it = child["arguments"].begin(); it != child["arguments"].end(); ++it) {
            if (!merged["arguments"].contains(it.key())) merged["arguments"][it.key()] = json::array();
            for (const auto& v : it.value()) merged["arguments"][it.key()].push_back(v);
        }
    }
    if (!merged.contains("libraries")) merged["libraries"] = json::array();
    if (child.contains("libraries")) {
        for (const auto& lib : child["libraries"]) merged["libraries"].push_back(lib);
    }
    merged["id"] = id;
    return merged;
}

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

fs::path versionJar(const fs::path& mcDir, const std::string& id) {
    return mcDir / "versions" / id / (id + ".jar");
}

bool extractJar(const fs::path& jar, const fs::path& dest) {
    std::wstring cmd = L"C:\\Windows\\System32\\tar.exe -xf \"" + jar.wstring() + L"\" -C \"" + dest.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmd;
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

bool makeJunction(const fs::path& link, const fs::path& target) {
    wchar_t systemDir[MAX_PATH]{};
    GetSystemDirectoryW(systemDir, MAX_PATH);
    std::wstring cmd = std::wstring(systemDir) + L"\\cmd.exe /c mklink /J \"" + link.wstring() + L"\" \"" +
                       target.wstring() + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 15000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::error_code ec;
    return fs::exists(link, ec);
}

// Each installation gets its own mods/ and config/, while worlds and packs stay
// shared with the real .minecraft through directory junctions.
void ensureGameDir(const std::string& dir) {
    std::error_code ec;
    const fs::path root(dir);
    fs::create_directories(root / "mods", ec);
    fs::create_directories(root / "config", ec);

    const fs::path shared(g_settings.mcDir);
    for (const char* name : {"saves", "resourcepacks", "shaderpacks", "screenshots"}) {
        const fs::path link = root / name;
        const fs::path target = shared / name;
        if (fs::exists(link, ec) || !fs::exists(target, ec)) continue;
        makeJunction(link, target);
    }
    for (const char* file : {"options.txt", "servers.dat"}) {
        const fs::path target = shared / file;
        const fs::path copy = root / file;
        if (!fs::exists(copy, ec) && fs::exists(target, ec)) {
            fs::copy_file(target, copy, fs::copy_options::skip_existing, ec);
        }
    }
}

void splitVersionName(const std::string& base, std::string& mcVersion, std::string& loader) {
    mcVersion = base;
    loader.clear();
    const std::string fabric = "fabric-loader-";
    const size_t pos = base.find(fabric);
    if (pos == std::string::npos) return;
    std::string rest = base.substr(pos + fabric.size());
    const size_t dash = rest.find('-');
    if (dash == std::string::npos) return;
    loader = "Fabric " + rest.substr(0, dash);
    mcVersion = rest.substr(dash + 1);
}

} // namespace

Settings& settings() { return g_settings; }

std::string appDataDir() {
    std::string roaming = env("APPDATA");
    if (roaming.empty()) roaming = ".";
    return roaming + "\\Strata";
}

std::string defaultMcDir() {
    std::string roaming = env("APPDATA");
    if (roaming.empty()) roaming = ".";
    return roaming + "\\.minecraft";
}

std::string logPath() {
    if (g_logPath.empty()) g_logPath = appDataDir() + "\\game.log";
    return g_logPath;
}

void loadSettings() {
    g_settings.mcDir = defaultMcDir();
    g_settings.userName = "Player";
    g_settings.uuid.clear();
    g_settings.javaPath.clear();
    g_settings.memoryMb = 4096;
    g_settings.injectClient = true;

    json doc;
    std::string err;
    if (!readJson(fs::path(appDataDir()) / "settings.json", doc, err) || !doc.is_object()) return;
    g_settings.mcDir = doc.value("mcDir", g_settings.mcDir);
    g_settings.userName = doc.value("userName", g_settings.userName);
    g_settings.uuid = doc.value("uuid", std::string());
    g_settings.javaPath = doc.value("javaPath", g_settings.javaPath);
    g_settings.memoryMb = doc.value("memoryMb", g_settings.memoryMb);
    g_settings.injectClient = doc.value("injectClient", g_settings.injectClient);
    g_settings.accessToken = doc.value("accessToken", std::string());
    g_settings.sessionKind = doc.value("sessionKind", std::string("offline"));
    g_settings.tokenExpiry = doc.value("tokenExpiry", 0LL);
    g_settings.clientId = doc.value("clientId", std::string());
    if (g_settings.memoryMb < 512) g_settings.memoryMb = 512;
    if (g_settings.memoryMb > 65536) g_settings.memoryMb = 65536;

    if (g_settings.userName.empty() || g_settings.userName == "Player" || g_settings.uuid.empty()) {
        std::string name, uuid;
        if (detectAccount(name, uuid)) {
            g_settings.userName = name;
            g_settings.uuid = uuid;
            saveSettings();
        }
    }
}

void saveSettings() {
    std::error_code ec;
    fs::create_directories(appDataDir(), ec);
    json doc;
    doc["mcDir"] = g_settings.mcDir;
    doc["userName"] = g_settings.userName;
    doc["uuid"] = g_settings.uuid;
    doc["javaPath"] = g_settings.javaPath;
    doc["memoryMb"] = g_settings.memoryMb;
    doc["injectClient"] = g_settings.injectClient;
    doc["accessToken"] = g_settings.accessToken;
    doc["sessionKind"] = g_settings.sessionKind;
    doc["tokenExpiry"] = g_settings.tokenExpiry;
    doc["clientId"] = g_settings.clientId;
    std::ofstream f(fs::path(appDataDir()) / "settings.json", std::ios::binary);
    if (f) f << doc.dump(2);
}

std::vector<std::string> listVersionIds() {
    std::vector<std::string> ids;
    std::error_code ec;
    const fs::path root = fs::path(g_settings.mcDir) / "versions";
    if (!fs::exists(root, ec)) return ids;
    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (!entry.is_directory()) continue;
        const std::string id = entry.path().filename().string();
        if (fs::exists(entry.path() / (id + ".json"))) ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::string pickBaseVersion() {
    std::string best;
    for (const auto& id : listVersionIds()) {
        if (id.rfind("strata-", 0) == 0) continue;
        const bool fabric = id.find("fabric-loader-") != std::string::npos;
        const bool hasJar = fs::exists(versionJar(g_settings.mcDir, id));
        if (fabric && hasJar) return id;
        if (hasJar && best.empty()) best = id;
    }
    return best;
}

bool createInstallation(const std::string& base, Installation& out, std::string& err) {
    std::string mcVersion, loader;
    splitVersionName(base, mcVersion, loader);
    if (mcVersion == base && !fs::exists(versionJar(g_settings.mcDir, base))) {
        err = "base version " + base + " has no client jar";
        return false;
    }

    const std::string id = "strata-" + mcVersion;
    const fs::path dir = fs::path(g_settings.mcDir) / "versions" / id;
    std::error_code ec;
    fs::create_directories(dir, ec);

    const fs::path baseJar = versionJar(g_settings.mcDir, base);
    const fs::path targetJar = dir / (id + ".jar");
    if (fs::exists(baseJar)) {
        fs::copy_file(baseJar, targetJar, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            err = "could not copy the client jar: " + ec.message();
            return false;
        }
    }

    json profile;
    profile["id"] = id;
    profile["inheritsFrom"] = base;
    profile["type"] = "release";
    profile["strata"] = {{"version", 1}, {"base", base}, {"client", "vesper"}};
    std::ofstream f(dir / (id + ".json"), std::ios::binary);
    if (!f) {
        err = "could not write the version profile";
        return false;
    }
    f << profile.dump(2);

    out.id = id;
    out.display = "Strata " + mcVersion;
    out.mcVersion = mcVersion;
    out.loader = loader;
    out.base = base;
    out.jarPath = targetJar.string();
    return true;
}

std::vector<Installation> strataInstallations() {
    std::vector<Installation> list;
    for (const auto& id : listVersionIds()) {
        if (id.rfind("strata-", 0) != 0) continue;
        json doc;
        std::string err;
        if (!readJson(fs::path(g_settings.mcDir) / "versions" / id / (id + ".json"), doc, err)) continue;
        Installation ins;
        ins.id = id;
        ins.base = doc.value("inheritsFrom", "");
        splitVersionName(ins.base.empty() ? id : ins.base, ins.mcVersion, ins.loader);
        ins.display = "Strata " + ins.mcVersion;
        ins.jarPath = (fs::path(g_settings.mcDir) / "versions" / id / (id + ".jar")).string();
        list.push_back(ins);
    }
    return list;
}

bool removeInstallation(const Installation& ins, std::string& err) {
    std::error_code ec;
    fs::remove_all(fs::path(g_settings.mcDir) / "versions" / ins.id, ec);
    if (ec) {
        err = "could not remove " + ins.id + ": " + ec.message();
        return false;
    }
    return true;
}

bool installationHealthy(const Installation& ins, std::string& why) {
    if (!fs::exists(fs::path(g_settings.mcDir) / "versions" / ins.id / (ins.id + ".json"))) {
        why = "version profile missing";
        return false;
    }
    if (!ins.base.empty() && !fs::exists(fs::path(g_settings.mcDir) / "versions" / ins.base / (ins.base + ".json"))) {
        why = "base version " + ins.base + " is missing";
        return false;
    }
    if (!fs::exists(ins.jarPath)) {
        why = "client jar missing from the profile folder";
        return false;
    }
    why.clear();
    return true;
}

bool detectAccount(std::string& name, std::string& uuid) {
    const fs::path mc = g_settings.mcDir.empty() ? fs::path(defaultMcDir()) : fs::path(g_settings.mcDir);
    const char* files[] = {"launcher_accounts_microsoft_store.json", "launcher_accounts.json"};
    for (const char* file : files) {
        json doc;
        std::string err;
        if (!readJson(mc / file, doc, err) || !doc.contains("accounts")) continue;
        std::string selected;
        if (doc.contains("activeAccountLocalId")) selected = doc["activeAccountLocalId"].get<std::string>();
        else if (doc.contains("selectedAccount")) selected = doc["selectedAccount"].get<std::string>();

        const auto& accounts = doc["accounts"];
        if (!accounts.is_object()) continue;
        std::vector<std::string> order;
        if (!selected.empty() && accounts.contains(selected)) order.push_back(selected);
        for (auto it = accounts.begin(); it != accounts.end(); ++it) order.push_back(it.key());

        for (const auto& key : order) {
            const auto& acc = accounts[key];
            if (!acc.contains("minecraftProfile")) continue;
            const auto& prof = acc["minecraftProfile"];
            if (!prof.contains("name") || !prof.contains("id")) continue;
            name = prof["name"].get<std::string>();
            uuid = prof["id"].get<std::string>();
            if (!name.empty() && !uuid.empty()) return true;
        }
    }
    return false;
}

std::string gameDirFor(const Installation& ins) {
    return (fs::path(g_settings.mcDir) / "strata" / ins.id).string();
}

std::string detectJava(std::string& source) {
    source = "settings";
    if (!g_settings.javaPath.empty() && fs::exists(widen(g_settings.javaPath))) return g_settings.javaPath;

    std::vector<std::string> candidates;
    std::error_code ec;

    // A runtime Strata downloaded itself wins: it matches the version's target.
    const fs::path strataJre = fs::path(appDataDir()) / "jre";
    if (fs::exists(strataJre, ec)) {
        for (const auto& entry : fs::directory_iterator(strataJre, ec)) {
            const fs::path exe = entry.path() / "bin" / "javaw.exe";
            if (fs::exists(exe)) candidates.push_back(exe.string());
        }
    }

    const fs::path jreRoot = fs::path(g_settings.mcDir) / "jre";
    if (fs::exists(jreRoot, ec)) {
        for (const auto& entry : fs::directory_iterator(jreRoot, ec)) {
            const fs::path exe = entry.path() / "bin" / "javaw.exe";
            if (fs::exists(exe)) candidates.push_back(exe.string());
        }
    }
    const fs::path runtimeRoot = fs::path(g_settings.mcDir) / "runtime";
    if (fs::exists(runtimeRoot, ec)) {
        for (const auto& entry : fs::recursive_directory_iterator(runtimeRoot, fs::directory_options::skip_permission_denied, ec)) {
            if (entry.path().filename() == "javaw.exe") candidates.push_back(entry.path().string());
            if (candidates.size() > 24) break;
        }
    }
    const std::string javaHome = env("JAVA_HOME");
    if (!javaHome.empty() && fs::exists(fs::path(javaHome) / "bin" / "javaw.exe"))
        candidates.push_back((fs::path(javaHome) / "bin" / "javaw.exe").string());

    wchar_t pathBuf[MAX_PATH];
    if (SearchPathW(nullptr, L"javaw.exe", nullptr, MAX_PATH, pathBuf, nullptr)) candidates.push_back(narrow(pathBuf));

    if (!candidates.empty()) {
        source = "auto";
        // Prefer a runtime folder that looks like a modern JDK path.
        for (const auto& c : candidates) {
            if (c.find("jre2") != std::string::npos || c.find("21") != std::string::npos || c.find("25") != std::string::npos) return c;
        }
        return candidates.front();
    }
    source.clear();
    return "";
}

bool ensureRuntime(std::string& err) {
    std::error_code ec;
    const fs::path root = fs::path(appDataDir()) / "jre";
    if (fs::exists(root, ec)) {
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (fs::exists(entry.path() / "bin" / "javaw.exe", ec)) return true;
        }
    }
    fs::create_directories(root, ec);

    wchar_t tempDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDir);
    const std::wstring zip = std::wstring(tempDir) + L"strata-jre21.zip";
    const std::string url =
        "https://api.adoptium.net/v3/binary/latest/21/ga/windows/x64/jre/hotspot/normal/eclipse";

    std::wstring curl = L"C:\\Windows\\System32\\curl.exe -fsSL -o \"" + zip + L"\" \"" +
                        std::wstring(url.begin(), url.end()) + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, curl.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        err = "could not start the runtime download";
        return false;
    }
    WaitForSingleObject(pi.hProcess, 10 * 60 * 1000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) {
        err = "could not download the Java 21 runtime (network or proxy)";
        return false;
    }

    std::wstring untar = L"C:\\Windows\\System32\\tar.exe -xf \"" + zip + L"\" -C \"" + root.wstring() + L"\"";
    PROCESS_INFORMATION pi2{};
    if (!CreateProcessW(nullptr, untar.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi2)) {
        err = "could not extract the runtime";
        return false;
    }
    WaitForSingleObject(pi2.hProcess, 5 * 60 * 1000);
    GetExitCodeProcess(pi2.hProcess, &code);
    CloseHandle(pi2.hProcess);
    CloseHandle(pi2.hThread);

    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (fs::exists(entry.path() / "bin" / "javaw.exe", ec)) return true;
    }
    err = "the runtime download did not produce a java.exe";
    return false;
}

bool buildPlan(const Installation& ins, LaunchPlan& plan, std::string& err) {
    plan = LaunchPlan{};
    const fs::path mcDir = g_settings.mcDir;

    std::string mergeErr;
    json merged = resolveMerged(mcDir, ins.id, mergeErr, 0);
    if (merged.is_null() || merged.empty()) {
        err = mergeErr.empty() ? ("could not read version profile " + ins.id) : mergeErr;
        return false;
    }

    plan.mainClass = merged.value("mainClass", "");
    if (plan.mainClass.empty()) {
        err = "version profile has no main class";
        return false;
    }

    const std::string assetIndex = merged.contains("assetIndex") ? merged["assetIndex"].value("id", "") : "";
    if (assetIndex.empty()) plan.warnings.push_back("no asset index in the profile; the game may start without sound or language files");

    std::string javaSource;
    plan.javaPath = detectJava(javaSource);
    if (plan.javaPath.empty()) {
        err = "No Java runtime found. Strata can download Java 21 for you.";
        return false;
    }

    const fs::path nativesDir = fs::path(appDataDir()) / "natives";
    std::error_code ec;
    fs::remove_all(nativesDir, ec);
    fs::create_directories(nativesDir, ec);

    std::vector<std::string> classpath;
    std::vector<std::string> missing;
    if (merged.contains("libraries")) {
        for (const auto& lib : merged["libraries"]) {
            if (lib.contains("rules") && !rulesAllow(lib["rules"])) continue;
            const std::string rel = libraryPath(lib);
            if (rel.empty()) continue;
            const fs::path abs = mcDir / "libraries" / rel;
            const std::string name = lib.value("name", "");
            if (name.find(":natives-") != std::string::npos) {
                if (!fs::exists(abs)) {
                    missing.push_back(name);
                    continue;
                }
                if (extractJar(abs, nativesDir)) ++plan.nativeJars;
                continue;
            }
            if (!fs::exists(abs)) {
                missing.push_back(name);
                continue;
            }
            classpath.push_back(abs.string());
        }
    }

    const fs::path ownJar = versionJar(mcDir, ins.id);
    if (fs::exists(ownJar)) classpath.push_back(ownJar.string());
    plan.libraryCount = static_cast<int>(classpath.size());

    if (!missing.empty()) {
        err = "Missing game files (" + missing.front() + "). Run the official launcher once for " +
              (ins.base.empty() ? ins.id : ins.base) + " to repair the install.";
        return false;
    }
    if (classpath.empty()) {
        err = "No libraries found for this version.";
        return false;
    }

    std::string cp;
    for (size_t i = 0; i < classpath.size(); ++i) {
        if (i) cp += ';';
        cp += classpath[i];
    }

    const int memory = ins.memoryMb > 0 ? ins.memoryMb : g_settings.memoryMb;

    std::unordered_map<std::string, std::string> vars;
    vars["natives_directory"] = nativesDir.string();
    vars["classpath"] = cp;
    vars["launcher_name"] = "strata";
    vars["launcher_version"] = "1.0";
    vars["auth_player_name"] = g_settings.userName.empty() ? "Player" : g_settings.userName;
    vars["version_name"] = ins.id;
    const std::string gameDir = gameDirFor(ins);
    ensureGameDir(gameDir);
    vars["game_directory"] = gameDir;
    vars["assets_root"] = (mcDir / "assets").string();
    vars["assets_index_name"] = assetIndex;
    vars["auth_uuid"] = g_settings.uuid.empty() ? "00000000000000000000000000000000" : g_settings.uuid;
    // A real Minecraft session token is what makes online servers work;
    // without one the game still runs, but as an offline session.
    const bool signedIn = !g_settings.accessToken.empty() && g_settings.sessionKind == "microsoft";
    vars["auth_access_token"] = signedIn ? g_settings.accessToken : "0";
    vars["clientid"] = "";
    vars["auth_xuid"] = "";
    vars["version_type"] = "release";
    vars["resolution_width"] = "1280";
    vars["resolution_height"] = "800";

    auto substitute = [&](std::string s) {
        for (const auto& [key, value] : vars) s = replaceAll(s, "${" + key + "}", value);
        return s;
    };

    std::vector<std::string> args;
    args.push_back(plan.javaPath);
    args.push_back("-Xmx" + std::to_string(memory) + "M");
    args.push_back("-Xms" + std::to_string(memory / 2) + "M");

    auto addArguments = [&](const json& node, std::vector<std::string>& out) {
        if (!node.is_array()) return;
        for (const auto& item : node) {
            if (item.is_string()) {
                out.push_back(substitute(item.get<std::string>()));
            } else if (item.is_object()) {
                if (item.contains("rules") && !rulesAllow(item["rules"])) continue;
                const auto& value = item["value"];
                if (value.is_string()) out.push_back(substitute(value.get<std::string>()));
                else if (value.is_array())
                    for (const auto& v : value) out.push_back(substitute(v.get<std::string>()));
            }
        }
    };

    if (merged.contains("arguments") && merged["arguments"].contains("jvm")) addArguments(merged["arguments"]["jvm"], args);
    if (merged.contains("minecraftArguments")) {
        // Pre-1.13 style single string.
        std::stringstream ss(merged["minecraftArguments"].get<std::string>());
        std::string token;
        while (ss >> token) args.push_back(substitute(token));
    }
    args.push_back(plan.mainClass);
    if (merged.contains("arguments") && merged["arguments"].contains("game")) addArguments(merged["arguments"]["game"], args);

    std::string command;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) command += ' ';
        command += quote(args[i]);
    }

    plan.command = command;
    return true;
}

bool spawnGame(const Installation& ins, LaunchPlan& plan, DWORD& pid, std::string& err) {
    std::error_code ec;
    fs::create_directories(appDataDir(), ec);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE log = CreateFileW(widen(logPath()).c_str(), GENERIC_WRITE | GENERIC_READ, FILE_SHARE_READ, &sa,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE) {
        err = "could not open the game log";
        return false;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    // The game window must be visible: javaw creates it from this STARTUPINFO.
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNORMAL;
    si.hStdOutput = log;
    si.hStdError = log;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    std::wstring cmd = widen(plan.command);
    std::wstring cwd = widen(g_settings.mcDir);
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr,
                                   cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(log);
    if (!ok) {
        err = "could not start java (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    pid = pi.dwProcessId;
    return true;
}

bool injectClient(DWORD pid, std::string& err) {
    const std::wstring dll = vp::defaultDllPath();
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "client dll not found next to strata.exe (build vesper-client first)";
        return false;
    }
    vp::TargetProcess target;
    target.pid = pid;
    target.exeName = "javaw.exe";
    const vp::InjectResult res = vp::injectDll(target, dll);
    if (!res.ok) {
        err = res.message;
        return false;
    }
    return true;
}

namespace {
struct WindowProbe {
    DWORD pid;
    bool found;
};

BOOL CALLBACK probeGameWindow(HWND window, LPARAM param) {
    auto* probe = reinterpret_cast<WindowProbe*>(param);
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner != probe->pid || !IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return TRUE;
    wchar_t cls[64]{};
    GetClassNameW(window, cls, 64);
    // GLFW names its window class "GLFW30"; the title check covers other backends.
    wchar_t title[128]{};
    GetWindowTextW(window, title, 128);
    if (wcsstr(cls, L"GLFW") || wcsstr(title, L"Minecraft")) {
        probe->found = true;
        return FALSE;
    }
    return TRUE;
}
} // namespace

bool gameWindowReady(DWORD pid) {
    if (pid == 0) return false;
    WindowProbe probe{pid, false};
    EnumWindows(&probeGameWindow, reinterpret_cast<LPARAM>(&probe));
    return probe.found;
}

bool gameRunning(DWORD pid) {
    if (pid == 0) return false;
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    const DWORD state = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return state == WAIT_TIMEOUT;
}

void stopGame(DWORD pid) {
    if (pid == 0) return;
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!h) return;
    TerminateProcess(h, 0);
    CloseHandle(h);
}

} // namespace st
