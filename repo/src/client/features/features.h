#pragma once

#include <jni.h>

#include <string>
#include <vector>

#include "imgui.h"
#include "shared/math.h"
#include "shared/ui/theme.h"

namespace vp::features {

// Called once the GL context is usable (from the overlay hook).
void initializeGraphics();

// Called at the start of every game tick, from the JVMTI breakpoint.
void onTick(JNIEnv* env);

// Used when the JVM refuses the tick breakpoint (e.g. under Dawn): called every
// frame, but runs onTick only on the first frame after the client ticked, so
// cooldowns still count game ticks and at most one action goes out per tick.
void onRenderFallback(JNIEnv* env);

// Called once per rendered frame, after the camera has been read.
void onFrame(JNIEnv* env, float deltaTime, int screenWidth, int screenHeight);

// ESP, finder markers and nametag censors, drawn into the ImGui draw list.
void drawOverlay(ImDrawList* drawList, ImVec2 display);

bool worldToScreen(const Vec3& world, ImVec2& out, float& ndcDepth);
// Where a tracer from the crosshair should end: the point itself when it is on
// screen, otherwise the screen edge in its direction (also when behind you).
bool tracerEnd(const Vec3& world, ImVec2& out);
// See-through filled box with a solid outline (ItemFinder / BlockESP look).
void drawFilledBox(ImDrawList* drawList, const Vec3& lo, const Vec3& hi, ImU32 outline, ImU32 fill);

std::vector<std::string> activeModules();
std::vector<std::string> foundItems();

// ------------------------------------------------------------ item finder
enum class FindSource { Dropped, Container, Frame, ArmorStand, Storage };

inline const char* findSourceLabel(FindSource source) {
    switch (source) {
    case FindSource::Dropped: return "dropped";
    case FindSource::Container: return "container";
    case FindSource::Frame: return "frame";
    case FindSource::ArmorStand: return "stand";
    case FindSource::Storage: return "storage";
    }
    return "?";
}

// Amber drops, blue containers, sage frames, pink armor stands.
inline ImU32 findSourceColor(FindSource source) {
    switch (source) {
    case FindSource::Dropped: return theme::kAccentAmber;
    case FindSource::Container: return IM_COL32(126, 176, 232, 255);
    case FindSource::Frame: return theme::kAccentMint;
    case FindSource::ArmorStand: return theme::kAccentPink;
    case FindSource::Storage: return IM_COL32(186, 120, 255, 255);  // shulkers / ender chests
    }
    return theme::kAccent;
}

struct FinderEntry {
    FindSource source = FindSource::Dropped;
    double x = 0.0;  // world position (block centre for containers)
    double y = 0.0;
    double z = 0.0;
    double distance = 0.0;  // from the camera, refreshed every frame
    std::string name;       // display name, e.g. "Diamond"
    std::string id;         // registry id, e.g. "minecraft:diamond"
    int count = 0;          // summed per container / entity
    int ageSeconds = -1;    // -1 = live data, otherwise seconds since a remembered container was last open
};

// Matches within range, nearest first.
std::vector<FinderEntry> finderEntries();

// Floating list panel; call inside the ImGui frame.
void drawFinderPanel(ImVec2 display);

struct Status {
    bool tickHook = false;
    bool cameraOverride = false;
    bool depthSampler = false;
    bool freecamActive = false;
    int players = 0;
    int items = 0;
    float tps = 0.0f;
    std::string totemState;
};

Status status();

} // namespace vp::features

