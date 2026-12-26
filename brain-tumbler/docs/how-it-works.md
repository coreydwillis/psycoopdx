# How the Launcher Works

This page is for the curious. It explains exactly what Brain Tumbler changes, where, and how. If you just want to play, the [main README](../README.md) is all you need.

## Contents

- [Overview](#overview)
- [Settings Files](#settings-files)
- [Display and Graphics Quality](#display-and-graphics-quality)
- [Camera and Controls](#camera-and-controls)
- [Finding Your Game](#finding-your-game)
- [Gameplay Options](#gameplay-options)
- [Original Game Fixes](#original-game-fixes)
- [Compatibility Fixes](#compatibility-fixes)
- [The Graphics Enhancer](#the-graphics-enhancer)
- [Online Player Count](#online-player-count)
- [Automatic Updates](#automatic-updates)
- [Flatpak Sandbox](#flatpak-sandbox)
- [Multiplayer and Nebula](#multiplayer-and-nebula)

---

## Overview

The launcher is three native apps that share one design and the same settings model:

| Platform | Technology | Source |
| :--- | :--- | :--- |
| Linux | Python, GTK4, libadwaita (Flatpak, `.deb`, Arch `.pkg.tar.zst`) | `brain_tumbler/` |
| macOS | SwiftUI, single self-contained app (no Python) | `platforms/macos/` |
| Windows | C# Fluent WinForms on .NET Framework 4, plus a single-file Setup installer | `platforms/windows/` |

Each app does four things:

1. Reads and writes the game's own `DisplaySettings.ini` and player profile `.ini` files.
2. Starts the game with the right environment variables, controller mappings, arguments, and compatibility settings.
3. Optionally loads a small native **graphics enhancer** library into the game (and on Windows, an optional 32-bit `xinput1_3.dll` controller proxy).
4. Checks GitHub Releases for launcher updates.

## Settings Files

### Launcher config

The launcher's own choices are saved in `config.json`:

| Platform | Location |
| :--- | :--- |
| Linux | `$XDG_CONFIG_HOME/brain-tumbler/config.json` (usually `~/.config/...`) |
| macOS | `~/Library/Application Support/BrainTumbler/config.json` |
| Windows | `%APPDATA%\BrainTumbler\config.json` |

It stores the game folder, video driver choice, gamescope toggle, extra launch arguments, and the `fixes`, `gameplay`, `controls`, and `enhanced_graphics` sections. The file is written beside the old one and swapped in, so a crash can't leave half of it. [Multiplayer](../../README.md) reads this file to inherit your fixes.

### DisplaySettings.ini

This is the game's own display config.

| Platform | Where the launcher writes it |
| :--- | :--- |
| Linux | `~/.local/share/Psychonauts/DisplaySettings.ini`, plus a mirror copy in the game folder (`<game>/game/` or `<game>/`). Override with `PSYCHONAUTS_INI_PATH`. |
| Windows | `<game>\DisplaySettings.ini` when a valid game folder is set, otherwise `%APPDATA%\Psychonauts\DisplaySettings.ini`. |
| macOS | `Psychonauts.app/DisplaySettings.ini` (where the GOG build keeps it), plus any existing copies in `Contents/`, `Contents/Resources/`, or `~/Library/Application Support/Psychonauts/`. When reading, the newest copy wins. |

The `[DisplaySettings]` section is rewritten in full on every save. Profile and display files are edited in place. No backups are made, because only settings values change.

## Display and Graphics Quality

| Launcher option | `DisplaySettings.ini` key | Default |
| :--- | :--- | :--- |
| Resolution | `ScreenWidth`, `ScreenHeight` | your screen's size (1920x1080, or 1280x800 on macOS, if it can't be read) |
| Fullscreen | `FullScreen` | on |
| Vertical Sync | `VSync` | off (reduces mouse lag) |
| Gamma Correction | `GammaCorrection` (0.5 to 2.0) | 1.0 |
| Anti-Aliasing | `FSAA` | on |
| Full-Screen Effects | `FSFX` | on |
| Advanced Shading | `AdvancedShading` | on |
| Shadows | `Shadows` | on |

Presets are 720p, 1280x800, 1080p, 1440p, and 4K, or any custom size of at least 640x480.

On Linux, the launcher uses the screen it opens on and allows for desktop scaling, so a 4K screen at 145% is still 3840x2160. Versions up to 2.0.0-rc.3 rounded the scaling up and picked sizes such as 5296x2980. The launcher replaces a size like that once and keeps any you choose afterwards. The code is in `brain_tumbler/core/screen.py`.

## Camera and Controls

### Profile files

*Psychonauts* stores camera and button settings per player profile in `.ini` files. The launcher finds every profile `.ini` under the game's `Profiles` folders (and `WorkResource\SAVEDGAMES` and `%APPDATA%\Psychonauts\Profiles` on Windows) and patches all of them, so every profile gets the same settings.

Patching is careful:

- Comments, line endings, and unrelated keys are preserved.
- Missing keys are added to the end of their section.
- On first run, the launcher starts from the button bindings in your newest profile, so it doesn't replace your own.
- Files are only rewritten if something actually changed.

On Linux, profiles are also re-checked while the game runs (every 3 seconds) and when the launcher window regains focus. A profile you create in-game picks up your settings right away. macOS uses a profile file watcher for the same purpose.

### Keys written

| Launcher option | Profile key | Default |
| :--- | :--- | :--- |
| Horizontal look direction | `[Global] InvertCamHoriz` | modern |
| Vertical look direction | `[Global] InvertCamVert` | modern |
| First-person vertical look | `[Global] InvertFPCam` | |
| Auto-Center Camera Behind Raz | `[Global] SmartCamera` | off |
| Auto-Level Camera Pitch | `[Global] CameraAltitudeDampening` | off |
| Controller Rumble | `[Global] EnableRumble` | on |
| Mouse Sensitivity | `[Global] MouseSensitivity` (0.10 to 2.00) | 0.50 |
| Controller Deadzone | `[Global] JoystickDeadzone` (0.05 to 0.40) | 0.15 |
| Button bindings | `[Input] <Action>` (keyboard) and `<Action>_Alt` (gamepad) | Modern PC / Modern Controller |

> **Note:** In *Psychonauts*, `InvertCam*=true` actually means the **modern, non-inverted** camera. The launcher's labels describe the result, not the raw key.

**Infinite camera spin fix:** with modern XInput controllers, the game can read a resting trigger or stick as constant input and spin the camera forever. The fix maps `LookUp_Alt`/`LookDown_Alt` to `JoyRotY` and `LookLeft_Alt`/`LookRight_Alt` to `JoyRotX`. It's on by default.

### Layouts

17 actions can be bound: the four movement directions, Jump, Attack, Use, Cancel, Lock-On/Float, First Person, PSI Power 1 to 3, Inventory, PSI Powers menu, Stats, and Journal.

| Layout | Highlights |
| :--- | :--- |
| **Modern PC** | `E` Use, `C` Cancel, `V` First Person, `F` PSI Power 3 |
| **Classic PC** | The game's original layout: `F` Use, `X` Cancel, `Z` First Person, `E` PSI Power 3 |
| **ESDF** | WASD shifted one key right |
| **Modern Controller** | Jump on A/Cross, Attack on X/Square, Use on Y/Triangle, Cancel on B/Circle, Lock-On on LB, PSI Power 1 on RB, PSI Power 2 and 3 on D-Pad Up/Down, menus on D-Pad Left/Right |
| **Classic Gamepad** | The game's original gamepad layout |

If your bindings don't match any layout, the launcher shows **Custom**. Rebinding a key that another action already uses swaps the two, so you never end up with a key bound twice.

### Controller Support (Xbox, PlayStation, Nintendo Switch)

- **Windows (`xinput1_3.dll` proxy):** When controller hot-plug/slot routing or Nintendo Switch A/B and X/Y button swap is enabled, the launcher installs a 32-bit `xinput1_3.dll` proxy into the game folder and writes `psycontroller.ini` (also configurable via `PSY_CTRL_HOTPLUG`, `PSY_CTRL_SWAP_ABXY`, and `PSY_CTRL_TRIGGER_DEADZONE`). It routes active controllers across XInput slots 0 to 3 so controllers plugged in after launch or assigned to slots 1 to 3 still work, filters resting trigger noise with a deadzone, and optionally swaps A/B and X/Y for Switch controllers. The game looks for a controller only once, at startup, and shows controller prompts for the whole session if it finds one. So the proxy reports a controller only when one is really connected, checks again every second, and turns the game's controller mode on or off as controllers come and go. The DLL exports the `PSYLAUNCHER_XINPUT_PROXY_V1` marker so third-party `xinput1_3.dll` wrappers are never overwritten, and both `xinput1_3.dll` and `psycontroller.ini` are removed when disabled.
- **Linux and macOS (`SDL_GAMECONTROLLERCONFIG`):** On launch, the launcher passes curated `SDL_GAMECONTROLLERCONFIG` mappings for Sony DualShock 4 (USB and Bluetooth), Sony DualSense (PS5), Nintendo Switch Pro Controller (with optional A/B and X/Y button swap), and Xbox One/Series controllers.
- **In-game button prompt packs (all platforms):** **Auto**, the default, picks a pack from the connected controller each time the game starts, and leaves the original prompts when there isn't one it knows. Or choose **Original**, **Xbox**, **PlayStation**, or **Nintendo Switch** button prompts. When a custom pack is selected, the launcher writes 64x64 RGBA `.tga` icons into `<game>/WorkResource/Textures/Icons/UI_Icons/` (`<game>/game/WorkResource/...` on Linux GOG, and `Psychonauts.app/Contents/WorkResource/...` or `Psychonauts.app/Contents/Resources/WorkResource/...` on macOS). Before modifying any file, it makes a one-time backup of the original `.tga` files in `.psylauncher_orig_backup/` and records generated filenames in `.psylauncher_prompts_manifest`. Switching back to **Original** restores the backed-up `.tga` files and removes launcher-created ones.

## Finding Your Game

| Platform | Where it looks |
| :--- | :--- |
| Linux | `~/Games/GOG/Psychonauts`, `~/Games/Psychonauts`, `~/GOG Games/Psychonauts`, `~/.local/share/Steam/steamapps/common/Psychonauts`, `~/.steam/root/steamapps/common/Psychonauts` |
| macOS | `/Applications/Psychonauts.app`, `~/Applications/Psychonauts.app`, the Steam `steamapps/common/Psychonauts` folder, `~/Games/GOG/Psychonauts` |
| Windows | Common GOG, GOG Galaxy, Steam, Epic, and Xbox folders, plus every Steam library listed in the registry and `libraryfolders.vdf` |

If your game is somewhere else, pick the folder manually. On Linux you can also pass `--game-dir PATH`.

## Gameplay Options

These are on the **Gameplay** tab. They're all off by default, so the game plays as it did in 2005.

| Option | What it does | Name |
| :--- | :--- | :--- |
| **Hostile Animals at Camp** (on by default) | Turned off, bears and cougars stay at camp but don't attack Raz, and nothing he does hurts them. | `peaceful_predators` |
| **Protect Harmless Animals** | Raz can't attack animals, as in *Psychonauts 2*. Squirrels, small birds, and seagulls ignore punches, PSI Blast, Telekinesis, and Pyrokinesis. The squirrel that holds an acorn isn't included, because Raz has to take it. The Holiday Dinner achievement needs this off. | `protect_animals` |

Percentages are added to the name, such as `gravity_50`.

| Option | What it does | Name |
| :--- | :--- | :--- |
| **Enemies Attack** (on by default) | Turned off, enemies and bosses don't go after Raz, and nothing hurts him. A boss fight that waits for an attack may not go on until it's turned back on. | `peaceful_enemies` |
| **Enemy Health** | 0.5x to 5x. Enemies that count hits instead of health take more or fewer hits. | `enemy_health_200` |
| **Enemy Speed** | 0.75x to 2x, for movement and attacks. | `enemy_speed_150` |
| **One-Hit KO** | Any hit knocks Raz out. | `one_hit_ko` |
| **Gravity** | Moon (50%) to Heavy (150%). Jumps change too, but by less. | `gravity_50` |
| **Player Speed** | 75% to 200%, for running, jumping forward, levitating, swimming, and grinding. | `player_speed_150` |
| **Player Size** | 55% to 165%. | `player_size_55` |

These are the same options, cheats, and fixes that hosts have in [multiplayer](../../README.md). [shared/tweaks](../../shared/tweaks/README.md) keeps the two the same.

### Cheats

| Option | What it does | Name |
| :--- | :--- | :--- |
| **Unlock All Abilities** | Turns on every PSI power in each level, like the game's own cheat. It isn't saved, so turning it off brings back the powers Raz has earned. | `unlock_powers` |
| **Unlock All Items** | Gives Raz the Cobweb Duster, Mental Magnet, PSI-Ball Colorizer, smelling salts, bacon, and three Dream Fluffs. The Dowsing Rod and the mind door come in the first level outside a mind. Story items aren't included. Items stay in the save after you turn this off. | `unlock_items` |
| **Damage Taken** | None to 4x. Health is counted in whole points, so at 0.5x a hit of 1 point counts every second time. | `damage_50` |
| **Regenerate Health** | Starts the healing timer that the game itself uses at a high rank. | `regenerate_health` |
| **Unlimited Lives** | Refills the astral projection layers. | `unlimited_lives` |
| **Unlimited PSI Blast and Confusion** | Refills the ammo. | `unlimited_ammo` |

## Original Game Fixes

These are bugs in the game's own scripts. **Fix Known Bugs** on the **Fixes** tab turns them all on. **Show All Fixes** lists them, so you can pick. They're on by default. A config saved before that change has them turned on once; after that, your choice is kept.

| Fix | The bug | Name |
| :--- | :--- | :--- |
| **Raz Speaks His Own Lines** | When Raz shows an item to Boyd the milkman or Dr. Loboto, the other character says Raz's replies. Their lines are stored in a plain list, but the game expects a list of groups and loses the speaker. [1] | `fix_raz_lines` |
| **Boyd's Missing Replies** | In his mind, Boyd's reply to the hedge trimmers is stored under a name no item has. At the asylum, he talks over his reply to Lili's bracelet. [2] | `fix_boyd_items` |
| **Fred's Missing Comments** | Fred has comments about his gnome, teddy bear, and gurney wheel, but the game looks them up under the wrong names. [1] | `fix_fred_props` |
| **Butcher's Leftover Flames** | Turning off the Butcher's cleaver fire checks a variable that doesn't exist, so it lights the fire again. | `fix_cleaver_fire` |

The Cutting Room Floor also describes these: [1] [Bugs](https://tcrf.net/Bugs:Psychonauts), [2] [Unused Dialogue](https://tcrf.net/Psychonauts/Unused_Dialogue).

### How they work

The launcher passes the names of what's turned on as `PSY_TWEAKS`, separated by commas. The library described in [The Graphics Enhancer](#the-graphics-enhancer) then runs one small script, `shared/tweaks/tweaks.lua`, in the game's own Lua about once a second. The script is the same on Windows, Linux, and macOS. No game file or save is changed directly, and with nothing turned on the script never runs.

In multiplayer the launcher's script does nothing. Multiplayer runs its own copy of it, with the rules that the host picked.

The library finds the game's Lua functions by name on Linux and macOS, and by their code on Windows. If it can't find them, `psygraphics.log` says `lua=0`, and these options have no effect.

## Compatibility Fixes

These are on the **Fixes** tab too.

### Linux and Steam Deck

| Fix | What it does |
| :--- | :--- |
| **Gamescope** | If `gamescope` is available, runs the game inside it at your chosen resolution with `--force-grab-cursor` (and `-f` for fullscreen). This avoids the zoomed or cropped fullscreen problem of the legacy SDL 1.2 Linux port on Wayland and HiDPI displays. |
| **Video driver** | Sets `SDL_VIDEODRIVER` to `x11` or `wayland` when you choose one. |
| **Audio driver** | Sets `SDL_AUDIODRIVER` to `pulse` or `alsa` when you choose one. |
| **System OpenAL** (opt-in) | For crackling or silent audio. Renames the game's bundled `libopenal.so.1` to `libopenal.so.1.bak` so a system 32-bit OpenAL is used instead, and points `ALSOFT_CONF` at a config with `sources = 1024`. Turning it off restores the original file. |

Inside the Flatpak (and in the `.deb` and Arch packages when built with it), the launcher also bundles a 32-bit [sdl12-compat](https://github.com/libsdl-org/sdl12-compat) library. This lets the old SDL 1.2 game run on native Wayland with correct scaling. In the Flatpak, the game itself runs as a 32-bit process inside the sandbox using the `Compat.i386` and `GL32` extensions.

### Windows

| Fix | What it does |
| :--- | :--- |
| **High DPI fix** (on by default) | Starts the game with the `HIGHDPIAWARE` compatibility layer so Windows doesn't stretch it on 125% to 200% scaled displays. Prevents zoomed or cropped windows and cursor offset. |
| **Windows XP SP3 mode** (opt-in) | Adds the `WINXPSP3` compatibility layer. |
| **Limit to 2 CPU cores** (opt-in) | Sets the game's CPU affinity to the first two cores, which helps with cutscene and startup stability on some systems. |

These are applied through the `__COMPAT_LAYER` environment variable on the game process only. Nothing is written to the registry. That means they apply only when the game is started from the launcher.

### macOS

| Fix | What it does |
| :--- | :--- |
| **Disable Retina HiDPI** (opt-in) | Sets `SDL_VIDEO_HIGHDPI_DISABLED=1` to avoid backing-scale mismatches. |
| **Disable Steam Overlay** (on by default) | Sets `SteamNoOverlayUIDrawing=1` and removes the Steam Overlay's `DYLD_INSERT_LIBRARIES` injection, which can crash the game at startup or in fullscreen. |

The game is started directly from `Contents/MacOS/` with `-width`, `-height`, and `-fullscreen` arguments.

## The Graphics Enhancer

The graphics enhancer is an optional native library that loads into the game and tweaks rendering beyond what the game's menus allow. It's open source and lives in `native/`.

| Platform | Library | How it loads |
| :--- | :--- | :--- |
| Linux | `libpsygraphics.so` (32-bit) | `LD_PRELOAD` |
| macOS | `libpsygraphics.dylib` (universal) | `DYLD_INSERT_LIBRARIES` |
| Windows | `psygraphics_d3d9.dll`, installed as `d3d9.dll` in the game folder | Direct3D 9 proxy DLL that forwards to the real system `d3d9.dll` |

Settings are passed as `PSY_GFX_*` environment variables, plus `PSY_TWEAKS` for the [gameplay options](#gameplay-options) and [game fixes](#original-game-fixes). On Windows they are also written to `psygraphics.ini` in the game folder, so the enhancer works even when the game is started from Steam or GOG.

### Options

| Option | Linux | macOS | Windows |
| :--- | :---: | :---: | :---: |
| Object detail / LOD (Extended, Ultra, Max) | ✓ | ✓ | ✓ |
| Draw distance (1x to 4x: far clip, detail culling, prop freeze distance) | ✓ | ✓ | ✓ |
| Distance fog (Far, Minimal, Off) | ✓ | ✓ | ✓ |
| Anisotropic filtering (2x to 16x) | ✓ | ✓ | ✓ |
| Trilinear filtering | ✓ | ✓ | ✓ |
| Texture sharpness (mip LOD bias) | ✓ | ✓ | ✓ |
| MSAA (2x to 8x) | ✓ | | ✓ |
| Alpha-to-coverage (smoother foliage and fences) | ✓ | ✓ | ✓ |
| Gameplay field of view (75° to 120°, gameplay camera only) | ✓ | ✓ | ✓ |
| Higher-resolution shadows and blur | ✓ | ✓ | ✓ |
| Shadow distance | ✓ | | |
| HUD scale and widescreen HUD fix | ✓ | | |
| Disable bloom and motion blur | ✓ | ✓ | ✓ |
| Disable screen distortion | ✓ | ✓ | |
| Disable Auto-Level Camera Pitch | ✓ | ✓ | ✓ |

### Recommended graphics

New installs start with these, and **Reset to Recommended** brings them back. **Reset to Game Defaults** turns them all off. Updating the launcher doesn't change your settings.

| Option | Recommended | Game default |
| :--- | :--- | :--- |
| Object detail | Ultra (3x) | 1x |
| Draw distance | 3x | 1x |
| Distance fog | 2x farther | 1x |
| Field of view | 115° | 104° |
| Anisotropic filtering | 16x | Off |
| Trilinear filtering, alpha-to-coverage | On | Off |
| Character shadow resolution | 4x | 1x |
| NPC shadow distance (Linux) | 4x | 1x |
| Widescreen HUD fix (Linux) | On | Off |

If the game runs slowly, lower object detail and draw distance first.

### How it works

- **Linux and macOS:** the library finds engine functions by symbol name (the game binaries ship with symbols) and installs small inline hooks on functions like `GameApp::RenderFrame`, `ERenderer::CreateBitmapTexture`, and the sprite and LOD managers. Each frame it adjusts LOD, far clip, fog, FOV, and freeze distances. Post-processing passes you turn off are replaced with an immediate return. It also wraps a few OpenGL calls for filtering and alpha-to-coverage. FOV changes apply only to the normal gameplay camera, so cutscenes are left alone.
- **Windows:** `d3d9.dll` combines Direct3D 9 device hooks (`CreateDevice`, `Reset`, `Present`, `CreateTexture`, `SetTransform`, `SetRenderState`, `SetSamplerState`) with dynamic runtime scanning of `Psychonauts.exe` (no hardcoded addresses). Through those engine hooks it reaches engine-level parity for Object Detail/LOD, Far Clip, Detail Culling, Prop Freeze Distance, Gameplay FOV, Distance Fog, Disable Bloom, Disable Motion Blur, and `AutoLevelCameraPitch` disable, while the D3D9 hooks handle anisotropic and trilinear filtering, mip LOD bias, MSAA, alpha-to-coverage, and upscaled shadow and blur render targets.
- **Camera pitch:** turning **Auto-Level Camera Pitch** off is applied by the native graphics library on Linux, macOS, and Windows. Because that's the default, the library is active by default when needed and does nothing extra unless an option is enabled.
- **Wayland text input (Linux):** on native Wayland without gamescope, the enhancer stops KDE's press-and-hold accent popup from stealing keyboard input.

### Safety

- On Windows, the launcher only installs or removes a `d3d9.dll` that contains its own `PSYGRAPHICS_D3D9_PROXY_V1` marker. A `d3d9.dll` from another mod (such as ReShade or DXVK) is never overwritten or deleted.
- When every enhancer option is back at default and no gameplay option or game fix is on, the DLL and `psygraphics.ini` are removed from the game folder.
- Each platform writes a log: `~/.local/share/Psychonauts/psygraphics.log` (Linux), `~/Library/Application Support/Psychonauts/psygraphics.log` (macOS), or `<game>\psygraphics.log` (Windows).

## Online Player Count

The **Multiplayer** button shows how many people are playing online. It adds up the players in every public Psychonauts game on the PsyNet server, including games with a password and games on another multiplayer version. A dedicated server doesn't count as a player.

It doesn't include unlisted games, local games, or people who are still in the multiplayer menu. The server lists up to 64 games, so more than that aren't counted.

The app asks when the front page opens or you come back to it, and again while it's in front: every 10 seconds when nobody is online, and every 30 seconds once someone is. If the server doesn't answer, there's no count, and it asks again after 30 seconds. It asks the default server, even if you set another one in the game's **Options**. To ask another one, set `BRAIN_TUMBLER_DIRECTORY` to its address before starting the app.

## Automatic Updates

When it opens, Brain Tumbler checks this repository's releases on GitHub. If there's a newer version, a notice with an **Update Now** button appears on the front page, and in Settings. **What's New** opens the release notes. You can check again with **Menu > Updates > Check for Updates** in Settings.

Normally an update is offered once its release is marked official. To get new versions earlier, turn on **Menu > Updates > Get Test Versions** in Settings. The app then offers pre-releases too, marked **(test version)**, and installs them the same way. It's on from the start if the version you're running has a label like `2.0.0-rc.1`. Turning it off keeps the version you have until a newer official one is out. In the Flatpak, test versions are installed separately, next to the official one, so the menu opens the [page to install them from](https://coreydwillis.github.io/brain-tumbler/linux.html).

Your choice is kept in `config.json` as `test_versions` on Linux (not in the Flatpak, where it's the version you installed), in the registry under `HKCU\Software\BrainTumbler` on Windows, and in the app's preferences on Mac.

Drafts are skipped. On Windows and Mac, downloads only come from GitHub's own hosts over HTTPS.

| Platform | How updates install |
| :--- | :--- |
| Windows | Downloads `*_Windows_Setup.exe`, checks its SHA-256 against GitHub's published digest when available, and runs it in update mode. One click. |
| macOS | Downloads the `.dmg`, copies the new app over the old one, and relaunches. One click. |
| Linux Flatpak | Asks Flatpak to install the update from where the app was installed, then offers **Restart Now**. Your desktop asks for permission the first time. App stores and `flatpak update` install the same updates. |
| Ubuntu, Debian, Arch | The button is **View Release**, which opens the download page. Install the new package the way you installed the first one. |

Flatpak checks the signature of each update. See [Updates on Linux](../../docs/developer-guide.md#updates-on-linux).

## Flatpak Sandbox

The Flatpak runs on `org.gnome.Platform` with the `org.freedesktop.Platform.Compat.i386` and `GL32` extensions for the 32-bit game. It asks for:

- **Display and sound:** Wayland, X11 fallback, PulseAudio, and GPU access.
- **Network:** update checks, the online player count, multiplayer, and downloading the engine's source for a Recomp build.
- **Files:**
  - `~/Games`, `~/GOG Games`, and `/run/media` (external drives).
  - Downloads, read only, to find a GOG installer.
  - `~/.local/share/Psychonauts` (the game's settings) and `~/.local/share/brain-tumbler`.
  - The Psychonauts folder and `libraryfolders.vdf` in both regular and Flatpak Steam.
  - `~/.local/share/brain-tumbler-multiplayer` and Discord's socket, for multiplayer.

It can't use your computer's compiler, so it carries its own tools for building Recomp in `/app/lib/recomp-tools`: GCC, CMake, Git, SDL, innoextract and 7-Zip. They add about 55 MB to the download.

The 32-bit files come from Flathub. Flatpak doesn't look for them there when an app isn't from Flathub, so if they're missing, the launcher shows the command that installs them before it starts the game.

## Multiplayer and Nebula

Multiplayer is installed with the launcher and updated with it. Its files never go in the game folder.

**Multiplayer** saves your settings and starts the multiplayer starter, which reads the launcher's `config.json` and applies the same display, camera, controller, and compatibility fixes.

| Platform | Where it is | How it's started |
| :--- | :--- | :--- |
| Windows | `multiplayer\BrainTumblerMultiplayer.exe` beside the launcher | `BrainTumblerMultiplayer.exe --game-dir "<folder>"` |
| macOS | `Brain Tumbler.app/Contents/Helpers/BrainTumblerMultiplayer.app` | `BrainTumblerMultiplayer.app` with `--game-dir <Psychonauts.app>` |
| Linux | `share/brain-tumbler-multiplayer`, beside `share/brain-tumbler` | `brain-tumbler-multiplayer --game-dir <folder>` |

It also opens `braintumbler://` invite links and Discord's **Join**. Windows sets the links up during installation, macOS when Brain Tumbler first opens, and Linux through `io.github.coreydwillis.brain-tumbler.Multiplayer.desktop`. The `.deb` and Arch packages replace a separate Brain Tumbler package.

**Single Player** starts the game on its own. On Windows, the launcher also makes sure multiplayer isn't switched on by an older multiplayer file in the game folder.

The code is in `brain_tumbler/core/multiplayer.py`, `platforms/windows/launcher/Multiplayer.cs`, and `platforms/macos/Sources/Multiplayer.swift`.

- **[Nebula](https://github.com/coreydwillis/nebula-gog)** recommends Brain Tumbler when you install *Psychonauts*, keeps it updated, and can open it when you press **Play**.

---

Want to build it yourself? See [Development](development.md).
