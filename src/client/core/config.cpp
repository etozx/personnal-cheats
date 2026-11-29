#include "client/core/config.h"

#include "client/modules/module.h"
#include "shared/log.h"

#include <windows.h>
#include <shlobj.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace vp::client {
namespace {

std::string configPath() {
    char buffer[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buffer))) {
        const std::string dir = std::string(buffer) + "\\Vesper";
        CreateDirectoryA(dir.c_str(), nullptr);
        return dir + "\\config.ini";
    }
    return "vesper.ini";
}

bool readBool(const char* value) { return value && (value[0] == '1' || value[0] == 't' || value[0] == 'T'); }

} // namespace

Settings& settings() {
    static Settings instance;
    return instance;
}

void loadConfig() {
    const std::string path = configPath();
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "r") != 0 || !file) {
        vp::logf("[config] no config at %s, using defaults", path.c_str());
        return;
    }

    Settings& s = settings();
    char line[512];
    while (fgets(line, sizeof(line), file)) {
        char* equals = strchr(line, '=');
        if (!equals) {
            continue;
        }
        *equals = '\0';
        const char* key = line;
        const char* value = equals + 1;

        auto is = [&](const char* name) { return std::strcmp(key, name) == 0; };

        if (is("esp.enabled")) s.espEnabled = readBool(value);
        else if (is("esp.players")) s.espPlayers = readBool(value);
        else if (is("esp.items")) s.espItems = readBool(value);
        else if (is("esp.boxes")) s.espBoxes = readBool(value);
        else if (is("esp.tracers")) s.espTracers = readBool(value);
        else if (is("esp.health")) s.espHealth = readBool(value);
        else if (is("esp.names")) s.espNames = readBool(value);
        else if (is("esp.distance")) s.espDistance = readBool(value);
        else if (is("esp.throughWalls")) s.espThroughWalls = readBool(value);
        else if (is("esp.maxDistance")) s.espMaxDistance = static_cast<float>(atof(value));
        else if (is("esp.boxWidth")) s.espBoxWidth = static_cast<float>(atof(value));
        else if (is("freecam.enabled")) s.freecamEnabled = readBool(value);
        else if (is("freecam.speed")) s.freecamSpeed = static_cast<float>(atof(value));
        else if (is("freecam.clamp")) s.freecamClamp = readBool(value);
        else if (is("totem.enabled")) s.autoTotemEnabled = readBool(value);
        else if (is("totem.delay")) s.autoTotemDelay = atoi(value);
        else if (is("totem.health")) s.autoTotemHealth = static_cast<float>(atof(value));
        else if (is("finder.enabled")) s.finderEnabled = readBool(value);
        else if (is("finder.maxDistance")) s.finderMaxDistance = static_cast<float>(atof(value));
        else if (is("finder.beams")) s.finderBeams = readBool(value);
        else if (is("finder.dropped")) s.finderDropped = readBool(value);
        else if (is("finder.containers")) s.finderContainers = readBool(value);
        else if (is("finder.storage")) s.finderStorage = readBool(value);
        else if (is("finder.frames")) s.finderFrames = readBool(value);
        else if (is("finder.stands")) s.finderStands = readBool(value);
        else if (is("finder.boxes")) s.finderBoxes = readBool(value);
        else if (is("finder.tracers")) s.finderTracers = readBool(value);
        else if (is("finder.panel")) s.finderPanel = readBool(value);
        else if (is("finder.filter")) {
            std::string filter(value);
            while (!filter.empty() && (filter.back() == '\n' || filter.back() == '\r')) {
                filter.pop_back();
            }
            snprintf(s.finderFilter, sizeof(s.finderFilter), "%s", filter.c_str());
        }
        else if (is("hider.enabled")) s.nameHiderEnabled = readBool(value);
        else if (is("hider.ownName")) s.nameHiderOwnName = readBool(value);
        else if (is("afk.enabled")) s.afkEnabled = readBool(value);
        else if (is("afk.swingInterval")) s.afkSwingInterval = atoi(value);
        else if (is("afk.jump")) s.afkJump = readBool(value);
        else if (is("afk.jitter")) s.afkJitter = readBool(value);
        else if (is("afk.forward")) s.afkForward = readBool(value);
        else if (is("ui.accent")) s.accentIndex = atoi(value);
        else if (is("ui.classicMenu")) s.classicMenu = readBool(value);
        else if (is("overlay.draw")) s.overlayDraw = readBool(value);
        else if (is("ui.scale")) s.menuScale = static_cast<float>(atof(value));
        else if (is("ui.profiler")) s.profilerVisible = readBool(value);
        else if (is("lock.allow")) {
            std::string list(value);
            while (!list.empty() && (list.back() == '\n' || list.back() == '\r')) list.pop_back();
            ModuleManager::instance().setAllowlist(list);
        }
        else if (std::strncmp(key, "bind.", 5) == 0) ModuleManager::instance().setBind(key + 5, atoi(value));
        else if (is("autotool.enabled")) s.autoToolEnabled = readBool(value);
        else if (is("autotool.switchBack")) s.autoToolSwitchBack = readBool(value);
        else if (is("autotool.delay")) s.autoToolDelay = atoi(value);
        else if (is("fastplace.interval")) s.fastPlaceInterval = atoi(value);
        else if (is("fastplace.enabled")) s.fastPlaceEnabled = readBool(value);
        else if (is("scaffold.enabled")) s.scaffoldEnabled = readBool(value);
        else if (is("scaffold.swing")) s.scaffoldSwing = readBool(value);
        else if (is("nofall.enabled")) s.nofallEnabled = readBool(value);
        else if (is("nofall.guardElytra")) s.nofallGuardElytra = readBool(value);
        else if (is("nofall.onlyDescending")) s.nofallOnlyDescending = readBool(value);
        else if (is("nofall.minFall")) s.nofallMinFall = static_cast<float>(atof(value));
        else if (is("mace.enabled")) s.maceEnabled = readBool(value);
        else if (is("mace.slot")) s.maceSlot = atoi(value);
        else if (is("mace.range")) s.maceRange = static_cast<float>(atof(value));
        else if (is("mace.minFall")) s.maceMinFall = static_cast<float>(atof(value));
        else if (is("mace.restore")) s.maceRestore = readBool(value);
        else if (is("flight.enabled")) s.flightEnabled = readBool(value);
        else if (is("schematic.enabled")) s.schematicEnabled = readBool(value);
        else if (is("blockesp.enabled")) s.blockEspEnabled = readBool(value);
        else if (is("blockesp.range")) s.blockEspRange = static_cast<float>(atof(value));
        else if (is("blockesp.focus")) s.blockEspFocus = static_cast<float>(atof(value));
        else if (is("blockesp.maxBoxes")) s.blockEspMaxBoxes = atoi(value);
        else if (is("blockesp.maxTracers")) s.blockEspMaxTracers = atoi(value);
        else if (is("blockesp.maxLabels")) s.blockEspMaxLabels = atoi(value);
        else if (is("blockesp.fill")) s.blockEspFill = static_cast<float>(atof(value));
        else if (is("blockesp.tracers")) s.blockEspTracers = readBool(value);
        else if (is("blockesp.labels")) s.blockEspLabels = readBool(value);
        else if (is("blockesp.storage")) s.blockEspStorage = readBool(value);
        else if (is("blockesp.storageChunks")) s.blockEspStorageChunks = atoi(value);
        else if (is("blockesp.chests")) s.blockEspChests = readBool(value);
        else if (is("blockesp.hoppers")) s.blockEspHoppers = readBool(value);
        else if (is("blockesp.shulkers")) s.blockEspShulkers = readBool(value);
        else if (is("blockesp.stands")) s.blockEspStands = readBool(value);
        else if (is("xray.enabled")) s.xrayEnabled = readBool(value);
        else if (is("xray.range")) s.xrayRange = static_cast<float>(atof(value));
        else if (is("xray.fill")) s.xrayFill = static_cast<float>(atof(value));
        else if (is("xray.cave")) s.xrayCave = readBool(value);
        else if (is("xray.list")) snprintf(s.xrayList, sizeof(s.xrayList), "%s", value);
        else if (is("basefinder.enabled")) s.baseFinderEnabled = readBool(value);
        else if (is("basefinder.chunks")) s.baseFinderChunks = atoi(value);
        else if (is("basefinder.threshold")) s.baseFinderThreshold = atoi(value);
        else if (is("basefinder.loose")) s.baseFinderLoose = readBool(value);
        else if (is("basefinder.labels")) s.baseFinderLabels = readBool(value);
        else if (is("killaura.enabled")) s.killAuraEnabled = readBool(value);
        else if (is("killaura.range")) s.killAuraRange = static_cast<float>(atof(value));
        else if (is("killaura.cps")) s.killAuraCps = static_cast<float>(atof(value));
        else if (is("killaura.rotate")) s.killAuraRotate = readBool(value);
        else if (is("killaura.visible")) s.killAuraVisible = readBool(value);
        else if (is("killaura.swing")) s.killAuraSwing = readBool(value);
        else if (is("killaura.first")) s.killAuraTargetsFirst = readBool(value);
        else if (is("killaura.maxtargets")) s.killAuraMaxTargets = atoi(value);
        else if (is("killaura.sort")) s.killAuraSort = atoi(value);
        else if (is("rotation.step")) s.rotationStep = static_cast<float>(atof(value));
        else if (is("rotation.smooth")) s.rotationSmooth = readBool(value);
        else if (is("rotation.smoothAmount")) s.rotationSmoothAmount = static_cast<float>(atof(value));
        else if (is("aimassist.enabled")) s.aimAssistEnabled = readBool(value);
        else if (is("aimassist.range")) s.aimAssistRange = static_cast<float>(atof(value));
        else if (is("aimassist.fov")) s.aimAssistFov = static_cast<float>(atof(value));
        else if (is("aimassist.smooth")) s.aimAssistSmooth = static_cast<float>(atof(value));
        else if (is("aimassist.pitch")) s.aimAssistPitchScale = static_cast<float>(atof(value));
        else if (is("reach.enabled")) s.reachEnabled = readBool(value);
        else if (is("reach.distance")) s.reachDistance = static_cast<float>(atof(value));
        else if (is("reach.requireLook")) s.reachRequireLook = readBool(value);
        else if (is("reach.swing")) s.reachSwing = readBool(value);
        else if (is("spear.enabled")) s.spearEnabled = readBool(value);
        else if (is("spear.range")) s.spearRange = static_cast<float>(atof(value));
        else if (is("spear.restore")) s.spearRestore = readBool(value);
        else if (is("spear.items")) snprintf(s.spearItems, sizeof(s.spearItems), "%s", value);
        else if (is("autoarmor.enabled")) s.autoArmorEnabled = readBool(value);
        else if (is("autoarmor.delay")) s.autoArmorDelay = atoi(value);
        else if (is("autoarmor.onlyempty")) s.autoArmorOnlyEmpty = readBool(value);
        else if (is("lightfinder.enabled")) s.lightFinderEnabled = readBool(value);
        else if (is("lightfinder.chunks")) s.lightFinderChunks = atoi(value);
        else if (is("lightfinder.maxy")) s.lightFinderMaxY = atoi(value);
        else if (is("lightfinder.lavagap")) s.lightFinderLavaGap = atoi(value);
        else if (is("lightfinder.labels")) s.lightFinderLabels = readBool(value);
        else if (is("spawnerfinder.enabled")) s.spawnerFinderEnabled = readBool(value);
        else if (is("spawnerfinder.chunks")) s.spawnerFinderChunks = atoi(value);
        else if (is("amethystfinder.enabled")) s.amethystFinderEnabled = readBool(value);
        else if (is("amethystfinder.chunks")) s.amethystFinderChunks = atoi(value);
        else if (is("signfinder.enabled")) s.signFinderEnabled = readBool(value);
        else if (is("signfinder.chunks")) s.signFinderChunks = atoi(value);
        else if (is("signfinder.maxy")) s.signFinderMaxY = atoi(value);
        else if (is("trackerfinder.enabled")) s.trackerFinderEnabled = readBool(value);
        else if (is("trackerfinder.chunks")) s.trackerFinderChunks = atoi(value);
        else if (is("blockesp.list")) {
            std::string list(value);
            while (!list.empty() && (list.back() == '\n' || list.back() == '\r')) list.pop_back();
            snprintf(s.blockEspList, sizeof(s.blockEspList), "%s", list.c_str());
        }
        else if (is("flight.speed")) s.flightSpeed = static_cast<float>(atof(value));
    }
    fclose(file);
    vp::logf("[config] loaded %s", path.c_str());
}

void saveConfig() {
    const std::string path = configPath();
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "w") != 0 || !file) {
        vp::logf("[config] cannot write %s", path.c_str());
        return;
    }

    const Settings& s = settings();
    fprintf(file, "esp.enabled=%d\n", s.espEnabled);
    fprintf(file, "esp.players=%d\n", s.espPlayers);
    fprintf(file, "esp.items=%d\n", s.espItems);
    fprintf(file, "esp.boxes=%d\n", s.espBoxes);
    fprintf(file, "esp.tracers=%d\n", s.espTracers);
    fprintf(file, "esp.health=%d\n", s.espHealth);
    fprintf(file, "esp.names=%d\n", s.espNames);
    fprintf(file, "esp.distance=%d\n", s.espDistance);
    fprintf(file, "esp.throughWalls=%d\n", s.espThroughWalls);
    fprintf(file, "esp.maxDistance=%.1f\n", s.espMaxDistance);
    fprintf(file, "esp.boxWidth=%.2f\n", s.espBoxWidth);
    
    fprintf(file, "freecam.enabled=%d\n", s.freecamEnabled);
    fprintf(file, "freecam.speed=%.2f\n", s.freecamSpeed);
    fprintf(file, "freecam.clamp=%d\n", s.freecamClamp);
    
    fprintf(file, "totem.enabled=%d\n", s.autoTotemEnabled);
    fprintf(file, "totem.delay=%d\n", s.autoTotemDelay);
    fprintf(file, "totem.health=%.1f\n", s.autoTotemHealth);
    
    fprintf(file, "finder.enabled=%d\n", s.finderEnabled);
    fprintf(file, "finder.maxDistance=%.1f\n", s.finderMaxDistance);
    fprintf(file, "finder.beams=%d\n", s.finderBeams);
    fprintf(file, "finder.dropped=%d\n", s.finderDropped);
    fprintf(file, "finder.containers=%d\n", s.finderContainers);
    fprintf(file, "finder.storage=%d\n", s.finderStorage);
    fprintf(file, "finder.frames=%d\n", s.finderFrames);
    fprintf(file, "finder.stands=%d\n", s.finderStands);
    fprintf(file, "finder.boxes=%d\n", s.finderBoxes);
    fprintf(file, "finder.tracers=%d\n", s.finderTracers);
    fprintf(file, "finder.panel=%d\n", s.finderPanel);
    fprintf(file, "finder.filter=%s\n", s.finderFilter);
    
    fprintf(file, "hider.enabled=%d\n", s.nameHiderEnabled);
    fprintf(file, "hider.ownName=%d\n", s.nameHiderOwnName);
    
    fprintf(file, "afk.enabled=%d\n", s.afkEnabled);
    fprintf(file, "afk.swingInterval=%d\n", s.afkSwingInterval);
    fprintf(file, "afk.jump=%d\n", s.afkJump);
    fprintf(file, "afk.jitter=%d\n", s.afkJitter);
    fprintf(file, "afk.forward=%d\n", s.afkForward);
    
    fprintf(file, "ui.accent=%d\n", s.accentIndex);
    fprintf(file, "ui.classicMenu=%d\n", s.classicMenu);
    fprintf(file, "overlay.draw=%d\n", s.overlayDraw);
    fprintf(file, "ui.scale=%.2f\n", s.menuScale);
    fprintf(file, "ui.profiler=%d\n", s.profilerVisible);
    
    fprintf(file, "autotool.enabled=%d\n", s.autoToolEnabled);
    fprintf(file, "autotool.switchBack=%d\n", s.autoToolSwitchBack);
    fprintf(file, "autotool.delay=%d\n", s.autoToolDelay);
    
    fprintf(file, "fastplace.interval=%d\n", s.fastPlaceInterval);
    fprintf(file, "fastplace.enabled=%d\n", s.fastPlaceEnabled);
    
    fprintf(file, "scaffold.enabled=%d\n", s.scaffoldEnabled);
    fprintf(file, "scaffold.swing=%d\n", s.scaffoldSwing);
    fprintf(file, "nofall.enabled=%d\n", s.nofallEnabled);
    fprintf(file, "nofall.guardElytra=%d\n", s.nofallGuardElytra);
    fprintf(file, "nofall.onlyDescending=%d\n", s.nofallOnlyDescending);
    fprintf(file, "nofall.minFall=%.2f\n", s.nofallMinFall);
    fprintf(file, "mace.enabled=%d\n", s.maceEnabled);
    fprintf(file, "mace.slot=%d\n", s.maceSlot);
    fprintf(file, "mace.range=%.2f\n", s.maceRange);
    fprintf(file, "mace.minFall=%.2f\n", s.maceMinFall);
    fprintf(file, "mace.restore=%d\n", s.maceRestore);
    
    fprintf(file, "flight.enabled=%d\n", s.flightEnabled);
    fprintf(file, "flight.speed=%.2f\n", s.flightSpeed);
    
    fprintf(file, "schematic.enabled=%d\n", s.schematicEnabled);
    
    fprintf(file, "blockesp.enabled=%d\n", s.blockEspEnabled);
    fprintf(file, "blockesp.range=%.1f\n", s.blockEspRange);
    fprintf(file, "blockesp.focus=%.1f\n", s.blockEspFocus);
    fprintf(file, "blockesp.maxBoxes=%d\n", s.blockEspMaxBoxes);
    fprintf(file, "blockesp.maxTracers=%d\n", s.blockEspMaxTracers);
    fprintf(file, "blockesp.maxLabels=%d\n", s.blockEspMaxLabels);
    fprintf(file, "blockesp.fill=%.2f\n", s.blockEspFill);
    fprintf(file, "blockesp.tracers=%d\n", s.blockEspTracers);
    fprintf(file, "blockesp.labels=%d\n", s.blockEspLabels);
    fprintf(file, "blockesp.storage=%d\n", s.blockEspStorage);
    fprintf(file, "blockesp.storageChunks=%d\n", s.blockEspStorageChunks);
    fprintf(file, "blockesp.chests=%d\n", s.blockEspChests);
    fprintf(file, "blockesp.hoppers=%d\n", s.blockEspHoppers);
    fprintf(file, "blockesp.shulkers=%d\n", s.blockEspShulkers);
    fprintf(file, "blockesp.stands=%d\n", s.blockEspStands);
    fprintf(file, "blockesp.list=%s\n", s.blockEspList);
    fprintf(file, "xray.enabled=%d\n", s.xrayEnabled);
    fprintf(file, "xray.range=%.1f\n", s.xrayRange);
    fprintf(file, "xray.fill=%.2f\n", s.xrayFill);
    fprintf(file, "xray.cave=%d\n", s.xrayCave);
    fprintf(file, "xray.list=%s\n", s.xrayList);
    fprintf(file, "basefinder.enabled=%d\n", s.baseFinderEnabled);
    fprintf(file, "basefinder.chunks=%d\n", s.baseFinderChunks);
    fprintf(file, "basefinder.threshold=%d\n", s.baseFinderThreshold);
    fprintf(file, "basefinder.loose=%d\n", s.baseFinderLoose);
    fprintf(file, "basefinder.labels=%d\n", s.baseFinderLabels);
    fprintf(file, "killaura.enabled=%d\n", s.killAuraEnabled);
    fprintf(file, "killaura.range=%.1f\n", s.killAuraRange);
    fprintf(file, "killaura.cps=%.1f\n", s.killAuraCps);
    fprintf(file, "killaura.rotate=%d\n", s.killAuraRotate);
    fprintf(file, "killaura.visible=%d\n", s.killAuraVisible);
    fprintf(file, "killaura.swing=%d\n", s.killAuraSwing);
    fprintf(file, "killaura.first=%d\n", s.killAuraTargetsFirst);
    fprintf(file, "killaura.maxtargets=%d\n", s.killAuraMaxTargets);
    fprintf(file, "killaura.sort=%d\n", s.killAuraSort);
    fprintf(file, "rotation.step=%.2f\n", s.rotationStep);
    fprintf(file, "rotation.smooth=%d\n", s.rotationSmooth);
    fprintf(file, "rotation.smoothAmount=%.2f\n", s.rotationSmoothAmount);
    fprintf(file, "aimassist.enabled=%d\n", s.aimAssistEnabled);
    fprintf(file, "aimassist.range=%.1f\n", s.aimAssistRange);
    fprintf(file, "aimassist.fov=%.1f\n", s.aimAssistFov);
    fprintf(file, "aimassist.smooth=%.2f\n", s.aimAssistSmooth);
    fprintf(file, "aimassist.pitch=%.2f\n", s.aimAssistPitchScale);
    fprintf(file, "reach.enabled=%d\n", s.reachEnabled);
    fprintf(file, "reach.distance=%.2f\n", s.reachDistance);
    fprintf(file, "reach.requireLook=%d\n", s.reachRequireLook);
    fprintf(file, "reach.swing=%d\n", s.reachSwing);
    fprintf(file, "spear.enabled=%d\n", s.spearEnabled);
    fprintf(file, "spear.range=%.1f\n", s.spearRange);
    fprintf(file, "spear.restore=%d\n", s.spearRestore);
    fprintf(file, "spear.items=%s\n", s.spearItems);
    fprintf(file, "autoarmor.enabled=%d\n", s.autoArmorEnabled);
    fprintf(file, "autoarmor.delay=%d\n", s.autoArmorDelay);
    fprintf(file, "autoarmor.onlyempty=%d\n", s.autoArmorOnlyEmpty);
    fprintf(file, "lightfinder.enabled=%d\n", s.lightFinderEnabled);
    fprintf(file, "lightfinder.chunks=%d\n", s.lightFinderChunks);
    fprintf(file, "lightfinder.maxy=%d\n", s.lightFinderMaxY);
    fprintf(file, "lightfinder.lavagap=%d\n", s.lightFinderLavaGap);
    fprintf(file, "lightfinder.labels=%d\n", s.lightFinderLabels);
    fprintf(file, "spawnerfinder.enabled=%d\n", s.spawnerFinderEnabled);
    fprintf(file, "spawnerfinder.chunks=%d\n", s.spawnerFinderChunks);
    fprintf(file, "amethystfinder.enabled=%d\n", s.amethystFinderEnabled);
    fprintf(file, "amethystfinder.chunks=%d\n", s.amethystFinderChunks);
    fprintf(file, "signfinder.enabled=%d\n", s.signFinderEnabled);
    fprintf(file, "signfinder.chunks=%d\n", s.signFinderChunks);
    fprintf(file, "signfinder.maxy=%d\n", s.signFinderMaxY);
    fprintf(file, "trackerfinder.enabled=%d\n", s.trackerFinderEnabled);
    fprintf(file, "trackerfinder.chunks=%d\n", s.trackerFinderChunks);

    ModuleManager::instance().writeBinds(file);
    fclose(file);
    vp::logf("[config] saved config");
}

} // namespace vp::client

