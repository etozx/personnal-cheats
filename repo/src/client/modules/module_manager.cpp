#include "client/modules/module.h"

#include "shared/log.h"

#include <windows.h>

#include <algorithm>
#include <cctype>

namespace vp::client {
namespace {

std::string lower(const std::string& value) {
    std::string out = value;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// "Play.Example.net:25565" -> "play.example.net"; "[::1]:25565" -> "::1".
std::string hostOf(const std::string& address) {
    std::string host = lower(address);
    const size_t start = host.find_first_not_of(" \t");
    const size_t end = host.find_last_not_of(" \t");
    host = start == std::string::npos ? std::string() : host.substr(start, end - start + 1);
    if (!host.empty() && host.front() == '[') {
        const size_t close = host.find(']');
        return close == std::string::npos ? host.substr(1) : host.substr(1, close - 1);
    }
    const size_t colon = host.find(':');
    if (colon != std::string::npos && host.find(':', colon + 1) == std::string::npos) {
        host = host.substr(0, colon);  // one colon = host:port; more = bare IPv6
    }
    while (!host.empty() && host.back() == '.') host.pop_back();
    return host;
}

} // namespace

const char* categoryName(Category category) {
    switch (category) {
    case Category::Combat: return "Combat";
    case Category::Movement: return "Movement";
    case Category::Render: return "Render";
    case Category::Player: return "Player";
    case Category::World: return "World";
    case Category::Client: return "Client";
    }
    return "?";
}

Module::Module(const char* name, const char* description, Category category, bool* enabled, int defaultKey)
    : name_(name), description_(description), category_(category), enabled_(enabled), key_(defaultKey) {}

ModuleManager& ModuleManager::instance() {
    static ModuleManager manager;
    return manager;
}

void ModuleManager::adopt(std::unique_ptr<Module> module) {
    const std::string key = lower(module->name());
    if (find(key)) {
        vp::logf("[modules] duplicate module %s ignored", module->name());
        return;
    }
    auto pending = pendingBinds_.find(key);
    if (pending != pendingBinds_.end()) {
        module->setKey(pending->second);
        pendingBinds_.erase(pending);
    }
    modules_.push_back(module.get());
    owned_.push_back(std::move(module));
}

std::vector<Module*> ModuleManager::inCategory(Category category) const {
    std::vector<Module*> result;
    for (Module* module : modules_) {
        if (module->category() == category) result.push_back(module);
    }
    return result;
}

Module* ModuleManager::find(const std::string& name) const {
    const std::string key = lower(name);
    for (Module* module : modules_) {
        if (lower(module->name()) == key) return module;
    }
    return nullptr;
}

bool ModuleManager::serverAllowed() const {
    if (!context_.known) return false;
    if (context_.singlePlayer) return true;
    const std::string host = hostOf(context_.address);
    if (host == "localhost" || host == "127.0.0.1" || host == "::1") return true;
    for (const std::string& allowed : allowlist_) {
        if (allowed == host) return true;
    }
    return false;
}

// Unlocked: every module runs on every world. singlePlayerOnly() is a hint for
// the UI only; the allowlist no longer gates anything.
bool ModuleManager::permitted(const Module&) const {
    return true;
}

std::string ModuleManager::lockReason() const {
    return "";
}

void ModuleManager::setAllowlist(const std::string& csv) {
    allowlistText_ = csv;
    allowlist_.clear();
    std::string item;
    for (size_t i = 0; i <= csv.size(); ++i) {
        if (i == csv.size() || csv[i] == ',') {
            const std::string host = hostOf(item);
            if (!host.empty()) allowlist_.push_back(host);
            item.clear();
        } else {
            item += csv[i];
        }
    }
}

// Reports on/off changes, whatever caused them (GUI, keybind, config, or the
// server lock), through onEnable/onDisable.
void ModuleManager::syncStates(JNIEnv* env) {
    for (Module* module : modules_) {
        const bool now = active(*module);
        if (now == module->lastSeen_) continue;
        module->lastSeen_ = now;
        vp::logf("[modules] %s %s", module->name(), now ? "enabled" : "disabled");
        if (now) {
            module->onEnable(env);
        } else {
            module->onDisable(env);
        }
    }
}

// ---------------------------------------------------------------- dispatch
void ModuleManager::onTick(JNIEnv* env, bool inWorld, bool acceptKeys) {
    if (acceptKeys) {
        for (int vk : keyQueue_) {
            for (Module* module : modules_) {
                if (module->toggleable() && module->key() == vk) module->toggle();
            }
        }
    }
    keyQueue_.clear();

    syncStates(env);
    if (!inWorld) return;
    for (Module* module : modules_) {
        if (active(*module)) module->onTick(env);
    }
}

void ModuleManager::onFrame(JNIEnv* env, bool inWorld) {
    syncStates(env);
    if (!inWorld) return;
    for (Module* module : modules_) {
        if (active(*module)) module->onFrame(env);
    }
}

void ModuleManager::onRender3D(ImDrawList* drawList, ImVec2 display, bool inWorld) {
    if (!inWorld) return;
    for (Module* module : modules_) {
        if (active(*module)) module->onRender3D(drawList, display);
    }
}

// -------------------------------------------------------------------- keys
void ModuleManager::queueKey(int vk) {
    if (keyQueue_.size() < 16) keyQueue_.push_back(vk);
}

bool ModuleManager::captureKey(int vk) {
    if (!listening_) return false;
    const bool clear = vk == VK_ESCAPE || vk == VK_BACK || vk == VK_DELETE;
    listening_->setKey(clear ? 0 : vk);
    listening_ = nullptr;
    return true;
}

std::string ModuleManager::keyName(int vk) {
    if (vk == 0) return "none";
    char name[64] = {};
    LONG scan = static_cast<LONG>(MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC)) << 16;
    switch (vk) {  // extended keys need the extended bit for a readable name
    case VK_INSERT: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_RCONTROL: case VK_RMENU:
        scan |= 1 << 24;
        break;
    default:
        break;
    }
    if (GetKeyNameTextA(scan, name, sizeof(name)) > 0) return name;
    char fallback[16];
    snprintf(fallback, sizeof(fallback), "key %d", vk);
    return fallback;
}

// ------------------------------------------------------------------ config
void ModuleManager::setBind(const std::string& name, int vk) {
    if (Module* module = find(name)) {
        module->setKey(vk);
    } else {
        pendingBinds_[lower(name)] = vk;
    }
}

void ModuleManager::writeBinds(FILE* file) const {
    fprintf(file, "lock.allow=%s\n", allowlistText_.c_str());
    for (const Module* module : modules_) {
        if (module->toggleable()) fprintf(file, "bind.%s=%d\n", module->name(), module->key());
    }
    for (const auto& [name, vk] : pendingBinds_) {  // binds of modules not registered this session
        fprintf(file, "bind.%s=%d\n", name.c_str(), vk);
    }
}

} // namespace vp::client

