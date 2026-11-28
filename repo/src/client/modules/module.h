#pragma once

// Module system: one base class per feature, one registry (ModuleManager) that
// owns them and fans game events out to the enabled ones.
//
// Why this scales: a module never installs hooks, talks to the menu or knows
// about other modules. The client wires each game event to exactly one
// ModuleManager dispatcher (onTick / onFrame / onRender3D), the manager loops
// over enabled modules, and the click GUI builds its columns from the registry.
// Adding a feature is one Module subclass plus one add<>() line in
// features::registerModules(): no new hook, menu code or config plumbing.
//
// Server lock (retired): modules now run on every world. The context is kept
// allowlist (localhost / 127.0.0.1 / ::1 always count). Anywhere else every
// module is held off, whatever its saved state. Modules that override
// for display, and singlePlayerOnly() is a hint that a module is fragile on servers.

#include <jni.h>

#include <cstdio>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "imgui.h"

namespace vp::client {

enum class Category { Combat, Movement, Render, Player, World, Client };
inline constexpr int kCategoryCount = 6;
const char* categoryName(Category category);

class ModuleManager;

class Module {
public:
    // `enabled` points at the Settings field that persists the on/off state;
    // nullptr makes a settings-only entry that cannot be toggled.
    Module(const char* name, const char* description, Category category, bool* enabled, int defaultKey = 0);
    virtual ~Module() = default;

    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;

    // ----------------------------------------------------------- lifecycle
    // All hooks run on the game's client thread. Ticks and frames only reach
    // a module while it is enabled and a world is loaded.

    // Fired on the first tick or frame after the state changed, whether the
    // change came from the GUI, a keybind or the config file.
    virtual void onEnable(JNIEnv* env) { (void)env; }
    virtual void onDisable(JNIEnv* env) { (void)env; }

    // Start of each game tick (JVMTI breakpoint on MinecraftClient.tick, or the
    // once-per-tick render fallback). The only place a module may act.
    virtual void onTick(JNIEnv* env) { (void)env; }

    // Every rendered frame, before the overlay projection is computed. For
    // camera work and per-frame bookkeeping, not for game actions.
    virtual void onFrame(JNIEnv* env) { (void)env; }

    // Overlay drawing in screen space, using features::worldToScreen.
    virtual void onRender3D(ImDrawList* drawList, ImVec2 display) {
        (void)drawList;
        (void)display;
    }

    // Body of the module's settings panel in the click GUI.
    virtual void drawSettings() {}
    virtual bool hasSettings() const { return false; }

    // Hint only: fragile on remote servers, but nothing gates it any more.
    virtual bool singlePlayerOnly() const { return false; }

    // False hides the "Bind:" row: the module is meant to stay on, no hotkey.
    virtual bool bindable() const { return true; }

    // --------------------------------------------------------------- state
    const char* name() const { return name_; }
    const char* description() const { return description_; }
    Category category() const { return category_; }

    bool toggleable() const { return enabled_ != nullptr; }
    bool enabled() const { return enabled_ && *enabled_; }
    void setEnabled(bool value) {
        if (enabled_) *enabled_ = value;
    }
    void toggle() { setEnabled(!enabled()); }

    int key() const { return key_; }  // Windows virtual-key code, 0 = unbound
    void setKey(int vk) { key_ = vk; }

private:
    friend class ModuleManager;

    const char* name_;
    const char* description_;
    Category category_;
    bool* enabled_;
    int key_;
    bool lastSeen_ = false;  // enabled state the lifecycle hooks last reported
};

// Where the player is, refreshed by the client every tick.
struct ServerContext {
    bool known = false;         // false = could not be determined; treated as a public server
    bool singlePlayer = false;  // own world on the integrated server (also when opened to LAN)
    std::string address;        // server address as typed in the server list, "" in single player
};

class ModuleManager {
public:
    static ModuleManager& instance();

    // ------------------------------------------------------- registration
    template <typename T, typename... Args>
    T& add(Args&&... args) {
        static_assert(std::is_base_of_v<Module, T>, "modules derive from Module");
        auto module = std::make_unique<T>(std::forward<Args>(args)...);
        T& ref = *module;
        adopt(std::move(module));
        return ref;
    }
    bool empty() const { return modules_.empty(); }

    // ------------------------------------------------------------ lookups
    const std::vector<Module*>& all() const { return modules_; }
    std::vector<Module*> inCategory(Category category) const;
    Module* find(const std::string& name) const;  // case-insensitive

    template <typename T>
    T* get() const {
        for (Module* module : modules_) {
            if (auto* typed = dynamic_cast<T*>(module)) return typed;
        }
        return nullptr;
    }

    // --------------------------------------------------------- server lock
    void setServerContext(const ServerContext& context) { context_ = context; }
    const ServerContext& serverContext() const { return context_; }
    // Whether this module may run here. Fails closed when the server is unknown.
    bool permitted(const Module& module) const;
    // Enabled and permitted: the state the hooks see.
    bool active(const Module& module) const { return module.enabled() && permitted(module); }
    // Why modules are held off right now, or "" when they are not.
    std::string lockReason() const;

    // Comma-separated hosts, e.g. "test.myserver.net, 192.168.1.20". Ports are ignored.
    void setAllowlist(const std::string& csv);
    const std::string& allowlist() const { return allowlistText_; }

    // ---------------------------------------------------------- dispatch
    // `acceptKeys` is false while a game screen (chat, inventory...) is open,
    // so typing never toggles modules.
    void onTick(JNIEnv* env, bool inWorld, bool acceptKeys);
    void onFrame(JNIEnv* env, bool inWorld);
    void onRender3D(ImDrawList* drawList, ImVec2 display, bool inWorld);

    // --------------------------------------------------------------- keys
    // From the window procedure (same thread as the game). Queued keys are
    // applied at the next tick start, like every other action.
    void queueKey(int vk);
    // While the menu is open: if a module is waiting for a bind, take the key.
    // Escape, Backspace and Delete clear the bind. Returns true if consumed.
    bool captureKey(int vk);
    void beginListening(Module* module) { listening_ = module; }
    const Module* listening() const { return listening_; }
    static std::string keyName(int vk);

    // ------------------------------------------------------------- config
    // "bind.<Module>=<vk>" lines; binds read before registration are kept and
    // applied when the module is added. Also writes the "lock.allow=" line.
    void setBind(const std::string& name, int vk);
    void writeBinds(FILE* file) const;

private:
    void adopt(std::unique_ptr<Module> module);
    void syncStates(JNIEnv* env);

    std::vector<std::unique_ptr<Module>> owned_;
    std::vector<Module*> modules_;
    std::vector<int> keyQueue_;
    std::unordered_map<std::string, int> pendingBinds_;  // lower-case name -> vk
    Module* listening_ = nullptr;

    bool serverAllowed() const;
    ServerContext context_;
    std::string allowlistText_;
    std::vector<std::string> allowlist_;  // lower-case hosts
};

} // namespace vp::client

