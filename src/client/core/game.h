#pragma once

#include <jni.h>

#include <cstdint>
#include <string>
#include <vector>

#include "client/core/jvm.h"

namespace vp::mc {

struct CameraState {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float fov = 70.0f;
    bool valid = false;
};

struct PlayerInfo {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    float health = 20.0f;
    float maxHealth = 20.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    std::string uuid;
    std::string name;
    bool alive = true;
};

struct ItemInfo {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    std::string name;
    int count = 1;
};

struct Snapshot {
    uint64_t tick = 0;
    bool inWorld = false;
    PlayerInfo self;
    std::vector<PlayerInfo> players;
    std::vector<ItemInfo> items;
    CameraState camera;
    unsigned int depthTexture = 0;
    int framebufferWidth = 0;
};

// Resolved game bindings and the per-tick world snapshot the features consume.
class Game {
public:
    struct Ids {
        jclass mcClass = nullptr;
        jclass localPlayerClass = nullptr;
        jclass entityClass = nullptr;
        jclass livingClass = nullptr;
        jclass playerClass = nullptr;
        jclass clientWorldClass = nullptr;
        jclass gameRendererClass = nullptr;
        jclass cameraClass = nullptr;
        jclass interactionClass = nullptr;
        jclass itemStackClass = nullptr;
        jclass itemsClass = nullptr;
        jclass itemEntityClass = nullptr;
        jclass inventoryClass = nullptr;
        jclass slotActionClass = nullptr;
        jclass inputClass = nullptr;
        jclass playerInputClass = nullptr;
        jclass framebufferClass = nullptr;
        jclass gameOptionsClass = nullptr;
        jclass keyBindingClass = nullptr;
        jclass listClass = nullptr;
        jclass iteratorClass = nullptr;
        jclass handClass = nullptr;
        jclass stringVisitableClass = nullptr;
        jclass gameProfileClass = nullptr;
        jclass entityRendererClass = nullptr;

        jmethodID getInstance = nullptr;
        jmethodID tick = nullptr;
        jmethodID getFramebuffer = nullptr;

        jfieldID fPlayer = nullptr;
        jfieldID fWorld = nullptr;
        jfieldID fInteraction = nullptr;
        jfieldID fGameRenderer = nullptr;
        jfieldID fOptions = nullptr;

        jmethodID getX = nullptr;
        jmethodID getY = nullptr;
        jmethodID getZ = nullptr;
        jmethodID getYaw = nullptr;
        jmethodID getPitch = nullptr;
        jmethodID getEyePos = nullptr;
        jmethodID isAlive = nullptr;
        jmethodID isSpectator = nullptr;
        jmethodID getUuidAsString = nullptr;
        jmethodID setYaw = nullptr;
        jmethodID setPitch = nullptr;

        jmethodID getHealth = nullptr;
        jmethodID getMaxHealth = nullptr;
        jmethodID getOffHand = nullptr;
        jmethodID getMainHand = nullptr;
        jmethodID swingHand = nullptr;
        jmethodID jump = nullptr;

        jmethodID getGameProfile = nullptr;
        jmethodID getInventory = nullptr;
        jmethodID getPlayers = nullptr;
        jmethodID getEntities = nullptr;
        jmethodID getString = nullptr;
        jmethodID gameProfileGetName = nullptr;

        jmethodID clickSlot = nullptr;
        jmethodID attackEntity = nullptr;
        jfieldID fSlotSwap = nullptr;
        jfieldID fTotem = nullptr;
        jfieldID fInventoryMain = nullptr;
        jfieldID fSelectedSlot = nullptr;

        jmethodID itemGetItem = nullptr;
        jmethodID itemIsEmpty = nullptr;
        jmethodID itemGetCount = nullptr;
        jmethodID itemGetName = nullptr;
        jmethodID itemEntityGetStack = nullptr;

        jmethodID getCamera = nullptr;
        jmethodID cameraUpdate = nullptr;
        jmethodID cameraSetPos = nullptr;
        jmethodID cameraSetRotation = nullptr;
        jmethodID getFov = nullptr;
        jfieldID fCameraPos = nullptr;
        jfieldID fCameraYaw = nullptr;
        jfieldID fCameraPitch = nullptr;
        jfieldID fCameraReady = nullptr;

        jfieldID fInput = nullptr;
        jfieldID fPlayerInput = nullptr;
        jmethodID playerInputCtor = nullptr;

        jmethodID listSize = nullptr;
        jmethodID listGet = nullptr;
        jmethodID iterableIterator = nullptr;
        jmethodID iterHasNext = nullptr;
        jmethodID iterNext = nullptr;

        jfieldID vecX = nullptr;
        jfieldID vecY = nullptr;
        jfieldID vecZ = nullptr;
        jclass vecClass = nullptr;

        jfieldID fForwardKey = nullptr;
        jfieldID fJumpKey = nullptr;
        jfieldID fSneakKey = nullptr;
        jfieldID fSprintKey = nullptr;
        jmethodID keySetPressed = nullptr;

        jfieldID fDepth = nullptr;
        jfieldID fFramebufferWidth = nullptr;

        jmethodID renderLabel = nullptr;

        bool ok = false;
    };

    bool resolve();

    void onTick(JNIEnv* env);
    void onRenderFrame(JNIEnv* env);

    const Snapshot& snapshot() const { return snapshot_; }
    Snapshot& data() { return snapshot_; }

    const Ids& ids() const { return ids_; }
    jobject mcObject() const { return mc_; }

    // Reads fresh handles for the current thread (cleared local refs are the caller's job).
    jobject currentPlayer(JNIEnv* env) const;
    jobject currentWorld(JNIEnv* env) const;
    jobject currentInteraction(JNIEnv* env) const;
    jobject currentCamera(JNIEnv* env) const;

    bool available() const { return ids_.ok; }
    const std::string& missing() const { return missing_; }

private:
    void readPlayer(JNIEnv* env, jobject player, PlayerInfo& info);
    void scanPlayers(JNIEnv* env, jobject world, jobject self);
    void scanItems(JNIEnv* env, jobject world);

    Ids ids_;
    jobject mc_ = nullptr;
    Snapshot snapshot_;
    uint64_t tickCounter_ = 0;
    std::string missing_;
};

Game& game();

} // namespace vp::mc

