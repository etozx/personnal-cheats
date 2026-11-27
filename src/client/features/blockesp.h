#pragma once

#include <jni.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// Block ESP: highlights chosen blocks (ores, spawners...) through walls with the
// same see-through boxes as ItemFinder. Single player only: the server lock
// never lets it run on a remote server, allowlisted or not.
//
// Scanning is time-sliced: the chunk sections around the player are walked a
// fixed budget per tick, all-air sections are skipped whole, and each block is
// read by local int x/y/z from its section and compared by identity
// (IsSameObject) against Block objects resolved once from the registry.
// Read-only: it never sends anything to the game or the server.
class BlockEsp final : public client::Module {
public:
    BlockEsp();

    // (no longer gates anything)
    bool bindable() const override { return false; }  // stays on; no hotkey
    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    void onRender3D(ImDrawList* drawList, ImVec2 display) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

    struct Node {
        int x = 0;
        int y = 0;
        int z = 0;
        uint8_t target = 0;  // index into targets_
    };

private:
    struct Target {
        std::string id;          // "minecraft:diamond_ore"
        std::string label;       // "diamond ore"
        jobject block = nullptr; // global ref to the Block object
        uint32_t color = 0;
    };

    // Storage search: block entities of loaded chunks (whole render distance,
    // cheap: no per-block reads) plus armor stands from the entity list.
    enum class StorageKind : uint8_t { Chest, TrappedChest, Barrel, Hopper, Shulker, EnderChest, ArmorStand };
    struct StorageNode {
        double x = 0.0;  // block corner for blocks, feet for armor stands
        double y = 0.0;
        double z = 0.0;
        StorageKind kind = StorageKind::Chest;
    };
    bool resolveStorageIds();
    void tickStorage(JNIEnv* env, jobject world);
    void scanStands(JNIEnv* env, jobject world);

    std::vector<StorageNode> storageFound_;    // last complete chunk pass
    std::vector<StorageNode> storagePending_;  // pass in progress
    std::vector<StorageNode> stands_;          // refreshed every 10 ticks
    std::vector<std::pair<int, int>> storageChunks_;
    size_t storageCursor_ = 0;
    bool storageSweeping_ = false;

    bool resolveIds(JNIEnv* env);
    void rebuildTargets(JNIEnv* env);
    void releaseTargets(JNIEnv* env);
    void restartSweep();

    std::vector<Target> targets_;
    std::string appliedList_;     // list the targets were built from
    std::vector<Node> found_;     // last complete sweep (drawn)
    std::vector<Node> pending_;   // sweep in progress
    jobject lastMiss_ = nullptr;    // global ref to the last non-target Block (runs of stone/air)

    // A sweep walks the 16x16x16 chunk sections overlapping the cube
    // [lo_, hi_]. All-air sections (ChunkSection.isEmpty) are skipped whole;
    // the rest are read by local x/y/z straight from the section.
    struct SectionKey {
        int cx = 0;
        int sy = 0;  // section y (block y >> 4)
        int cz = 0;
    };
    void releaseSweep(JNIEnv* env);
    void tickOres(JNIEnv* env, jobject world);
    void inspectCrosshair(ImDrawList* drawList, ImVec2 display);

    int lo_[3] = {0, 0, 0};
    int hi_[3] = {0, 0, 0};
    int bottomSection_ = 0;              // world bottom y >> 4
    std::vector<SectionKey> sections_;
    size_t sectionCursor_ = 0;
    jobject chunk_ = nullptr;            // global ref: chunk of the current column
    int chunkKey_[2] = {0, 0};
    bool chunkValid_ = false;
    jobject section_ = nullptr;          // global ref: section being read
    int sLo_[3] = {0, 0, 0};             // that section clipped to the cube
    int sHi_[3] = {0, 0, 0};
    int cursor_[3] = {0, 0, 0};
    bool sweeping_ = false;
    int skipped_ = 0;                    // last sweep: empty sections skipped
    int scanned_ = 0;                    // last sweep: sections read
    int skippedNow_ = 0;
    int scannedNow_ = 0;
    std::string status_;
};

} // namespace vp::features

