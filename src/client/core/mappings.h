#pragma once

// Minecraft 1.21.11 symbol table.
//
// The first candidate of every entry is the Fabric intermediary name that a
// production Fabric install uses; the second is the Mojang-obfuscated name for
// vanilla jars. Resolution picks whichever namespace is actually loaded, so the
// client works on both without a rebuild.
//
// Generated from yarn 1.21.11+build-6 merged mappings.
namespace vp::mc {

struct ClassSpec {
    const char* names[3];
};

// `ret`: V void, Z boolean, I int, F float, D double, S String, O any object.
// `params` of -1 matches any arity.
struct MethodSpec {
    const char* names[3];
    int params;
    char ret;
};

struct FieldSpec {
    const char* names[3];
    bool isStatic;
};

// ------------------------------------------------------------------- classes
inline constexpr ClassSpec kMinecraft{{"net/minecraft/class_310", "gfj", "net/minecraft/client/MinecraftClient"}};
inline constexpr ClassSpec kClientWorld{{"net/minecraft/class_638", "hif", "net/minecraft/client/world/ClientWorld"}};
inline constexpr ClassSpec kEntity{{"net/minecraft/class_1297", "cgk", "net/minecraft/entity/Entity"}};
inline constexpr ClassSpec kLivingEntity{{"net/minecraft/class_1309", "chl", "net/minecraft/entity/LivingEntity"}};
inline constexpr ClassSpec kPlayerEntity{{"net/minecraft/class_1657", "ddm", "net/minecraft/entity/player/PlayerEntity"}};
inline constexpr ClassSpec kLocalPlayer{{"net/minecraft/class_746", "hnh",
                                         "net/minecraft/client/network/ClientPlayerEntity"}};
inline constexpr ClassSpec kGameRenderer{{"net/minecraft/class_757", "hob",
                                          "net/minecraft/client/render/GameRenderer"}};
inline constexpr ClassSpec kCamera{{"net/minecraft/class_4184", "ger", "net/minecraft/client/render/Camera"}};
inline constexpr ClassSpec kEntityRenderer{{"net/minecraft/class_897", "hwp",
                                            "net/minecraft/client/render/entity/EntityRenderer"}};
inline constexpr ClassSpec kInteractionManager{{"net/minecraft/class_636", "hio",
                                                "net/minecraft/client/network/ClientPlayerInteractionManager"}};
inline constexpr ClassSpec kItemStack{{"net/minecraft/class_1799", "dlt", "net/minecraft/item/ItemStack"}};
inline constexpr ClassSpec kItems{{"net/minecraft/class_1802", "dlx", "net/minecraft/item/Items"}};
inline constexpr ClassSpec kItemEntity{{"net/minecraft/class_1542", "czl", "net/minecraft/entity/ItemEntity"}};
inline constexpr ClassSpec kItem{{"net/minecraft/class_1792", "dlp", "net/minecraft/item/Item"}};
inline constexpr ClassSpec kPlayerInventory{{"net/minecraft/class_1661", "ddl",
                                             "net/minecraft/entity/player/PlayerInventory"}};
inline constexpr ClassSpec kSlotActionType{{"net/minecraft/class_1713", "dhu",
                                            "net/minecraft/screen/slot/SlotActionType"}};
inline constexpr ClassSpec kFramebuffer{{"net/minecraft/class_276", "fxt", "net/minecraft/client/gl/Framebuffer"}};
inline constexpr ClassSpec kInput{{"net/minecraft/class_744", "hnf", "net/minecraft/client/input/Input"}};
inline constexpr ClassSpec kPlayerInput{{"net/minecraft/class_10185", "ddk", "net/minecraft/util/PlayerInput"}};
inline constexpr ClassSpec kVec3d{{"net/minecraft/class_243", "ftm", "net/minecraft/util/math/Vec3d"}};
inline constexpr ClassSpec kHand{{"net/minecraft/class_1268", "cdb", "net/minecraft/util/Hand"}};
inline constexpr ClassSpec kGameOptions{{"net/minecraft/class_315", "gfo", "net/minecraft/client/option/GameOptions"}};
inline constexpr ClassSpec kKeyBinding{{"net/minecraft/class_304", "gfh", "net/minecraft/client/option/KeyBinding"}};
inline constexpr ClassSpec kStringVisitable{{"net/minecraft/class_5348", "yn", "net/minecraft/text/StringVisitable"}};
inline constexpr ClassSpec kEntityView{{"net/minecraft/class_1924", "dwh", "net/minecraft/world/EntityView"}};
inline constexpr ClassSpec kGameProfile{{"com/mojang/authlib/GameProfile", "com/mojang/authlib/GameProfile",
                                         "com/mojang/authlib/GameProfile"}};
inline constexpr ClassSpec kJavaList{{"java/util/List", "java/util/List", "java/util/List"}};
inline constexpr ClassSpec kJavaIterator{{"java/util/Iterator", "java/util/Iterator", "java/util/Iterator"}};
inline constexpr ClassSpec kJavaIterable{{"java/lang/Iterable", "java/lang/Iterable", "java/lang/Iterable"}};

// ------------------------------------------------------- minecraft client
inline constexpr MethodSpec kGetInstance{{"method_1551", "V", "getInstance"}, 0, 'O'};
inline constexpr MethodSpec kMinecraftTick{{"method_1574", "x", "tick"}, 0, 'V'};
inline constexpr MethodSpec kGetFramebuffer{{"method_1522", "l", "getFramebuffer"}, 0, 'O'};
inline constexpr FieldSpec kFieldPlayer{{"field_1724", "s", "player"}, false};
inline constexpr FieldSpec kFieldWorld{{"field_1687", "r", "world"}, false};
inline constexpr FieldSpec kFieldInteractionManager{{"field_1761", "q", "interactionManager"}, false};
inline constexpr FieldSpec kFieldGameRenderer{{"field_1773", "i", "gameRenderer"}, false};
inline constexpr FieldSpec kFieldOptions{{"field_1690", "k", "options"}, false};
// null while playing; set while chat, inventory or any other screen is open
inline constexpr FieldSpec kFieldCurrentScreen{{"field_1755", "x", "currentScreen"}, false};
inline constexpr FieldSpec kFieldCameraEntity{{"field_1719", "aQ", "cameraEntity"}, false};

// ---------------------------------------------------------------- camera
inline constexpr MethodSpec kCameraUpdate{{"method_19321", "a", "update"}, 5, 'V'};
inline constexpr MethodSpec kCameraSetPos{{"method_19327", "a", "setPos"}, 3, 'V'};
inline constexpr MethodSpec kCameraSetRotation{{"method_19325", "a", "setRotation"}, 2, 'V'};
inline constexpr FieldSpec kCameraPos{{"field_18712", "h", "pos"}, false};
inline constexpr FieldSpec kCameraYaw{{"field_18718", "n", "yaw"}, false};
inline constexpr FieldSpec kCameraPitch{{"field_18717", "m", "pitch"}, false};
inline constexpr FieldSpec kCameraReady{{"field_18709", "e", "ready"}, false};

// ------------------------------------------------------------ game renderer
inline constexpr MethodSpec kGetCamera{{"method_19418", "p", "getCamera"}, 0, 'O'};
inline constexpr MethodSpec kGetFov{{"method_3196", "a", "getFov"}, 3, 'F'};

// ------------------------------------------------------------------- entity
inline constexpr MethodSpec kGetX{{"method_23317", "dP", "getX"}, 0, 'D'};
inline constexpr MethodSpec kGetY{{"method_23318", "dR", "getY"}, 0, 'D'};
inline constexpr MethodSpec kGetZ{{"method_23321", "dV", "getZ"}, 0, 'D'};
inline constexpr MethodSpec kGetYaw{{"method_36454", "ec", "getYaw"}, 0, 'F'};
inline constexpr MethodSpec kGetPitch{{"method_36455", "ee", "getPitch"}, 0, 'F'};
inline constexpr MethodSpec kGetEyePos{{"method_33571", "bV", "getEyePos"}, 0, 'O'};
inline constexpr MethodSpec kIsAlive{{"method_5805", "cb", "isAlive"}, 0, 'Z'};
inline constexpr MethodSpec kIsSpectator{{"method_7325", "au", "isSpectator"}, 0, 'Z'};
inline constexpr MethodSpec kGetUuidAsString{{"method_5845", "cZ", "getUuidAsString"}, 0, 'S'};
inline constexpr MethodSpec kSetYaw{{"method_36456", "v", "setYaw"}, 1, 'V'};
inline constexpr MethodSpec kSetPitch{{"method_36457", "w", "setPitch"}, 1, 'V'};
// Ticks the entity has existed; advances exactly once per client tick.
inline constexpr FieldSpec kEntityAge{{"field_6012", "at", "age"}, false};
inline constexpr MethodSpec kEntitySetPosition{{"method_5814", "a", "setPosition"}, 3, 'V'};
inline constexpr MethodSpec kAttackCooldown{{"method_7264", "a", "getAttackCooldownProgress"}, 1, 'F'};
inline constexpr MethodSpec kEntityAttack{{"method_7324", "a", "attack"}, 1, 'V'};
inline constexpr MethodSpec kEntityIsOnGround{{"method_24828", "aZ", "isOnGround"}, 0, 'Z'};
inline constexpr MethodSpec kEntitySetInvisible{{"method_5648", "a", "setInvisible"}, 1, 'V'};
inline constexpr FieldSpec kFieldOnGround{{"field_1624", "onGround", "onGround"}, false};
inline constexpr FieldSpec kFieldFallDistance{{"field_1623", "fallDistance", "fallDistance"}, false};
inline constexpr MethodSpec kEntitySetNoGravity{{"method_5875", "a", "setNoGravity"}, 1, 'V'};
inline constexpr FieldSpec kEntityNoClip{{"field_6004", "K", "noClip"}, false};
inline constexpr MethodSpec kSquaredDistanceTo{{"method_5858", "g", "squaredDistanceTo"}, 1, 'D'};

// ------------------------------------------------------------ living entity
inline constexpr MethodSpec kGetHealth{{"method_6032", "eZ", "getHealth"}, 0, 'F'};
inline constexpr MethodSpec kGetMaxHealth{{"method_6063", "fq", "getMaxHealth"}, 0, 'F'};
inline constexpr MethodSpec kGetOffHandStack{{"method_6079", "fy", "getOffHandStack"}, 0, 'O'};
inline constexpr MethodSpec kGetMainHandStack{{"method_6047", "fx", "getMainHandStack"}, 0, 'O'};
inline constexpr MethodSpec kSwingHand{{"method_6104", "a", "swingHand"}, 1, 'V'};
inline constexpr FieldSpec kHandMainHand{{"field_5808", "a", "MAIN_HAND"}, true};
inline constexpr MethodSpec kJump{{"method_6043", "u", "jump"}, 0, 'V'};
inline constexpr MethodSpec kIsUsingItem{{"method_6115", "fZ", "isUsingItem"}, 0, 'Z'};

// ------------------------------------------------------------ player entity
inline constexpr MethodSpec kGetGameProfile{{"method_7334", "gI", "getGameProfile"}, 0, 'O'};
inline constexpr MethodSpec kGetInventory{{"method_31548", "gK", "getInventory"}, 0, 'O'};

// --------------------------------------------------------- client player
inline constexpr FieldSpec kFieldInput{{"field_3913", "c", "input"}, false};

// ------------------------------------------------------------------ input
inline constexpr FieldSpec kInputPlayerInput{{"field_54155", "a", "playerInput"}, false};
inline constexpr MethodSpec kPlayerInputCtor{{"<init>", "<init>", "<init>"}, 7, 'V'};

// -------------------------------------------------------------- item stack
inline constexpr MethodSpec kItemStackGetItem{{"method_7909", "h", "getItem"}, 0, 'O'};
inline constexpr MethodSpec kItemStackIsEmpty{{"method_7960", "f", "isEmpty"}, 0, 'Z'};
inline constexpr MethodSpec kItemStackGetCount{{"method_7947", "N", "getCount"}, 0, 'I'};
inline constexpr MethodSpec kItemStackGetName{{"method_7964", "y", "getName"}, 0, 'O'};
inline constexpr FieldSpec kItemsTotem{{"field_8288", "xP", "TOTEM_OF_UNDYING"}, true};
inline constexpr MethodSpec kItemEntityGetStack{{"method_6983", "e", "getStack"}, 0, 'O'};

// ------------------------------------------------------- interaction manager
inline constexpr MethodSpec kClickSlot{{"method_2906", "a", "clickSlot"}, 5, 'O'};
inline constexpr MethodSpec kAttackEntity{{"method_2918", "a", "attackEntity"}, 2, 'Z'};
inline constexpr FieldSpec kSlotSwap{{"field_7791", "c", "SWAP"}, true};

// ------------------------------------------------------------ inventory / ui
inline constexpr FieldSpec kInventoryMain{{"field_7547", "l", "main"}, false};
inline constexpr FieldSpec kInventorySelectedSlot{{"field_7545", "m", "selectedSlot"}, false};

// ---------------------------------------------------------------- rendering
inline constexpr MethodSpec kRenderLabelIfPresent{{"method_3926", "b", "renderLabelIfPresent"}, -1, 'V'};

// -------------------------------------------------------------------- utility
inline constexpr MethodSpec kGetPlayers{{"method_18456", "E", "getPlayers"}, 0, 'O'};
inline constexpr MethodSpec kGetEntities{{"method_18112", "f", "getEntities"}, 0, 'O'};
inline constexpr MethodSpec kGetString{{"method_54100", "a", "getString"}, 0, 'S'};
// GameProfile became a Java record in recent authlib, so the accessor is
// `name()` rather than `getName()`. Keep both so the client runs on either.
inline constexpr MethodSpec kGameProfileGetName{{"getName", "name", nullptr}, 0, 'S'};

// ------------------------------------------------------------------- vectors
inline constexpr FieldSpec kVec3dX{{"field_1352", "g", "x"}, false};
inline constexpr FieldSpec kVec3dY{{"field_1351", "h", "y"}, false};
inline constexpr FieldSpec kVec3dZ{{"field_1350", "i", "z"}, false};

// ---------------------------------------------------------------- key bindings
inline constexpr FieldSpec kForwardKey{{"field_1894", "s", "forwardKey"}, false};
inline constexpr FieldSpec kJumpKey{{"field_1903", "w", "jumpKey"}, false};
inline constexpr FieldSpec kSneakKey{{"field_1832", "x", "sneakKey"}, false};
inline constexpr FieldSpec kSprintKey{{"field_1867", "y", "sprintKey"}, false};
inline constexpr FieldSpec kBackKey{{"field_1890", "r", "backKey"}, false};
inline constexpr FieldSpec kLeftKey{{"field_1889", "s", "leftKey"}, false};
inline constexpr FieldSpec kRightKey{{"field_1891", "t", "rightKey"}, false};
inline constexpr MethodSpec kKeyBindingSetPressed{{"method_23481", "a", "setPressed"}, 1, 'V'};

// ------------------------------------------------------------------ framebuffer
inline constexpr FieldSpec kFramebufferDepth{{"field_56739", "i", "depthAttachment"}, false};
inline constexpr FieldSpec kFramebufferWidth{{"field_1482", "c", "textureWidth"}, false};

// ------------------------------------------------------------------ java util
inline constexpr MethodSpec kListSize{{"size", "size", "size"}, 0, 'I'};
inline constexpr MethodSpec kListGet{{"get", "get", "get"}, 1, 'O'};
inline constexpr MethodSpec kIterableIterator{{"iterator", "iterator", "iterator"}, 0, 'O'};
inline constexpr MethodSpec kIteratorHasNext{{"hasNext", "hasNext", "hasNext"}, 0, 'Z'};
inline constexpr MethodSpec kIteratorNext{{"next", "next", "next"}, 0, 'O'};
inline constexpr ClassSpec kJavaMap{{"java/util/Map", "java/util/Map", "java/util/Map"}};
inline constexpr MethodSpec kMapValues{{"values", "values", "values"}, 0, 'O'};

// ================================================================== finder
// Everything the item finder reads. All of it is read-only.

// --------------------------------------------------------- entity sources
inline constexpr ClassSpec kItemFrameEntity{{"net/minecraft/class_1533", "czc",
                                             "net/minecraft/entity/decoration/ItemFrameEntity"}};
inline constexpr ClassSpec kArmorStandEntity{{"net/minecraft/class_1531", "cyy",
                                              "net/minecraft/entity/decoration/ArmorStandEntity"}};
inline constexpr ClassSpec kEquipmentSlot{{"net/minecraft/class_1304", "cgv", "net/minecraft/entity/EquipmentSlot"}};
inline constexpr MethodSpec kItemFrameGetHeldStack{{"method_6940", "w", "getHeldItemStack"}, 0, 'O'};
inline constexpr MethodSpec kGetEquippedStack{{"method_6118", "a", "getEquippedStack"}, 1, 'O'};
inline constexpr FieldSpec kSlotMainHand{{"field_6173", "a", "MAINHAND"}, true};
inline constexpr FieldSpec kSlotOffHand{{"field_6171", "b", "OFFHAND"}, true};
inline constexpr FieldSpec kSlotFeet{{"field_6166", "c", "FEET"}, true};
inline constexpr FieldSpec kSlotLegs{{"field_6172", "d", "LEGS"}, true};
inline constexpr FieldSpec kSlotChest{{"field_6174", "e", "CHEST"}, true};
inline constexpr FieldSpec kSlotHead{{"field_6169", "f", "HEAD"}, true};

// --------------------------------------------------------- item identity
inline constexpr ClassSpec kRegistries{{"net/minecraft/class_7923", "mi", "net/minecraft/registry/Registries"}};
inline constexpr ClassSpec kRegistry{{"net/minecraft/class_2378", "jq", "net/minecraft/registry/Registry"}};
inline constexpr FieldSpec kRegistriesItem{{"field_41178", "h", "ITEM"}, true};
inline constexpr MethodSpec kRegistryGetId{{"method_10221", "b", "getId"}, 1, 'O'};

// ----------------------------------------- integrated server (single player)
inline constexpr ClassSpec kWorld{{"net/minecraft/class_1937", "dwo", "net/minecraft/world/World"}};
inline constexpr ClassSpec kMinecraftServer{{"net/minecraft/server/MinecraftServer", "net/minecraft/server/MinecraftServer",
                                             "net/minecraft/server/MinecraftServer"}};
inline constexpr ClassSpec kServerWorld{{"net/minecraft/class_3218", "axf", "net/minecraft/server/world/ServerWorld"}};
inline constexpr ClassSpec kServerChunkManager{{"net/minecraft/class_3215", "axc",
                                                "net/minecraft/server/world/ServerChunkManager"}};
inline constexpr ClassSpec kChunkLoadingManager{{"net/minecraft/class_3898", "awj",
                                                 "net/minecraft/server/world/ServerChunkLoadingManager"}};
inline constexpr ClassSpec kChunkHolder{{"net/minecraft/class_3193", "awg", "net/minecraft/server/world/ChunkHolder"}};
inline constexpr ClassSpec kWorldChunk{{"net/minecraft/class_2818", "eqq", "net/minecraft/world/chunk/WorldChunk"}};
inline constexpr ClassSpec kBlockEntity{{"net/minecraft/class_2586", "elb", "net/minecraft/block/entity/BlockEntity"}};
inline constexpr ClassSpec kLockableContainer{{"net/minecraft/class_2624", "eku",
                                               "net/minecraft/block/entity/LockableContainerBlockEntity"}};
inline constexpr ClassSpec kShulkerBoxEntity{{"net/minecraft/class_2627", "emr",
                                              "net/minecraft/block/entity/ShulkerBoxBlockEntity"}};
inline constexpr ClassSpec kEnderChestEntity{{"net/minecraft/class_2611", "ema",
                                              "net/minecraft/block/entity/EnderChestBlockEntity"}};
inline constexpr ClassSpec kIdentifier{{"net/minecraft/class_2960", "amo", "net/minecraft/util/Identifier"}};
inline constexpr MethodSpec kIdentifierTryParse{{"method_12829", "c", "tryParse"}, 1, 'O'};
inline constexpr MethodSpec kRegistryContainsId{{"method_10250", "d", "containsId"}, 1, 'Z'};
inline constexpr MethodSpec kRegistryGet{{"method_63535", "a", "get"}, 1, 'O'};
inline constexpr ClassSpec kBlockPosMutable{{"net/minecraft/class_2338$class_2339", "is$a",
                                             "net/minecraft/util/math/BlockPos$Mutable"}};
inline constexpr MethodSpec kMutableSet{{"method_10103", "d", "set"}, 3, 'O'};
// Chunk sections for BlockESP: skip all-air 16x16x16 sections, read the rest by local x/y/z.
inline constexpr ClassSpec kWorldView{{"net/minecraft/class_4538", "dwr", "net/minecraft/world/WorldView"}};
inline constexpr MethodSpec kWorldIsChunkLoaded{{"method_8393", "b", "isChunkLoaded"}, 2, 'Z'};
inline constexpr MethodSpec kWorldGetChunk{{"method_8497", "d", "getChunk"}, 2, 'O'};
inline constexpr ClassSpec kHeightLimitView{{"net/minecraft/class_5539", "dwq", "net/minecraft/world/HeightLimitView"}};
inline constexpr MethodSpec kGetBottomY{{"method_31607", "K_", "getBottomY"}, 0, 'I'};
inline constexpr MethodSpec kGetTopYInclusive{{"method_31600", "aw", "getTopYInclusive"}, 0, 'I'};
inline constexpr ClassSpec kChunk{{"net/minecraft/class_2791", "eqf", "net/minecraft/world/chunk/Chunk"}};
inline constexpr MethodSpec kChunkGetSection{{"method_38259", "b", "getSection"}, 1, 'O'};
inline constexpr ClassSpec kChunkSection{{"net/minecraft/class_2826", "eqr", "net/minecraft/world/chunk/ChunkSection"}};
inline constexpr MethodSpec kSectionIsEmpty{{"method_38292", "c", "isEmpty"}, 0, 'Z'};
inline constexpr MethodSpec kSectionGetBlockState{{"method_12254", "a", "getBlockState"}, 3, 'O'};
inline constexpr ClassSpec kChestEntity{{"net/minecraft/class_2595", "elj",
                                         "net/minecraft/block/entity/ChestBlockEntity"}};
inline constexpr ClassSpec kTrappedChestEntity{{"net/minecraft/class_2646", "end",
                                                "net/minecraft/block/entity/TrappedChestBlockEntity"}};
inline constexpr ClassSpec kBarrelEntity{{"net/minecraft/class_3719", "ekt",
                                          "net/minecraft/block/entity/BarrelBlockEntity"}};
inline constexpr ClassSpec kHopperEntity{{"net/minecraft/class_2614", "emf",
                                          "net/minecraft/block/entity/HopperBlockEntity"}};
inline constexpr ClassSpec kVec3i{{"net/minecraft/class_2382", "jy", "net/minecraft/util/math/Vec3i"}};
inline constexpr MethodSpec kGetServer{{"method_1576", "aa", "getServer"}, 0, 'O'};
inline constexpr MethodSpec kServerGetWorld{{"method_3847", "a", "getWorld"}, 1, 'O'};
inline constexpr MethodSpec kWorldGetRegistryKey{{"method_27983", "aq", "getRegistryKey"}, 0, 'O'};
inline constexpr MethodSpec kServerWorldGetChunkManager{{"method_14178", "p", "getChunkManager"}, 0, 'O'};
inline constexpr FieldSpec kFieldChunkLoadingManager{{"field_17254", "a", "chunkLoadingManager"}, false};
// Reads the published chunkHolders copy - no chunk loading, no thread hop.
inline constexpr MethodSpec kGetChunkHolder{{"method_17216", "b", "getChunkHolder"}, 1, 'O'};
inline constexpr MethodSpec kHolderGetWorldChunk{{"method_16144", "d", "getWorldChunk"}, 0, 'O'};
inline constexpr MethodSpec kChunkGetBlockEntities{{"method_12214", "J", "getBlockEntities"}, 0, 'O'};
inline constexpr MethodSpec kBlockEntityGetPos{{"method_11016", "aD_", "getPos"}, 0, 'O'};
// getHeldStacks instead of Inventory.getStack: the latter rolls loot tables.
inline constexpr MethodSpec kGetHeldStacks{{"method_11282", "g", "getHeldStacks"}, 0, 'O'};
inline constexpr MethodSpec kVec3iGetX{{"method_10263", "u", "getX"}, 0, 'I'};
inline constexpr MethodSpec kVec3iGetY{{"method_10264", "v", "getY"}, 0, 'I'};
inline constexpr MethodSpec kVec3iGetZ{{"method_10260", "w", "getZ"}, 0, 'I'};

// ------------------------------------------------ opened containers (servers)
inline constexpr ClassSpec kScreenHandler{{"net/minecraft/class_1703", "dhi", "net/minecraft/screen/ScreenHandler"}};
inline constexpr ClassSpec kSlot{{"net/minecraft/class_1735", "dji", "net/minecraft/screen/slot/Slot"}};
inline constexpr ClassSpec kHitResult{{"net/minecraft/class_239", "ftk", "net/minecraft/util/hit/HitResult"}};
inline constexpr ClassSpec kHitResultType{{"net/minecraft/class_239$class_240", "ftk$a",
                                           "net/minecraft/util/hit/HitResult$Type"}};
inline constexpr ClassSpec kBlockHitResult{{"net/minecraft/class_3965", "fti", "net/minecraft/util/hit/BlockHitResult"}};
inline constexpr FieldSpec kFieldCurrentScreenHandler{{"field_7512", "cn", "currentScreenHandler"}, false};
inline constexpr FieldSpec kFieldPlayerScreenHandler{{"field_7498", "cm", "playerScreenHandler"}, false};
inline constexpr FieldSpec kFieldHandlerSlots{{"field_7761", "k", "slots"}, false};
inline constexpr FieldSpec kScreenHandlerSyncId{{"field_7763", "j", "syncId"}, false};
inline constexpr FieldSpec kFieldSlotInventory{{"field_7871", "c", "inventory"}, false};
inline constexpr MethodSpec kSlotGetStack{{"method_7677", "g", "getStack"}, 0, 'O'};
inline constexpr FieldSpec kFieldCrosshairTarget{{"field_1765", "u", "crosshairTarget"}, false};
inline constexpr MethodSpec kHitResultGetType{{"method_17783", "d", "getType"}, 0, 'O'};
inline constexpr FieldSpec kHitTypeBlock{{"field_1332", "b", "BLOCK"}, true};
inline constexpr MethodSpec kBlockHitGetPos{{"method_17777", "b", "getBlockPos"}, 0, 'O'};

// ============================================================ world modules
// AutoTool, FastPlace, Scaffold. Everything they send goes through vanilla
// methods (interactBlock, setSelectedSlot -> syncSelectedSlot), so only
// packets the game already sends are used.
inline constexpr ClassSpec kBlockView{{"net/minecraft/class_1922", "dvt", "net/minecraft/world/BlockView"}};
inline constexpr ClassSpec kBlockState{{"net/minecraft/class_4970$class_4971", "eog$a",
                                        "net/minecraft/block/AbstractBlock$AbstractBlockState"}};
inline constexpr ClassSpec kBlockPos{{"net/minecraft/class_2338", "is", "net/minecraft/util/math/BlockPos"}};
inline constexpr ClassSpec kDirection{{"net/minecraft/class_2350", "iz", "net/minecraft/util/math/Direction"}};
inline constexpr ClassSpec kBlockItem{{"net/minecraft/class_1747", "dkb", "net/minecraft/item/BlockItem"}};

inline constexpr FieldSpec kFieldItemUseCooldown{{"field_1752", "aR", "itemUseCooldown"}, false};
inline constexpr FieldSpec kFieldBreakingBlock{{"field_3717", "i", "breakingBlock"}, false};
inline constexpr FieldSpec kFieldCurrentBreakingPos{{"field_3714", "d", "currentBreakingPos"}, false};
inline constexpr MethodSpec kInteractBlock{{"method_2896", "a", "interactBlock"}, 3, 'O'};
inline constexpr MethodSpec kGetBlockState{{"method_8320", "a_", "getBlockState"}, 1, 'O'};
inline constexpr MethodSpec kStateIsReplaceable{{"method_45474", "v", "isReplaceable"}, 0, 'Z'};
inline constexpr MethodSpec kMiningSpeed{{"method_7924", "a", "getMiningSpeedMultiplier"}, 1, 'F'};
inline constexpr MethodSpec kSetSelectedSlot{{"method_61496", "d", "setSelectedSlot"}, 1, 'V'};
inline constexpr MethodSpec kGetSelectedSlot{{"method_67532", "g", "getSelectedSlot"}, 0, 'I'};
inline constexpr MethodSpec kBlockPosOfFloored{{"method_49637", "a", "ofFloored"}, 3, 'O'};
inline constexpr MethodSpec kVec3dCtor{{"<init>", "<init>", "<init>"}, 3, 'V'};       // (DDD)
inline constexpr MethodSpec kBlockHitResultCtor{{"<init>", "<init>", "<init>"}, 4, 'V'};  // (Vec3d, Direction, BlockPos, Z)
inline constexpr FieldSpec kDirDown{{"field_11033", "a", "DOWN"}, true};
inline constexpr FieldSpec kDirUp{{"field_11036", "b", "UP"}, true};
inline constexpr FieldSpec kDirNorth{{"field_11043", "c", "NORTH"}, true};
inline constexpr FieldSpec kDirSouth{{"field_11035", "d", "SOUTH"}, true};
inline constexpr FieldSpec kDirWest{{"field_11039", "e", "WEST"}, true};
inline constexpr FieldSpec kDirEast{{"field_11034", "f", "EAST"}, true};

// ============================================================ server lock
inline constexpr MethodSpec kIsInSingleplayer{{"method_1542", "Y", "isInSingleplayer"}, 0, 'Z'};
inline constexpr MethodSpec kGetCurrentServerEntry{{"method_1558", "X", "getCurrentServerEntry"}, 0, 'O'};
inline constexpr ClassSpec kServerInfo{{"net/minecraft/class_642", "hit", "net/minecraft/client/network/ServerInfo"}};
inline constexpr FieldSpec kServerInfoAddress{{"field_3761", "b", "address"}, false};

// ============================================================ flight (single player)
inline constexpr MethodSpec kEntityGetVelocity{{"method_18798", "dN", "getVelocity"}, 0, 'O'};
inline constexpr MethodSpec kEntitySetVelocity{{"method_18800", "m", "setVelocity"}, 3, 'V'};  // (DDD)
inline constexpr MethodSpec kKeyBindingIsPressed{{"method_1434", "f", "isPressed"}, 0, 'Z'};

// ============================================================ schematic overlay
inline constexpr MethodSpec kStateGetBlock{{"method_26204", "b", "getBlock"}, 0, 'O'};
inline constexpr FieldSpec kRegistriesBlock{{"field_41175", "e", "BLOCK"}, true};

// ============================================================ blaze3d (not obfuscated)
inline constexpr ClassSpec kGlTexture{{"com/mojang/blaze3d/opengl/GlTexture", "com/mojang/blaze3d/opengl/GlTexture",
                                       "com/mojang/blaze3d/opengl/GlTexture"}};
inline constexpr MethodSpec kGlTextureId{{"glId", "getGlId", "glId"}, 0, 'I'};

// ============================================================ menu cursor
inline constexpr FieldSpec kFieldMouse{{"field_1729", "n", "mouse"}, false};
inline constexpr ClassSpec kMouse{{"net/minecraft/class_312", "gfk", "net/minecraft/client/Mouse"}};
inline constexpr MethodSpec kMouseIsCursorLocked{{"method_1613", "h", "isCursorLocked"}, 0, 'Z'};
inline constexpr MethodSpec kMouseLockCursor{{"method_1612", "i", "lockCursor"}, 0, 'V'};
inline constexpr MethodSpec kMouseUnlockCursor{{"method_1610", "j", "unlockCursor"}, 0, 'V'};

} // namespace vp::mc

