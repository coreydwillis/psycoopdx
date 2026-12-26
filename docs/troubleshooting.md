# Troubleshooting

## Two Copies of Brain Tumbler, or Settings That Are Gone

Versions up to 2.0.3 used the names of the older apps, Psychonauts Launcher and PsyCoopDX, for their folders and app IDs. Newer versions don't look there, so they start with normal settings and no saved co-op stories.

- **Uninstall the old copy.** On Windows, uninstall it before you install the new one. On Linux with Flatpak, run `flatpak uninstall io.github.coreydwillis.PsychonautsLauncher`. On a Mac, replacing the app is enough, and so is installing the new package on Ubuntu, Debian, Mint or Arch.
- **Keep your co-op stories.** Copy the files ending in `.psycoop` from the old `saves` folder to the new one, and change the ending to `.save`. In each file, change the first line from `PSYCOOPSAVE1` to `BRAINTUMBLERSAVE1`.

| System | Old folder | New folder |
| :--- | :--- | :--- |
| Windows | `%APPDATA%\PsyCoopDX\saves` | `%APPDATA%\BrainTumblerMultiplayer\saves` |
| macOS | `~/Library/Application Support/PsyCoopDX/saves` | `~/Library/Application Support/BrainTumblerMultiplayer/saves` |
| Linux | `~/.local/share/psycoopdx/saves` | `~/.local/share/brain-tumbler-multiplayer/saves` |

## "This Game Needs a Newer Version" or "The Host Has an Older Version"
- Everyone in a game needs a matching version of Brain Tumbler. Whoever has the older one updates it, from the [latest release](https://github.com/coreydwillis/brain-tumbler/releases/latest).
- Rooms marked **OTHER VERSION** in the online and local lists can't be joined for the same reason.

## Public Online Lobbies Don't Load or Room Shows "Not Found"
- Confirm outbound UDP traffic on port `27779` (PsyNet 2) and port `3478` (STUN) is not blocked by your firewall or network.
- On every computer, check that **PsyNet Server** in the game's Options is the same, and that the Host's **Who Can Join** isn't **My Network Only**. The game says so when the server isn't answering.
- Make sure the Host has chosen **Start Hosting** and is in-game before friends try to join the room code (e.g. `CAMP-571`).
- If you are connecting to a self-hosted PsyNet 2 server instead of the community directory, check **PsyNet Server** in the game's Options and verify the server address (`hostname:27779`). You can also test reachability with [`check_psynet.py`](https://github.com/coreydwillis/psynet-server/blob/main/scripts/check_psynet.py).
- If direct connections fail behind a strict router, turn on **Keep My IP Private** in the game's Options. It's on by default, and sends online games through the PsyNet server.

## "Too Many Players on Your Internet Connection Are in This Room"
PsyNet lets 8 players from one internet connection join a room (4 on servers older than 2.3.1, where the game only says the connection timed out). When someone leaves, their place opens after a few seconds. If you're all in the same building, play on the local network instead: the Host picks **My Network Only** under **Who Can Join**.

## Local Games Don't Appear in "Join a Game"
- At the left door, **Join a Game**, choose **Local Servers**.
- Make sure both machines are on the same local network/subnet (not isolated guest Wi-Fi).
- Allow **UDP port `27778`** (LAN discovery) and **UDP port `27777`** (game traffic) in your firewall:
  - **Linux (firewalld / Bazzite / Fedora):**
    ```bash
    sudo firewall-cmd --add-port=27777-27778/udp
    ```
  - **Windows:** Allow *Psychonauts* through Windows Defender Firewall for Private networks.
- If LAN broadcast is blocked on your router, copy the Host's **Invite Code** (`PSY-...`) or IP address and enter it in **Join by Code**.

## Your Browser or Windows Warns About the Download
The Windows files aren't signed yet, and each version is a new file that browsers and Windows haven't seen before. Some of them warn about it, or call it malware.
- Download only from the [releases page](https://github.com/coreydwillis/brain-tumbler/releases).
- To check the file, run `Get-FileHash` on it in PowerShell and compare the result with the SHA-256 listed next to it on that page. If they differ, delete the file.
- A match means it's the file we published. It doesn't prove that the file is safe.
- To check that this project built the file, see [Check Where a File Came From](code-signing.md#check-where-a-file-came-from).
- If the warning only says that the file is unknown or rarely downloaded, not enough people have downloaded it yet, and it isn't signed. If you trust it, choose **More info** in SmartScreen, then **Run anyway**.
- If it says malware, scan the file with your antivirus, and only run it if the scan finds nothing. Either way, please [open an issue](https://github.com/coreydwillis/brain-tumbler/issues/new/choose), because it may be a false alarm.
- If your antivirus names a specific threat, don't run the file. [Open an issue](https://github.com/coreydwillis/brain-tumbler/issues/new/choose) with the name.

## Windows Antivirus Blocking `dinput8.dll`
- If Windows Defender quarantines `dinput8.dll` (a common false positive for DLL proxies), add your *Psychonauts* folder to Windows Security exclusions and choose **Multiplayer** in Brain Tumbler again to put `dinput8.dll` back.
- If *Psychonauts* is installed inside a read-only `Program Files (x86)` folder and you see a permissions error about `brain-tumbler.ini`, run **Brain Tumbler** as administrator or move the game to a user-writable folder.

## macOS Gatekeeper ("Unidentified Developer")
Because Brain Tumbler is signed ad hoc (not Apple-notarized), macOS blocks it on first launch:
- Go to **System Settings -> Privacy & Security**, scroll down, and click **Open Anyway**.
- If using the CLI tarball (`brain-tumbler-multiplayer-macos-x86_64.tar.gz`), remove quarantine once with:
  ```bash
  xattr -dr com.apple.quarantine ./brain-tumbler-multiplayer-macos-x86_64
  ```

## macOS (Whisky / CrossOver / Wine) Doesn't Load `dinput8.dll`
Wine defaults to its built-in `dinput8` unless overridden:
- In **Whisky / CrossOver**, open Wine Configuration -> Libraries -> add `dinput8` -> set to **`native, builtin`**.
- From Terminal, launch with `WINEDLLOVERRIDES="dinput8=n,b" wine Psychonauts.exe`.

## Native Linux `Psychonauts` Won't Start
The GOG Linux release is a 32-bit x86 binary. Make sure 32-bit compatibility libraries (`glibc.i686`, `libstdc++.i686`, 32-bit OpenGL/Mesa drivers) are installed on your distribution (Bazzite, SteamOS, and the `.deb` / `.pkg.tar.zst` / Flatpak packages handle or document these dependencies).

## Linux Flatpak Setup & Custom Game Folders
- Make sure Flathub is configured so Flatpak can pull `org.gnome.Platform//50`, `org.freedesktop.Platform.Compat.i386//25.08`, and `org.freedesktop.Platform.GL32.default//25.08`.
- If Brain Tumbler says one more thing has to be installed, run the command it shows. It's needed once: `flatpak install flathub org.freedesktop.Platform.Compat.i386//25.08 org.freedesktop.Platform.GL32.default//25.08`.
- **"This version is already installed"** means the file you opened is the version you already have. Download the newer one.
- **An old version keeps opening:** run `flatpak list --columns=application,version,branch,installation | grep -i coreydwillis`. There should be one line, with the branch `stable`, and one with `beta` if you installed the test version. `io.github.coreydwillis.PsychonautsLauncher` is a version up to 2.0.3, and you can [remove it](#two-copies-of-brain-tumbler-or-settings-that-are-gone). Remove an extra copy by adding `--user` or `--system`. Your settings and saves stay.
- **It doesn't update:** versions up to 2.0.3, and test builds from GitHub's Actions page, don't know where updates are. Remove Brain Tumbler, then install it from the [Linux install page](https://coreydwillis.github.io/brain-tumbler/linux.html). Settings and saves from versions up to 2.0.3 [have to be moved by hand](#two-copies-of-brain-tumbler-or-settings-that-are-gone).
- **"Update is older than current version"** means you installed a test version from a file, and the official version hasn't caught up yet. It goes away by itself. To get test versions as updates, install the test version from the same page.
- **"Your desktop doesn't let this app update itself":** you or your desktop said no when it asked. Allow it with `flatpak permission-reset io.github.coreydwillis.brain-tumbler`, or update in your app store.
- App stores can't find Brain Tumbler in a search until you install it once, because it isn't on Flathub.
- If your *Psychonauts* install is on an external drive or non-standard folder, grant Flatpak access, then choose it when it asks where Psychonauts is.

## Reporting a Bug
Open an issue on [GitHub Issues](https://github.com/coreydwillis/brain-tumbler/issues/new/choose) using the **Bug report** template and include your platform, game edition (GOG/Steam), Brain Tumbler version, and terminal/log output.
