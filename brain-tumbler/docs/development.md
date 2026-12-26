# Development

## Repository Layout

| Path | Contents |
| :--- | :--- |
| `brain_tumbler/` | Linux app (Python, GTK4, libadwaita). `core/` holds settings, controls, button prompt packs, fixes, graphics, and updater logic. `ui/` holds the window. |
| `platforms/macos/` | Native SwiftUI app (`Package.swift`, `build.sh`) |
| `platforms/windows/` | Native C# Fluent WinForms launcher, Setup installer, and `build.ps1` |
| `platforms/shared/product.json` | Shared product name, version, and IDs used by every platform build |
| `native/` | Graphics enhancer sources for Linux, macOS, and Windows (`d3d9_proxy.cpp`), plus the Windows 32-bit XInput controller proxy (`xinput1_3_proxy.cpp`). `shared/psytweaks.h` runs the gameplay options and game fixes on all three. `levels/` converts [leftover levels](../../docs/cut-content.md). |
| `../shared/tweaks/` | The gameplay options, cheats, and game fixes, which multiplayer uses too. Read its [README](../../shared/tweaks/README.md) before changing one. |
| `packaging/` | Flatpak (`flatpak.sh`), Debian/Ubuntu/Mint (`deb.sh`), and Arch Linux (`arch.sh`, `arch/PKGBUILD`) build scripts, desktop file, and AppStream metadata |
| `parity/` | Cross-platform feature parity contract (`features.json`) and parity checker tests |
| `scripts/` | Helper scripts (`build_linux_graphics.sh`, `check_parity.py`, `check_snapshots.py`, `embed_tweaks.py`, `generate_icons.py`, UI test scripts) |
| `tests/` | Python unit tests |

See [How It Works](how-it-works.md) for what each part does.

## Running from Source (Linux)

Requires Python 3, PyGObject, pycairo, GTK4, and libadwaita:

```bash
./brain-tumbler
# or point it at a specific install:
./brain-tumbler --game-dir ~/Games/GOG/Psychonauts
```

## Running Tests

```bash
python3 -m unittest discover -s tests -v
python3 scripts/check_parity.py
```

### Gameplay options and game fixes

After changing `shared/tweaks/tweaks.lua`, run `python3 scripts/embed_tweaks.py` to update the copy that's compiled into the libraries. Then run it in Lua 4.0 with stand-ins for the game's objects. This needs a C compiler and the Lua 4.0 source, which [psychonauts-decomp](https://github.com/coreydwillis/psychonauts-decomp) has:

```bash
./scripts/test_tweaks.sh ../psychonauts-decomp/src/lua
```

This doesn't replace trying a change in the real game. A new option needs the same name in `core/gameplay.py`, `LauncherCore.cs`, `BrainTumblerApp.swift`, `tweaks.lua`, and `options.json`, and it has to go into multiplayer too. See [The Rule](../../shared/tweaks/README.md#the-rule).

### Leftover levels

`tests/test_cut_levels.py` makes a small disc image and game, and converts them. It compiles the converter, or takes a built one:

```bash
CUT_LEVELS=brain_tumbler/native/cut-levels python3 -m unittest tests.test_cut_levels
```

### Starting a stand-in game

`tests/native/fake_game.c` stands in for Psychonauts. It writes down the settings and libraries it was given. These scripts open an installed Brain Tumbler, press **Single Player**, **Play Level**, **Multiplayer** and **Start Hosting**, and check the result:

```bash
xvfb-run -a python3 scripts/test_start_linux.py /usr/share
```

`scripts/test_start_windows.ps1` and `scripts/test_start_macos.sh` do the same, but only on GitHub's machines, because they change the current user's Brain Tumbler settings. None of them shows whether the real game runs. `scripts/test_flatpak_update.sh` installs a Flatpak over an older one and checks that the new one is left and asks for the 32-bit files. `scripts/test_flatpak_repo.sh` updates and restarts it from inside the app.

## Building

### Linux graphics library

Builds the 32-bit `libpsygraphics.so` into `brain_tumbler/native/`. Uses `gcc -m32`, or falls back to a Podman `ubuntu:22.04` container:

```bash
./scripts/build_linux_graphics.sh
```

### Converter for leftover levels

Builds `brain_tumbler/native/cut-levels` with `g++`. The packages do this if it's missing, and the Windows and macOS builds do it themselves:

```bash
./scripts/build_cut_levels.sh
```

### Linux Flatpak

```bash
./packaging/flatpak.sh
```

Every Linux package includes multiplayer, so build `build-linux32/libbraintumbler.so` in the repository root first. See [Development](../../docs/development.md). The Windows and macOS builds do this themselves.

- Builds `libpsygraphics.so` automatically if it's missing. Set `PSY_ALLOW_NO_SO=1` to skip it.
- Bundles a 32-bit `sdl12-compat` from `build-sdl12-compat/` if present. The release workflow builds this from pinned SDL2 and sdl12-compat sources.
- Needs `org.gnome.Sdk//50` from Flathub, for the tools that build Recomp. Set `PSY_NO_RECOMP_TOOLS=1` to leave them out.
- Validates the desktop and AppStream files.
- Outputs `out/Brain_Tumbler_<version>_Linux.flatpak`. With the signing key in `FLATPAK_GPG_KEY`, a copy installed from it gets updates from the website.

### Linux `.deb` (Ubuntu, Debian, Linux Mint)

```bash
./packaging/deb.sh
```

- Builds `libpsygraphics.so` automatically if it's missing. Set `PSY_ALLOW_NO_SO=1` to skip it.
- Bundles `build-sdl12-compat/libSDL-1.2.so.0` into `/usr/share/brain-tumbler/lib32/` if present.
- Outputs `out/Brain_Tumbler_<version>_Linux_amd64.deb`.

### Arch Linux `.pkg.tar.zst`

```bash
./packaging/arch.sh
```

- Uses `makepkg` natively on Arch Linux, or builds inside the official `archlinux:base-devel` Docker image on other distros.
- Outputs `out/brain-tumbler-<version>-1-x86_64.pkg.tar.zst`.

### macOS `.dmg`

Requires macOS 14+ and Swift:

```bash
./platforms/macos/build.sh
```

Builds the SwiftUI app, a universal `libpsygraphics.dylib`, and an ad hoc signed `platforms/macos/out/Brain_Tumbler_<version>_macOS.dmg`.

### Windows Setup

Requires the .NET Framework 4 C# compiler (or Roslyn) and MSVC x86 tools for the 32-bit `psygraphics_d3d9.dll` graphics proxy and `xinput1_3.dll` controller proxy:

```powershell
.\platforms\windows\build.ps1
```

Outputs `platforms/windows/out/Brain_Tumbler_<version>_Windows_Setup.exe` plus a `.sha256` file. The Setup installs per-user to `%LOCALAPPDATA%\Programs\Brain Tumbler` and supports `/install`, `/uninstall`, `/silent`, `/dir=`, `/open`, `/nodesktop`, and `/nostartmenu`.

To check the controller proxy on its own:

```powershell
.\scripts\test_xinput_proxy.ps1
```

Add `-Game "C:\path\to\Psychonauts.exe"` to also check that the proxy finds the right place in your copy of the game. The game isn't started or changed.

## Continuous Integration

`.github/workflows/launcher.yml`, at the top of the repository, runs when the launcher or `shared/` changes:

- **Tests:** the unit tests on Windows and Linux, the gameplay script in Lua 4.0, and `scripts/check_parity.py`.
- **Builds:** the Windows Setup, with an update from 2.0.0 and a silent uninstall, the macOS app, and the Flatpak manifest.
- **Starting the game:** the installed Windows and macOS apps with a stand-in game. CI Build does the same with the Linux `.deb`.
- **Pictures:** each tab on all three systems, in light and dark.

See [Releases](../../docs/developer-guide.md#releases).

## Environment Variables

| Variable | Purpose |
| :--- | :--- |
| `PSYCHONAUTS_INI_PATH` | Override the `DisplaySettings.ini` location (Linux) |
| `BRAIN_TUMBLER_APP_BUNDLE` | Override the `.app` path used by the macOS self-updater |
| `BRAIN_TUMBLER_APP_DIR` | Override the install folder used by the Windows self-updater |
| `PSY_ALLOW_NO_SO` | Let `flatpak.sh` build without the Linux graphics library |
