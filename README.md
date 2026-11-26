# Vesper

An external-then-injected Minecraft **1.21.11 (Fabric)** client written in C++20: a small injector UI plus a
DLL that paints an ImGui overlay and drives gameplay through JNI/JVMTI.

Built for single-player worlds and private test servers. It never builds or sends its own packets - every
action reuses a packet the vanilla client already sends, and everything that mutates the world is issued at
the first instruction of a game tick (see *Tick accuracy*).

---

## Build

Requirements: Windows 10/11 x64, CMake >= 3.20 and any C++20 toolchain (kits are already vendored for MinGW).

```bat
build.bat
```

`build.bat` points CMake at the portable MinGW-w64 under `C:\Users\DavidSharp\vesper-tools\mingw64`
(kept outside this folder because the project path contains a space, which breaks GCC's linker arguments)
and builds with Ninja. With another toolchain just configure normally:

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Outputs:

| file | what it is |
| --- | --- |
| `strata.exe` | standalone launcher: builds a Strata version, starts the game and injects the client |
| `build/bin/vesper-injector.exe` | the tiny loader window (one INJECT button) |
| `build/bin/vesper-client.dll` | the client that gets mapped into the JVM process |
| `build/bin/menu-preview.exe` | dev-only: renders the real in-game menu over a still backdrop |

`imgui` (v1.91.9b) and `minhook` are vendored under `third_party/`; JNI/JVMTI headers live in
`third_party/jni` so no JDK install is needed. If `JAVA_HOME` points at a real JDK its headers win.

## Usage

1. Start Minecraft 1.21.11 (Fabric) and get in-world.
2. Run `build/bin/vesper-injector.exe`.
3. Press **INJECT**. The loader finds the `javaw.exe` that owns the "Minecraft" window, enables
   `SeDebugPrivilege`, and `LoadLibraryW`s the DLL that sits next to the executable.
4. **PAGE DOWN** toggles the menu in game, **DELETE** unloads the client (hooks removed, menu gone, DLL stays
   resident until the game exits). The injector window itself closes with the round X or Escape; its
   **settings** tab shows the DLL path and opens the log folder.

Freecam is driven with WASD / SPACE / SHIFT / arrow keys and does not move the player entity, only the camera.

Config is written to `%LOCALAPPDATA%\Vesper\config.ini`; logs go to
`%LOCALAPPDATA%\Vesper\injector.log` and `%LOCALAPPDATA%\Vesper\client.log`.

For UI work without a game running, set `VESPER_FORCE_PHASE` to `1` (scanning), `2` (injecting), `3` (loaded)
or `4` (failed) before starting the injector: it draws that phase with sample status text and never touches a
process. It only affects drawing.

## Strata launcher

`Strata.bat` (or `build\bin\strata.exe`) is a standalone launcher, not a helper for the official one: it owns
the whole start-up path and hands you a running game with the client already inside it.

1. **PLAY** builds the launch plan from the real version JSON (Fabric profile merged over 1.21.11), extracts
the native jars, assembles the classpath and starts `javaw.exe` itself.
2. Once the JVM is up it maps `vesper-client.dll` into the exact process it started - no window-hunting.
3. **STOP** terminates that process again, and the launcher returns to idle when you quit the game yourself.

**The modified version.** Every installation is a real version folder, `versions/strata-1.21.11`, with its own
JSON inheriting the Fabric profile and a copy of the client jar - the same trick Fabric's installer uses. It
therefore also shows up in the official launcher's version list, and can be removed from the Installations
screen (which deletes only that folder).

**Isolated mods, shared worlds.** Each installation plays in `.minecraft/strata/strata-1.21.11`, which has its
own `mods/` and `config/`, so a mods folder built for another version cannot break it. `saves`,
`resourcepacks`, `shaderpacks` and `screenshots` are directory junctions back to `.minecraft`, so your worlds
and packs are the same files, not copies.

**Java 21.** The game is built for Java 21; on Java 25 it dies silently right after GL init. Strata prefers its
own runtime in `%APPDATA%\Strata\jre` (Temurin 21) and downloads it on first launch when nothing suitable is
installed, then falls back to `.minecraft\jre`, `JAVA_HOME` and PATH. Set an explicit runtime in Settings to
override.

**Account.** Out of the box the launcher reads the name and UUID (never a token) from the official launcher's
account file and starts an **offline session**: single-player works, online servers do not.

For online servers (Donut SMP and everything else in online mode) Strata signs in with Microsoft:
MSA device code -> Xbox Live -> XSTS -> `login_with_xbox` -> profile, and launches with the real session token
(`src/strata/auth.cpp`). Lunar does the same chain; the only difference is which app id it authenticates with.

Microsoft requires that app id to belong to a registered application, so:

1. portal.azure.com -> **App registrations** -> New registration.
2. Supported account types: *Personal Microsoft accounts*.
3. Platform: **Mobile and desktop applications**, and enable **Allow public client flows**.
4. Copy the **Application (client) ID** into Settings -> *Microsoft client ID*, then press **SIGN IN** and enter
the code at `microsoft.com/link`.

No password is ever requested or stored by Strata; the Minecraft session token lives in
`%APPDATA%\Strata\settings.json` and is dropped when it expires or when you sign out.

`strata.exe --signin` runs the same flow from a terminal and prints the code.

Settings (player name, heap, Java path, inject on/off) live in `%APPDATA%\Strata\settings.json`; the game's
stdout/stderr goes to `%APPDATA%\Strata\game.log`, which the failure panel points at.

Diagnostics, mostly for development:

```bat
strata.exe --probe --full     :: print the resolved plan and full command line
strata.exe --launch           :: spawn, inject, wait, stop (headless harness)
set STRATA_SCREEN=installations && strata.exe   :: open on a given screen for screenshots
```

## Features

| module | notes |
| --- | --- |
| ESP | 2D boxes with a soft gradient, corner ticks, distance and health, tracer lines, nametags |
| See-through-blocks | downsamples `Framebuffer.depthAttachment` and tests the player's depth; falls back to always-visible when the readback looks wrong |
| Freecam | a second breakpoint on `Camera.update` forces an early return, then the camera position/rotation is written each frame |
| Auto totem | swaps the offhand with a totem via `MinecraftClient.interactionManager.clickSlot`, only when the offhand is empty and the slot screen is idle |
| Lost-stuff finder | scans dropped items and recently-seen inventory, lists anything flagged as valuable in the HUD |
| Username hider | deterministic frosted "censor" pills drawn over nametags (and inside ESP labels) |
| AFK farm | keeps the player fed/attacking within the vanilla packet rules, one action per tick |

UI: the menu deliberately does not look like Minecraft - rounded corners everywhere, a real gaussian
backdrop blur of the framebuffer, layered shadows and animated micro-interactions.

### Cherry theme

The enhancer menu is a cherry theme: graphite panels over a **desaturated** blur of the game, with one
saturated blossom red (#C42A2A / #C42A42 accent, blossom pink highlights) and slow drifting petals. The
blur shader drains saturation to 15% and cools the frame towards near-black, so the crimson is the only
saturated thing on screen - the same read as the reference photos.

Palette lives in `src/shared/ui/theme.h`: `kVoid`, `kPanel`, `kPanelSoft` (graphite), `kAccent` (cherry),
`kAccentAlt` (blossom), `kAccentPink` (petal), plus muted sage/amber for state. The Settings tab offers
cherry / petal / oxblood / blossom accents.

`menu-preview.exe` draws the real `menu::draw` with stubbed feature state over `assets/cherry.bmp`, so the
menu can be opened, clicked and screenshotted without a game session:

```bat
build\bin\menu-preview.exe
```

The launcher uses the same cherry language (crimson PLAY, cherry hero art); the injector keeps its own
violet shader because it predates Strata.

The injector is built like a small launcher: borderless rounded window, icon rail (loader / settings), a hero
card with the wordmark and the four injection stages, session rows for the detected game, a tip strip, and a
right-hand panel that shows the client state and the single INJECT button. Everything is drawn on top of a
live aurora shader.

There is no module list in the injector: the client does not expose module state, so the loader only shows
what it can actually observe (process, injection phase, keybinds, paths).

## How it works

* `JNI_GetCreatedJavaVMs` finds the JVM already inside the game process, `AttachCurrentThreadAsDaemon`
  gives us a `JNIEnv`, `JavaVM::GetEnv(JVMTI_VERSION_1_2)` gives a `jvmtiEnv`.
* Symbols are resolved at runtime from the real 1.21.11 mappings: intermediary ids first (what Fabric runs
  in production), official obfuscated names as a fallback. Names and descriptors come from
  `java.lang.reflect`, signatures from the referenced types, and matching is by name + parameter count +
  return kind - so nothing depends on hardcoded descriptors or a specific mapping namespace.
* `MinHook` issues a `wglSwapBuffers` detour for the overlay and subclasses the window for input. The detour
  presents first and draws afterwards, so no overlay GL command runs while the driver is inside the present.
* Classes and members are resolved with JVMTI (`GetLoadedClasses`, `GetClassMethods`); member ids never go
  through reflection, which used to look up perfectly valid methods with the wrong thread's `JNIEnv` and fail
  with `NoSuchMethodError`.
  ImGui is fed directly from the game's GL context, so no second window or shared texture is involved.
* Tick hook: a JVMTI `Breakpoint` on `MinecraftClient.tick` (intermediary `method_1574`). All module logic
  runs inside that callback, i.e. at the very first instruction of the tick, which is the most
  packet-consistent moment available. Partial-tick values are reset first.
* If the JVM refuses breakpoints, the client logs it and runs tick logic from the render frame instead -
  same features, weaker timing guarantee.

## Limitations

* Targets **1.21.11 only**; ids are resolved per mapping namespace and are not maintained across versions.
* Single-player and private test servers. Nothing here is written to survive an anticheat, and no packet
  is fabricated or duplicated.
* Built and linked with MinGW-w64 GCC 16.2.0 / CMake 4.5.1. Launching, injection and symbol resolution are
  verified against a live 1.21.11 Fabric install; the features themselves (ESP, totem, finder, freecam) have
  only been checked against the title screen, because reaching a world needs a Minecraft session.
* The overlay needs a GL 3.2+ context (Minecraft 1.21 always has one).
* Overlay drawing starts only once a world is loaded. On this machine's Intel driver (`ig9icd64.dll`) any GL
  work from the overlay while the title screen was on screen crashed Minecraft inside `wglSwapBuffers` after
  30-60 s; the Java-side client (tick, snapshot, modules) runs from injection onwards either way.
* Strata launches with an offline session (no Microsoft sign-in), the window is a fixed 1280x800 layout, and it
expects the base version to be installed already - if a library or asset is missing it says which file and asks
you to run the official launcher once for that version.

## Layout

```
src/strata/          launcher: version profiles, launch plan, java spawn, injection, UI
src/injector/        window, aurora background, INJECT button, DLL mapping
src/shared/          log, math, GL loader, shader, framebuffer, blur, aurora, depth, theme, widgets
src/client/core/     mappings, jvm (attach + reflection resolution), game snapshot, tick hook, hooks, config
src/client/features/ esp, freecam, auto totem, finder, censor pills, afk farm
src/client/ui/       menu, hud
```
