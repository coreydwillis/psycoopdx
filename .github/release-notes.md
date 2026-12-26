This version finishes the move to the name Brain Tumbler, lets the Linux app update itself, and fixes the Party Playlist getting stuck.

**Uninstall the old version first.** The app's folders and IDs have new names, so it can't take over from 2.0.3 or older. Your settings start fresh. See [Moving from 2.0.3 or older](#moving-from-203-or-older).

**Everyone in a multiplayer game needs this version.** 2.0.3 and older can't join 2.1.0 games, and 2.1.0 can't join theirs.

This is a test version. None of its changes have been tried in the real game yet. You need your own copy of the game from GOG or Steam.

## What's new

- **One name everywhere.** Files, folders, settings and invite links that still said Psychonauts Launcher or PsyCoopDX now say Brain Tumbler. Invite links start with `braintumbler://`.
- **Linux updates.** **Update Now** installs the new version and offers **Restart Now**, with no Terminal. Bazaar and other app stores can update it too. This starts with the update after this one.
- **Party Playlist.** Turning it on in Hangout now starts the first mode once 2 players are there. In a playlist, a team has 10 minutes to beat a boss, so one that nobody can beat no longer holds everyone up. In Co-op, the playlist waits for `/nextmode`.
- **Full rooms.** If your internet connection has no place left in an online room, the game says so and joins when a place opens. Before, it said the connection timed out.
- **Windows updates** remove files the new version no longer has.
- **Check your download.** Every file has a GitHub attestation that shows it was built by this project. [How to check it](https://coreydwillis.github.io/brain-tumbler/docs/code-signing.html).

## Moving from 2.0.3 or older

Don't update from inside the old app. Do this instead:

- **Windows:** uninstall Brain Tumbler, then run the new Setup.
- **Flatpak:** run `flatpak uninstall io.github.coreydwillis.PsychonautsLauncher`, then install the new one as shown below.
- **Mac:** replace the app in Applications.
- **Ubuntu, Debian, Mint and Arch:** install the new package. It replaces the old one.

Set your options again after that. Single-player saves belong to the game and stay where they are. Co-op stories have to be moved by hand: [how to keep them](https://coreydwillis.github.io/brain-tumbler/docs/troubleshooting.html#two-copies-of-brain-tumbler-or-settings-that-are-gone).

## Install

| System | File |
| :--- | :--- |
| Windows | `Brain_Tumbler_..._Windows_Setup.exe` |
| Mac | `Brain_Tumbler_..._macOS.dmg` |
| Steam Deck, Bazzite and other Flatpak systems | **Install Test Version** on the [Linux page](https://coreydwillis.github.io/brain-tumbler/linux.html) |
| Ubuntu, Debian, Mint | `Brain_Tumbler_..._Linux_amd64.deb` |
| Arch | `brain-tumbler-...-x86_64.pkg.tar.zst` |

On Flatpak systems, use the Linux page instead of the `.flatpak` file here. The file only gets updates once a version is official. The page can take a few minutes to show a new version.

The Windows files aren't signed yet, so your browser or Windows may warn about them. [What to do about it](https://coreydwillis.github.io/brain-tumbler/docs/troubleshooting.html#your-browser-or-windows-warns-about-the-download).

The `brain-tumbler-multiplayer-*.tar.gz` files are only for starting multiplayer from a terminal. The app shows 2.1.0, and the game shows Multiplayer v1.12.0 in **Options**.

## What was tested

GitHub's machines installed this version's code on Windows and as a Flatpak, updated the Flatpak from inside the app, and opened the app on a Mac. They ran the multiplayer code against a stand-in for the game, and hosted and joined a room on the real online server.

## Not tried

- Anything in the real game, including starting it from the renamed app and opening an invite link
- Removing 2.0.3 and installing this on someone's own computer
- Moving a co-op story over by hand
- Installing or updating in Bazaar
- The Party Playlist with real players, and whether 10 minutes is right for the harder bosses
- Several computers behind one internet connection in the same room
- Most of what was new in 2.0.3, such as the co-op waiting room, the save slots and the changed game modes

If something goes wrong, [open an issue](https://github.com/coreydwillis/brain-tumbler/issues/new/choose).
