<p align="center">
  <img src="packaging/io.github.coreydwillis.brain-tumbler.svg" alt="Brain Tumbler logo" width="128" height="128">
</p>

<h1 align="center">Brain Tumbler</h1>

<p align="center">
  <b>Make the original Psychonauts look and play great on modern PCs.</b><br>
  A free settings app for Psychonauts (2005) on Windows, Linux, Steam Deck, and Mac.
</p>

<p align="center">
  <a href="https://github.com/coreydwillis/brain-tumbler/releases"><img src="https://img.shields.io/github/v/release/coreydwillis/brain-tumbler?label=release" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20%7C%20macOS%20%7C%20Windows-0078d4" alt="Platforms: Linux, macOS, and Windows">
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#how-to-use-it">How to Use It</a> ·
  <a href="#faq">FAQ</a> ·
  <a href="docs/README.md">Full Documentation</a>
</p>

---

## What Is This?

*Psychonauts* came out in 2005, and it shows on modern computers. You might get a zoomed-in or cropped screen, a camera that spins on its own with a modern controller, mouse lag, inverted controls, crackling audio, or just no way to pick your monitor's resolution.

**Brain Tumbler** fixes all of that in one simple window. Pick your settings, click **Play**, and the game starts the way it should.

### What it can do

- **Pick any resolution.** Choose 720p, 1080p, 1440p, 4K, Steam Deck (1280x800), or type your own. Toggle fullscreen, VSync, and brightness.
- **Fix the camera.** Turn off inverted look controls, stop the camera from auto-swinging behind Raz, and fix the famous "camera spins forever" bug with modern controllers.
- **Better controls.** Use one-click layouts for modern keyboards (E to interact), classic controls, ESDF, or Xbox, PlayStation (DualShock 4 and DualSense), Nintendo Switch, and Steam Deck controllers. Includes hot-plug and multi-slot support, optional Switch A/B and X/Y button swap, matching in-game button prompt packs, and full per-button rebinding.
- **Make it look better.** Push draw distance and object detail (LOD) further, adjust fog, widen the gameplay field of view, sharpen textures, add anisotropic filtering and anti-aliasing, and turn off bloom or motion blur on Windows, Linux, and macOS (plus HUD scaling and widescreen HUD fixes on Linux).
- **Play your way.** Stop bears and cougars from attacking, protect the harmless animals, or use cheats to unlock every ability and item, take less damage, and never run out of lives or ammo. Change enemy health and speed, gravity, or Raz's speed and size.
- **Fix bugs in the original game.** **Fix Known Bugs** is on from the start. Turn it off or pick the fixes one by one on the **Fixes** tab.
- **Play cut content.** Convert 11 leftover test levels and early maps from your own PS2 disc. See [Cut Content](../docs/cut-content.md).
- **Play online with friends.** Click **Multiplayer** to host or join a game with the same settings, or **Host a Game** to set up your room first. It's included, so there's nothing else to install.
- **Fix common problems automatically.** It handles screen scaling issues on Windows, Retina and Steam Overlay crashes on Mac, and audio and fullscreen problems on Linux and Steam Deck.
- **Stays up to date.** It tells you when a new version is out.

> [!NOTE]
> Brain Tumbler is a free, unofficial fan project. It **does not include any game files**. You need your own copy of *Psychonauts*. Please purchase it from [GOG](https://www.gog.com/en/game/psychonauts) or [Steam](https://store.steampowered.com/app/3830/Psychonauts/) to support [Double Fine Productions](https://www.doublefine.com/), the original developer.

## Install

Download the right file for your computer from the **[Releases page](https://github.com/coreydwillis/brain-tumbler/releases)**.

### Windows

1. Download and run **`Brain_Tumbler_<version>_Windows_Setup.exe`**.
2. Open **Brain Tumbler** from your Start Menu or Desktop. Includes the Fluent WinForms app plus the optional 32-bit `d3d9.dll` graphics enhancer and `xinput1_3.dll` controller proxy. Nothing else to install.

### Linux and Steam Deck

Includes the GTK4/libadwaita app, the 32-bit `libpsygraphics.so` graphics enhancer, and a bundled 32-bit `sdl12-compat` for Wayland support.

- **Ubuntu, Debian, and Linux Mint:** Download **`Brain_Tumbler_<version>_Linux_amd64.deb`** and double-click it, or run:
  ```bash
  sudo apt install ./Brain_Tumbler_<version>_Linux_amd64.deb
  ```
- **Arch Linux:** Download **`brain-tumbler-<version>-1-x86_64.pkg.tar.zst`** and run:
  ```bash
  sudo pacman -U brain-tumbler-<version>-1-x86_64.pkg.tar.zst
  ```
- **Steam Deck, Bazzite, and other Flatpak desktops:** Use the [Linux install page](https://coreydwillis.github.io/brain-tumbler/linux.html). Your app store, such as Bazaar, then updates it with your other apps.

Then open **Brain Tumbler** from your app menu. If you use [Nebula](https://github.com/coreydwillis/nebula-gog) to manage your GOG games, it can install Brain Tumbler for you automatically.

### Mac

1. Download **`Brain_Tumbler_<version>_macOS.dmg`**, open it, and drag **Brain Tumbler** into **Applications**.
2. Includes the native SwiftUI app and universal `libpsygraphics.dylib` graphics enhancer. Requires macOS 14 or later.

## How to Use It

1. **Open Brain Tumbler.** It looks for your game automatically. If it doesn't find it, choose the folder where *Psychonauts* is installed.
2. **Click Single Player or Multiplayer.** The first time, the launcher uses your screen's resolution, the recommended graphics, the bug fixes, and button prompts that match your controller.
3. **Change anything you like in Settings.** **Gameplay** has optional tweaks and cheats for single player, all off by default. To start over, use **Reset to Recommended** or **Reset to Game Defaults** in **Launch**. Your settings are saved.

### Play Online

Click **Multiplayer**. The game opens on the multiplayer menu, where you host or join a room. **Single Player** starts the normal game.

> [!TIP]
> Always start the game from Brain Tumbler. Some fixes only work when the launcher starts the game.

## FAQ

**Is this free? Does it include the game?**
Yes, it's free. No, it doesn't include the game. It works with the copy you already own.

**Does it work with Steam and GOG?**
Yes, both. It finds most Steam and GOG installs automatically. On Windows it can also install the game from GOG's offline backup installer: keep `setup_psychonauts_*.exe` and its two `.bin` files together in Downloads, then click **Choose Game** and **Install...**

**Will it mess up my game or my saves?**
No. It updates the game's settings files (resolution, camera, and bindings) and leaves your save progress alone. The one exception is the **Unlock All Items** cheat, because the items stay in your save. If you select a custom button prompt pack, the original `.tga` icons are backed up automatically and restored when you switch back to **Original**. On Windows, the optional `d3d9.dll` and `xinput1_3.dll` proxies are removed automatically when their options are turned off, and third-party DLLs are never overwritten.

**Does it work with Psychonauts 2?**
No. It's only for the original 2005 *Psychonauts*.

**Can I play online with friends?**
Yes. Multiplayer is built in. See [Play Online](#play-online).

**Something isn't working.**
Please [open an issue](https://github.com/coreydwillis/brain-tumbler/issues). Tell us your computer type (Windows, Linux, Steam Deck, or Mac), whether you have the GOG or Steam version, and what happened.

## Apple Silicon Recomp Mode (macOS Preview)

On Apple Silicon Macs (M1 and newer), the **Engine** section at the top of **Display & Launch** lets you switch between:
- **Native macOS App**: launches your installed macOS `Psychonauts.app` with Enhanced Graphics and multiplayer.
- **Apple Silicon Recomp (Metal)**: compiles and runs a native `arm64` Metal build locally from your own Windows Steam or GOG `Psychonauts` folder (containing `Psychonauts.exe`).

**Requirements & local paths:**
- Xcode Command Line Tools (`xcode-select --install`). Portable CMake is downloaded automatically into `~/Library/Caches/BrainTumbler/tools`, and `innoextract` + `unar` are bundled inside `Brain Tumbler.app`.
- On Linux, building needs a compiler and a few libraries, plus `innoextract` and `unar` for a GOG installer. The Flatpak has them all. With the .deb or Arch package, the launcher gives you the command that installs what's missing. It finds a GOG installer in Downloads by itself. To pick one, choose `setup_psychonauts_*.exe` and keep its `.bin` files beside it.
- The launcher verifies `Psychonauts.exe` locally against its expected SHA-256 digest without modifying your Windows game folder.
- Clicking **Build Apple Silicon Version** fetches the pinned `coreydwillis/psychonauts-decomp` revision into `~/Library/Caches/BrainTumbler/decomp`, compiles the native `arm64` executable into `~/Library/Application Support/BrainTumbler/recomp/psychonauts`, and stores saves under `~/Library/Application Support/BrainTumbler/saves`.
- **Cancel** stops a build. **Clear Build Cache** deletes the downloaded source, tools and compiled files, and keeps your finished build, game files and saves. **Start Fresh** also deletes the finished build, and can build again right after. It deletes the unpacked GOG files too if the game you chose can replace them. It keeps your saves and your own copy of the game. When a launcher update brings a newer engine, the launcher tells you to rebuild.
- Apple Silicon Recomp currently launches standalone (single-player) while multiplayer hooks for the recompiled engine are in progress.

## Documentation

- **[Documentation Home](docs/README.md)** has every guide in one place.
- **[How Brain Tumbler Works](docs/how-it-works.md)** explains the technical details for the curious: which files it edits, how each fix works, and the graphics enhancer.
- **[Development](docs/development.md)** covers building from source and running tests.

## Contributing

Bug reports, suggestions, and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md).

## About AI

Brain Tumbler was written with the help of AI coding assistants under the maintainer's direction, testing, and review.

## License

Licensed under the **MIT License**. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

*Psychonauts* is the property of [Double Fine Productions](https://www.doublefine.com/) / Xbox Game Studios. This is an independent fan project and contains no game files.
