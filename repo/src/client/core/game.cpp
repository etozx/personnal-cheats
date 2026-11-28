#include "client/core/game.h"

#include "shared/log.h"

#include <cmath>

namespace vp::mc {
namespace {

std::string joinMissing(const std::string& value) { return value.empty() ? std::string("none") : value; }

void appendMissing(std::string& missing, const char* name) {
    if (!missing.empty()) {
        missing += ", ";
    }
    missing += name;
}

} // namespace

Game& game() {
    static Game instance;
    return instance;
}

bool Game::resolve() {
    JavaVm& j = java();
    JNIEnv* env = j.env();
    if (!env) {
        vp::logf("[game] no JNIEnv");
        return false;
    }

    Ids& id = ids_;
    missing_.clear();

    auto resolveClass = [&](jclass& target, const ClassSpec& spec, const char* label) {
        target = j.findClass(spec);
        if (!target) {
            appendMissing(missing_, label);
        }
    };
    auto resolveMethod = [&](jmethodID& target, jclass cls, const MethodSpec& spec, const char* label) {
        target = j.method(cls, spec);
        if (!target) {
            appendMissing(missing_, label);
        }
    };
    auto resolveField = [&](jfieldID& target, jclass cls, const FieldSpec& spec, const char* label) {
        target = j.field(cls, spec);
        if (!target) {
            appendMissing(missing_, label);
        }
    };

    resolveClass(id.mcClass, kMinecraft, "MinecraftClient");
    resolveClass(id.entityClass, kEntity, "Entity");
    resolveClass(id.livingClass, kLivingEntity, "LivingEntity");
    resolveClass(id.playerClass, kPlayerEntity, "PlayerEntity");
    resolveClass(id.localPlayerClass, kLocalPlayer, "ClientPlayerEntity");
    resolveClass(id.clientWorldClass, kClientWorld, "ClientWorld");
    resolveClass(id.gameRendererClass, kGameRenderer, "GameRenderer");
    resolveClass(id.cameraClass, kCamera, "Camera");
    resolveClass(id.interactionClass, kInteractionManager, "InteractionManager");
    resolveClass(id.itemStackClass, kItemStack, "ItemStack");
    resolveClass(id.itemsClass, kItems, "Items");
    resolveClass(id.itemEntityClass, kItemEntity, "ItemEntity");
    resolveClass(id.inventoryClass, kPlayerInventory, "PlayerInventory");
    resolveClass(id.slotActionClass, kSlotActionType, "SlotActionType");
    resolveClass(id.inputClass, kInput, "Input");
    resolveClass(id.playerInputClass, kPlayerInput, "PlayerInput");
    resolveClass(id.framebufferClass, kFramebuffer, "Framebuffer");
    resolveClass(id.gameOptionsClass, kGameOptions, "GameOptions");
    resolveClass(id.keyBindingClass, kKeyBinding, "KeyBinding");
    resolveClass(id.listClass, kJavaList, "java.util.List");
    resolveClass(id.iteratorClass, kJavaIterator, "java.util.Iterator");
    resolveClass(id.handClass, kHand, "Hand");
    resolveClass(id.stringVisitableClass, kStringVisitable, "StringVisitable");
    resolveClass(id.gameProfileClass, kGameProfile, "GameProfile");
    resolveClass(id.entityRendererClass, kEntityRenderer, "EntityRenderer");
    resolveClass(id.vecClass, kVec3d, "Vec3d");

    if (!id.mcClass) {
        vp::logf("[game] MinecraftClient not found - is the game past the main menu? (%s)", missing_.c_str());
        return false;
    }

    resolveMethod(id.getInstance, id.mcClass, kGetInstance, "MinecraftClient.getInstance");
    resolveMethod(id.tick, id.mcClass, kMinecraftTick, "MinecraftClient.tick");
    resolveMethod(id.getFramebuffer, id.mcClass, kGetFramebuffer, "MinecraftClient.getFramebuffer");

    resolveField(id.fPlayer, id.mcClass, kFieldPlayer, "player");
    resolveField(id.fWorld, id.mcClass, kFieldWorld, "world");
    resolveField(id.fInteraction, id.mcClass, kFieldInteractionManager, "interactionManager");
    resolveField(id.fGameRenderer, id.mcClass, kFieldGameRenderer, "gameRenderer");
    resolveField(id.fOptions, id.mcClass, kFieldOptions, "options");

    resolveMethod(id.getX, id.entityClass, kGetX, "Entity.getX");
    resolveMethod(id.getY, id.entityClass, kGetY, "Entity.getY");
    resolveMethod(id.getZ, id.entityClass, kGetZ, "Entity.getZ");
    resolveMethod(id.getYaw, id.entityClass, kGetYaw, "Entity.getYaw");
    resolveMethod(id.getPitch, id.entityClass, kGetPitch, "Entity.getPitch");
    resolveMethod(id.getEyePos, id.entityClass, kGetEyePos, "Entity.getEyePos");
    resolveMethod(id.isAlive, id.entityClass, kIsAlive, "Entity.isAlive");
    resolveMethod(id.isSpectator, id.entityClass, kIsSpectator, "Entity.isSpectator");
    resolveMethod(id.getUuidAsString, id.entityClass, kGetUuidAsString, "Entity.getUuidAsString");
    resolveMethod(id.setYaw, id.entityClass, kSetYaw, "Entity.setYaw");
    resolveMethod(id.setPitch, id.entityClass, kSetPitch, "Entity.setPitch");

    resolveMethod(id.getHealth, id.livingClass, kGetHealth, "LivingEntity.getHealth");
    resolveMethod(id.getMaxHealth, id.livingClass, kGetMaxHealth, "LivingEntity.getMaxHealth");
    resolveMethod(id.getOffHand, id.livingClass, kGetOffHandStack, "LivingEntity.getOffHandStack");
    resolveMethod(id.getMainHand, id.livingClass, kGetMainHandStack, "LivingEntity.getMainHandStack");
    resolveMethod(id.swingHand, id.livingClass, kSwingHand, "LivingEntity.swingHand");
    resolveMethod(id.jump, id.livingClass, kJump, "LivingEntity.jump");

    resolveMethod(id.getGameProfile, id.playerClass, kGetGameProfile, "PlayerEntity.getGameProfile");
    resolveMethod(id.getInventory, id.playerClass, kGetInventory, "PlayerEntity.getInventory");

    resolveMethod(id.getPlayers, id.clientWorldClass, kGetPlayers, "EntityView.getPlayers");
    resolveMethod(id.getEntities, id.clientWorldClass, kGetEntities, "ClientWorld.getEntities");

    resolveMethod(id.clickSlot, id.interactionClass, kClickSlot, "InteractionManager.clickSlot");
    resolveMethod(id.attackEntity, id.interactionClass, kAttackEntity, "InteractionManager.attackEntity");

    resolveField(id.fSlotSwap, id.slotActionClass, kSlotSwap, "SlotActionType.SWAP");
    resolveField(id.fTotem, id.itemsClass, kItemsTotem, "Items.TOTEM_OF_UNDYING");
    resolveField(id.fInventoryMain, id.inventoryClass, kInventoryMain, "PlayerInventory.main");
    resolveField(id.fSelectedSlot, id.inventoryClass, kInventorySelectedSlot, "PlayerInventory.selectedSlot");

    resolveMethod(id.itemGetItem, id.itemStackClass, kItemStackGetItem, "ItemStack.getItem");
    resolveMethod(id.itemIsEmpty, id.itemStackClass, kItemStackIsEmpty, "ItemStack.isEmpty");
    resolveMethod(id.itemGetCount, id.itemStackClass, kItemStackGetCount, "ItemStack.getCount");
    resolveMethod(id.itemGetName, id.itemStackClass, kItemStackGetName, "ItemStack.getName");
    resolveMethod(id.itemEntityGetStack, id.itemEntityClass, kItemEntityGetStack, "ItemEntity.getStack");

    resolveMethod(id.getCamera, id.gameRendererClass, kGetCamera, "GameRenderer.getCamera");
    resolveMethod(id.cameraUpdate, id.cameraClass, kCameraUpdate, "Camera.update");
    resolveMethod(id.cameraSetPos, id.cameraClass, kCameraSetPos, "Camera.setPos");
    resolveMethod(id.cameraSetRotation, id.cameraClass, kCameraSetRotation, "Camera.setRotation");
    resolveMethod(id.getFov, id.gameRendererClass, kGetFov, "GameRenderer.getFov");
    resolveField(id.fCameraPos, id.cameraClass, kCameraPos, "Camera.pos");
    resolveField(id.fCameraYaw, id.cameraClass, kCameraYaw, "Camera.yaw");
    resolveField(id.fCameraPitch, id.cameraClass, kCameraPitch, "Camera.pitch");
    resolveField(id.fCameraReady, id.cameraClass, kCameraReady, "Camera.ready");

    resolveField(id.fInput, id.localPlayerClass, kFieldInput, "ClientPlayerEntity.input");
    resolveField(id.fPlayerInput, id.inputClass, kInputPlayerInput, "Input.playerInput");
    resolveMethod(id.playerInputCtor, id.playerInputClass, kPlayerInputCtor, "PlayerInput.<init>");

    resolveMethod(id.listSize, id.listClass, kListSize, "List.size");
    resolveMethod(id.listGet, id.listClass, kListGet, "List.get");
    // Resolved on Iterable itself: World.getEntities() returns a plain Iterable,
    // and List's own iterator() id throws IncompatibleClassChangeError on it.
    resolveMethod(id.iterableIterator, j.findClass(kJavaIterable), kIterableIterator, "Iterable.iterator");
    resolveMethod(id.iterHasNext, id.iteratorClass, kIteratorHasNext, "Iterator.hasNext");
    resolveMethod(id.iterNext, id.iteratorClass, kIteratorNext, "Iterator.next");

    resolveMethod(id.getString, id.stringVisitableClass, kGetString, "StringVisitable.getString");
    resolveMethod(id.gameProfileGetName, id.gameProfileClass, kGameProfileGetName, "GameProfile.getName");

    resolveField(id.vecX, id.vecClass, kVec3dX, "Vec3d.x");
    resolveField(id.vecY, id.vecClass, kVec3dY, "Vec3d.y");
    resolveField(id.vecZ, id.vecClass, kVec3dZ, "Vec3d.z");

    resolveField(id.fForwardKey, id.gameOptionsClass, kForwardKey, "GameOptions.forwardKey");
    resolveField(id.fJumpKey, id.gameOptionsClass, kJumpKey, "GameOptions.jumpKey");
    resolveField(id.fSneakKey, id.gameOptionsClass, kSneakKey, "GameOptions.sneakKey");
    resolveField(id.fSprintKey, id.gameOptionsClass, kSprintKey, "GameOptions.sprintKey");
    resolveMethod(id.keySetPressed, id.keyBindingClass, kKeyBindingSetPressed, "KeyBinding.setPressed");

    resolveField(id.fDepth, id.framebufferClass, kFramebufferDepth, "Framebuffer.depthAttachment");
    resolveField(id.fFramebufferWidth, id.framebufferClass, kFramebufferWidth, "Framebuffer.textureWidth");

    resolveMethod(id.renderLabel, id.entityRendererClass, kRenderLabelIfPresent, "EntityRenderer.renderLabelIfPresent");

    id.ok = id.getInstance && id.fPlayer && id.fWorld && id.getX && id.getY && id.getZ && id.getCamera;
    if (!id.ok) {
        vp::logf("[game] core symbols missing: %s", joinMissing(missing_).c_str());
        return false;
    }

    jobject instance = env->CallStaticObjectMethod(id.mcClass, id.getInstance);
    j.check("MinecraftClient.getInstance");
    if (!instance) {
        vp::logf("[game] Minecraft.getInstance() returned null");
        return false;
    }
    mc_ = env->NewGlobalRef(instance);
    env->DeleteLocalRef(instance);

    vp::logf("[game] resolved (%s)", missing_.empty() ? "all symbols" : ("missing: " + missing_).c_str());
    return mc_ != nullptr;
}

jobject Game::currentPlayer(JNIEnv* env) const { return env->GetObjectField(mc_, ids_.fPlayer); }
jobject Game::currentWorld(JNIEnv* env) const { return env->GetObjectField(mc_, ids_.fWorld); }
jobject Game::currentInteraction(JNIEnv* env) const { return env->GetObjectField(mc_, ids_.fInteraction); }

jobject Game::currentCamera(JNIEnv* env) const {
    jobject renderer = env->GetObjectField(mc_, ids_.fGameRenderer);
    if (!renderer) {
        return nullptr;
    }
    jobject camera = env->CallObjectMethod(renderer, ids_.getCamera);
    java().check("GameRenderer.getCamera");
    env->DeleteLocalRef(renderer);
    return camera;
}

void Game::readPlayer(JNIEnv* env, jobject player, PlayerInfo& info) {
    if (!player) {
        return;
    }
    info.x = env->CallDoubleMethod(player, ids_.getX);
    info.y = env->CallDoubleMethod(player, ids_.getY);
    info.z = env->CallDoubleMethod(player, ids_.getZ);
    java().check("Entity.getPos");

    info.yaw = env->CallFloatMethod(player, ids_.getYaw);
    info.pitch = env->CallFloatMethod(player, ids_.getPitch);
    java().check("Entity.getRotation");

    info.alive = env->CallBooleanMethod(player, ids_.isAlive) == JNI_TRUE;
    java().check("Entity.isAlive");

    if (ids_.getHealth) {
        info.health = env->CallFloatMethod(player, ids_.getHealth);
        info.maxHealth = ids_.getMaxHealth ? env->CallFloatMethod(player, ids_.getMaxHealth) : 20.0f;
        java().check("LivingEntity.getHealth");
    }

    if (ids_.getUuidAsString) {
        auto* uuid = static_cast<jstring>(env->CallObjectMethod(player, ids_.getUuidAsString));
        java().check("Entity.getUuid");
        if (uuid) {
            info.uuid = JavaVm::toString(uuid);
            env->DeleteLocalRef(uuid);
        }
    }

    if (ids_.getGameProfile && ids_.gameProfileGetName) {
        jobject profile = env->CallObjectMethod(player, ids_.getGameProfile);
        java().check("PlayerEntity.getGameProfile");
        if (profile) {
            auto* name = static_cast<jstring>(env->CallObjectMethod(profile, ids_.gameProfileGetName));
            java().check("GameProfile.getName");
            if (name) {
                info.name = JavaVm::toString(name);
                env->DeleteLocalRef(name);
            }
            env->DeleteLocalRef(profile);
        }
    }
}

void Game::onTick(JNIEnv* env) {
    if (!env || !mc_ || !ids_.ok) {
        return;
    }
    ++tickCounter_;
    snapshot_.tick = tickCounter_;

    jobject player = currentPlayer(env);
    jobject world = currentWorld(env);
    if (!player || !world) {
        snapshot_.inWorld = false;
        snapshot_.players.clear();
        snapshot_.items.clear();
        if (player) env->DeleteLocalRef(player);
        if (world) env->DeleteLocalRef(world);
        return;
    }

    snapshot_.inWorld = true;
    VP_JNI_PUSH(env, 32);
    readPlayer(env, player, snapshot_.self);
    VP_JNI_POP(env, nullptr);

    if (tickCounter_ % 2 == 0) {
        scanPlayers(env, world, player);
    }
    if (tickCounter_ % 5 == 1) {
        scanItems(env, world);
    }

    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
}

void Game::scanPlayers(JNIEnv* env, jobject world, jobject self) {
    if (!ids_.getPlayers || !ids_.listSize || !ids_.listGet) {
        return;
    }
    jobject list = env->CallObjectMethod(world, ids_.getPlayers);
    java().check("World.getPlayers");
    if (!list) {
        return;
    }

    const jint count = env->CallIntMethod(list, ids_.listSize);
    snapshot_.players.clear();
    snapshot_.players.reserve(count > 0 ? static_cast<size_t>(count) : 0);

    for (jint i = 0; i < count; ++i) {
        jobject other = env->CallObjectMethod(list, ids_.listGet, i);
        if (!other) {
            continue;
        }
        if (env->IsSameObject(other, self)) {
            env->DeleteLocalRef(other);
            continue;
        }
        VP_JNI_PUSH(env, 16);
        PlayerInfo info;
        readPlayer(env, other, info);
        if (info.alive && !info.name.empty()) {
            snapshot_.players.push_back(std::move(info));
        }
        VP_JNI_POP(env, nullptr);
        env->DeleteLocalRef(other);
    }
    env->DeleteLocalRef(list);
}

void Game::scanItems(JNIEnv* env, jobject world) {
    if (!ids_.getEntities || !ids_.iterableIterator || !ids_.iterHasNext || !ids_.iterNext) {
        return;
    }
    jobject iterable = env->CallObjectMethod(world, ids_.getEntities);
    java().check("World.getEntities");
    if (!iterable) {
        return;
    }
    jobject iterator = env->CallObjectMethod(iterable, ids_.iterableIterator);
    env->DeleteLocalRef(iterable);
    if (!iterator) {
        return;
    }

    snapshot_.items.clear();
    int guard = 0;
    while (env->CallBooleanMethod(iterator, ids_.iterHasNext) == JNI_TRUE && guard++ < 600) {
        jobject entity = env->CallObjectMethod(iterator, ids_.iterNext);
        if (!entity) {
            continue;
        }
        if (ids_.itemEntityClass && env->IsInstanceOf(entity, ids_.itemEntityClass) == JNI_TRUE) {
            VP_JNI_PUSH(env, 16);
            jobject stack = env->CallObjectMethod(entity, ids_.itemEntityGetStack);
            if (stack && env->CallBooleanMethod(stack, ids_.itemIsEmpty) == JNI_FALSE) {
                ItemInfo info;
                info.x = env->CallDoubleMethod(entity, ids_.getX);
                info.y = env->CallDoubleMethod(entity, ids_.getY);
                info.z = env->CallDoubleMethod(entity, ids_.getZ);
                info.count = env->CallIntMethod(stack, ids_.itemGetCount);
                jobject text = env->CallObjectMethod(stack, ids_.itemGetName);
                if (text) {
                    info.name = textToString(text);
                    env->DeleteLocalRef(text);
                }
                if (!info.name.empty()) {
                    snapshot_.items.push_back(std::move(info));
                }
            }
            VP_JNI_POP(env, nullptr);
        }
        env->DeleteLocalRef(entity);
    }
    java().check("World.getEntities iterate");
    env->DeleteLocalRef(iterator);
}

void Game::onRenderFrame(JNIEnv* env) {
    if (!env || !mc_ || !ids_.ok) {
        return;
    }
    CameraState camera;

    jobject renderer = env->GetObjectField(mc_, ids_.fGameRenderer);
    if (renderer) {
        jobject cameraObject = env->CallObjectMethod(renderer, ids_.getCamera);
        java().check("GameRenderer.getCamera");
        if (cameraObject) {
            jobject position = env->GetObjectField(cameraObject, ids_.fCameraPos);
            if (position) {
                camera.x = env->GetDoubleField(position, ids_.vecX);
                camera.y = env->GetDoubleField(position, ids_.vecY);
                camera.z = env->GetDoubleField(position, ids_.vecZ);
                env->DeleteLocalRef(position);
            }
            camera.yaw = env->GetFloatField(cameraObject, ids_.fCameraYaw);
            camera.pitch = env->GetFloatField(cameraObject, ids_.fCameraPitch);

            if (ids_.getFov) {
                const jfloat fov = env->CallFloatMethod(renderer, ids_.getFov, cameraObject, 1.0f, JNI_TRUE);
                java().check("GameRenderer.getFov");
                if (std::isfinite(fov) && fov > 1.0f && fov < 180.0f) {
                    camera.fov = fov;
                }
            }
            camera.valid = true;
            env->DeleteLocalRef(cameraObject);
        }
        env->DeleteLocalRef(renderer);
    }

    if (!camera.valid && snapshot_.inWorld) {
        // Fall back to the local player's eyes when the camera cannot be read.
        camera.x = snapshot_.self.x;
        camera.y = snapshot_.self.y + 1.62;
        camera.z = snapshot_.self.z;
        camera.yaw = snapshot_.self.yaw;
        camera.pitch = snapshot_.self.pitch;
        camera.valid = snapshot_.inWorld;
    }
    snapshot_.camera = camera;

    if (ids_.getFramebuffer) {
        jobject framebuffer = env->CallObjectMethod(mc_, ids_.getFramebuffer);
        java().check("MinecraftClient.getFramebuffer");
        if (framebuffer) {
            // depthAttachment is a GpuTexture object in 1.21.11, not an int. Reading
            // it with GetIntField handed the depth sampler a garbage GL name every
            // frame (GL_INVALID_OPERATION flood, then a crash in the Intel driver).
            // The real GL name comes from GlTexture.glId(); anything else -> 0 (off).
            snapshot_.depthTexture = 0;
            jobject depth = ids_.fDepth ? env->GetObjectField(framebuffer, ids_.fDepth) : nullptr;
            if (depth) {
                static jclass glTexture = java().findClass(kGlTexture);
                static jmethodID glId = glTexture ? java().method(glTexture, kGlTextureId) : nullptr;
                if (glId && env->IsInstanceOf(depth, glTexture) == JNI_TRUE) {
                    const jint name = env->CallIntMethod(depth, glId);
                    if (!env->ExceptionCheck() && name > 0) {
                        snapshot_.depthTexture = static_cast<unsigned int>(name);
                    }
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(depth);
            }
            snapshot_.framebufferWidth =
                ids_.fFramebufferWidth ? env->GetIntField(framebuffer, ids_.fFramebufferWidth) : 0;
            env->DeleteLocalRef(framebuffer);
        }
    }
}

} // namespace vp::mc

