#pragma once

namespace vp::client {

// Global persistence structure mapped to %LOCALAPPDATA%\Vesper\config.ini.
struct Settings {
    // Visual Tracking Matrix
    bool espEnabled = true;
    bool espPlayers = true;
    bool espItems = false;
    bool espBoxes = true;
    bool espTracers = true;
    bool espHealth = true;
    bool espNames = true;
    bool espDistance = true;
    bool espThroughWalls = true;
    float espMaxDistance = 128.0f;
    float espBoxWidth = 1.0f;

    // Viewport Uncoupling Utility
    bool freecamEnabled = false;
    float freecamSpeed = 1.0f;
    bool freecamClamp = true;
    bool freecamScrollSpeed = true;
    bool smoothCam = true;
    float smoothCamAmount = 0.45f;

    // Automated Core Logic
    bool autoTotemEnabled = true;
    int autoTotemDelay = 3;
    float autoTotemHealth = 20.0f;

    // Spatial Node Analysis (Finder Array)
    bool finderEnabled = true;
    float finderMaxDistance = 96.0f;
    bool finderBeams = true;
    bool finderDropped = true;     
    bool finderContainers = true;  
    bool finderFrames = true;      
    bool finderStands = true;      
    bool finderBoxes = true;
    bool finderTracers = true;
    bool finderStorage = true;     
    bool finderPanel = true;       
    char finderFilter[256] = "diamond,netherite,elytra,totem,shulker_box,enchanted_golden_apple";

    // Alternative Structural Elements
    bool nameHiderEnabled = false;
    bool nameHiderOwnName = true;

    // Cycle Loop Simulation
    bool afkEnabled = false;
    int afkSwingInterval = 40;
    bool afkJump = false;
    bool afkJitter = true;
    bool afkForward = false;

    // Player Interaction Utilities
    bool autoToolEnabled = false;
    bool autoToolSwitchBack = true;
    int autoToolDelay = 0;          
    bool fastPlaceEnabled = false;
    int fastPlaceInterval = 1;      
    bool scaffoldEnabled = false;
    bool scaffoldSwing = true;

    // Fall Damage Suppression (NoFall)
    bool nofallEnabled = false;
    bool nofallGuardElytra = true;
    bool nofallOnlyDescending = true;
    float nofallMinFall = 2.9f;

    // Mace Smash (MaceSmash)
    bool maceEnabled = false;
    int maceSlot = 1;
    float maceRange = 3.0f;
    float maceMinFall = 1.6f;
    bool maceRestore = true;

    // Graphical Render Vectors
    bool schematicEnabled = false;

    // Structural Raycast Grid (Block ESP)
    bool blockEspEnabled = true;   // stays on; "Auto search storage" is the opt-in
    float blockEspRange = 32.0f;
    float blockEspFocus = 24.0f;   // boxes beyond this are not drawn
    int blockEspMaxBoxes = 96;
    int blockEspMaxTracers = 8;
    int blockEspMaxLabels = 5;
    float blockEspFill = 0.18f;
    bool blockEspTracers = false;
    bool blockEspLabels = true;
    char blockEspList[256] = "diamond_ore,deepslate_diamond_ore,ancient_debris,spawner";
    bool blockEspStorage = false;        // auto search storage (off until turned on)
    int blockEspStorageChunks = 12;      // radius in chunks, up to your render distance
    bool blockEspChests = true;          // chests, trapped chests, barrels
    bool blockEspHoppers = true;
    bool blockEspShulkers = true;        // shulker boxes + ender chests
    bool blockEspStands = true;          // armor stands

    // Structural Raycast Grid (XRay)
    bool xrayEnabled = false;
    float xrayRange = 48.0f;
    float xrayFill = 0.22f;
    bool xrayCave = false;
    char xrayList[512] = "diamond_ore,deepslate_diamond_ore,ancient_debris,emerald_ore,deepslate_emerald_ore,gold_ore,deepslate_gold_ore,iron_ore,deepslate_iron_ore,redstone_ore,deepslate_redstone_ore,lapis_ore,deepslate_lapis_ore,copper_ore,deepslate_copper_ore,coal_ore,deepslate_coal_ore,nether_quartz_ore,nether_gold_ore,amethyst_cluster,spawner";

    // Chunk Evidence Scoring (BaseFinder)
    bool baseFinderEnabled = false;
    int baseFinderChunks = 8;
    int baseFinderThreshold = 25;
    bool baseFinderLoose = false;
    bool baseFinderLabels = true;

    // Melee Automation (KillAura)
    bool killAuraEnabled = false;
    float killAuraRange = 3.0f;
    float killAuraCps = 9.0f;
    bool killAuraRotate = true;
    bool killAuraVisible = false;
    bool killAuraSwing = true;
    bool killAuraTargetsFirst = true;
    int killAuraMaxTargets = 1;
    int killAuraSort = 0;
    float rotationStep = 0.15f;
    bool rotationSmooth = true;
    float rotationSmoothAmount = 0.45f;

    // Aim Smoothing (AimAssist)
    bool aimAssistEnabled = false;
    float aimAssistRange = 4.5f;
    float aimAssistFov = 90.0f;
    float aimAssistSmooth = 0.35f;
    float aimAssistPitchScale = 0.6f;
    int aimAssistKey = 2;
    bool aimAssistHold = true;
    float aimAssistLockSmooth = 0.8f;
    bool reachEnabled = false;
    float reachDistance = 3.0f;
    bool reachRequireLook = true;
    bool reachSwing = true;

    // Weapon Slot Holding (SpearMacro)
    bool spearEnabled = false;
    float spearRange = 4.4f;
    float spearMinRange = 2.2f;
    bool spearAutoAttack = true;
    bool spearSprintJump = true;
    bool spearRestore = true;
    char spearItems[256] = "trident,netherite_sword,diamond_sword,iron_sword,stone_sword,wooden_sword,golden_sword";

    // Armour Equipping (AutoArmor)
    bool autoArmorEnabled = false;
    int autoArmorDelay = 4;
    bool autoArmorOnlyEmpty = false;

    // Underground Evidence Detectors
    bool lightFinderEnabled = false;
    int lightFinderChunks = 6;
    int lightFinderMaxY = 55;
    int lightFinderLavaGap = 3;
    bool lightFinderLabels = true;
    bool spawnerFinderEnabled = false;
    int spawnerFinderChunks = 8;
    bool amethystFinderEnabled = false;
    int amethystFinderChunks = 6;
    bool signFinderEnabled = false;
    int signFinderChunks = 8;
    int signFinderMaxY = 70;
    bool trackerFinderEnabled = false;
    int trackerFinderChunks = 10;

    // Coordinate Vector Modifiers (Flight)
    bool flightEnabled = false;
    float flightSpeed = 0.42f;  

    // Graphical Interface Rendering Geometry
    bool menuVisible = false;
    bool profilerVisible = false;
    bool classicMenu = false;
    float menuScale = 1.0f;
    int accentIndex = 0;

    // Master switch for the ImGui overlay draw path. Off keeps the DLL loaded
    // and modules ticking but skips every per-frame GL call from the overlay,
    // so drivers that crash mid-swap on this machine stop crashing. Used as a
    // workaround for Intel iGPU + ig9icd64 taking the game down silently.
    bool overlayDraw = true;
};

Settings& settings();

void loadConfig();
void saveConfig();

} // namespace vp::client

