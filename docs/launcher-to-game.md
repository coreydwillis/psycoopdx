# Launcher Options and Where They Live in the Game

Multiplayer no longer has a launcher window. Opening it starts Psychonauts on its own multiplayer menu (see [In-Game Menu](in-game-menu.md)). This page lists every option the Windows, Linux and macOS launchers had, and where each one is now.

Items marked **Not in the game yet** keep their code in the shared launcher logic (`platforms/windows/launcher/MultiplayerCore.cs`, `launcher/brain_tumbler_multiplayer/core.py` and `network_helpers.py`, `platforms/macos/Sources/LauncherCore`) or in the game's own code, so the game can use it later. Each has an Issue.

## Starting the Game

| Launcher | Now |
| :--- | :--- |
| Find the Psychonauts folder | The starter finds it as the launcher did, from the saved folder or the usual Steam and GOG places |
| Choose the game folder by hand (Browse) | The starter's setup window, when the game isn't found or there are several copies. See [Choosing Your Game](in-game-menu.md#choosing-your-game), which also says how to change it later |
| Skip Opening Logos & Menu | Not needed: the game opens on its menu |
| Install multiplayer into the game folder | The starter does this before each start, as the launcher did |
| Remove Mod (take multiplayer out of the game folder) | Brain Tumbler on Windows: Menu > Advanced > Remove Multiplayer From the Game. Linux and macOS add nothing to the game's folder |
| Update check and install | Brain Tumbler checks and installs updates, and they include multiplayer |
| Discord Join (friend presses Join while the game is closed) | The starter reads the invite from Discord and the game joins it from the menu |
| Discord Join, or opening an invite, while the game is already running | The game leaves what it was in and joins from the menu. See [Discord Invites](discord.md) |
| Opening a `braintumbler://` link or `--join` | The game joins it from the menu |
| Open Logs Folder, Open Network Log | Brain Tumbler: Menu > Advanced > Open Multiplayer Logs. The log is `brain-tumbler.log` in the game folder on Windows, `~/.local/share/brain-tumbler-multiplayer` on Linux and `~/Library/Logs` on macOS |
| Appearance (light or dark window) | Not needed without a window |

## Host

Brain Tumbler's [Hosting tab](hosting-setups.md) has these too. In the game, everything below is under Host > **Advanced**.

| Launcher | In the game |
| :--- | :--- |
| Game Mode | Host > Mode |
| Starting World (and its category) | Host > Start In |
| Story Co-op (keep cutscenes) | Host > Story Cutscenes |
| Online (PsyNet) or LAN / Direct IP | Host > Who Can Join. The starter carries the old choice into the first start (`play_online`, `BRAIN_TUMBLER_PLAY_ONLINE`) |
| List Publicly in Online Browser | Host > Who Can Join: Anyone Online |
| Lobby Name | Host > Room Name |
| Lobby Password | Host > Password |
| UDP Port | Options > Game Port |
| Room Code, Random Code | Host > Room Code. It gets a new code each time unless you set one |
| Copy Invite | In a game: the quick menu's Show Room Code, or `/invite` |
| Co-op Save Slot | Host > Play Co-op, or Host > Advanced > Save Slot |
| Unlock All 8 PSI Powers, Key Items, Free-Roam Override, Story Intro | Host > Rules |
| Hub Warp Portals | Comes with Unlock All 48 Areas, and `/townportal` in a game |
| Friendly Fire, Player Collision, One-Hit KO, Enemies Attack, animals, Revive, Shared Healing | Host > Rules |
| Regenerate Health, Unlimited Lives, Unlimited PSI Blast and Confusion, Fix Known Bugs | Host > Rules |
| Enemy Damage, Health, Speed; Gravity; Player Speed; Character Scale | Host > Rules |
| Round Length, Hiding Countdown, Starting Seekers, Caught Hiders Join Seekers, Seeker Starting Map, Tag Shield, Target Score | Host > Rules, for the modes they apply to |
| Always-On Host Mode | Host > Rules > Always-On Host |
| Dedicated Server (host doesn't play) | Started with a command. See [Dedicated Server](dedicated-server.md) |

## Join

| Launcher | In the game |
| :--- | :--- |
| Public online lobbies, Refresh | Join opens on them and refreshes by itself |
| Filter Lobbies | Join > Search and Show |
| Ping column | The top line of the online list shows the server's ping, as the launchers' column did |
| Room code, invite code, IP:port, Paste | Join > Join by Code |
| Lobby password | The game asks when a room needs one |
| LAN lobbies | Join > Switch to Local Games |

## Profile and Settings

| Launcher | In the game |
| :--- | :--- |
| Display Name | Profile & Options > Your Name |
| Character (search, Surprise Me) | Profile & Options > Choose a Character. `/char random` in a game for a random one |
| Show Teammate & Objective Radar, Compact HUD | Options |
| Keep my IP private | Options > Keep My IP Private |
| Discord status and Join buttons | Options |
| Custom PsyNet Server, Recent Relays | Options > PsyNet Server, with the last five. One saved in the old launcher isn't used |
| Test relay latency | Options > PsyNet Server shows each one's ping |
| Start Local Relay | Not needed for LAN games. `brain_tumbler_relay` runs one by hand |
| Open Lua Mods Folder | Brain Tumbler: Menu > Advanced > Open Multiplayer Mods Folder. `/mods` and `/reloadmods` in a game |
| Guide page | Help, on every main panel and in the F2 menu |
