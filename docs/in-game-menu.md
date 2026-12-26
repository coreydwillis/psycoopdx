# In-Game Menu

Host or join from Psychonauts' own main menu, the brain with four doors. **Multiplayer** in Brain Tumbler starts the game on this menu, with no other window.

## Starting Multiplayer

The multiplayer part of Brain Tumbler is a starter with no window of its own, apart from the setup window below. It starts Psychonauts on the brain menu, with the settings from before (the old launcher's, then the menu's own).

Brain Tumbler's updates include multiplayer, so the starter doesn't look for updates itself. The label at the top left of the brain shows the Brain Tumbler version you're running, the same one the launcher shows. **Options** shows the multiplayer part's version too.

- [Brain Tumbler](../brain-tumbler/README.md) starts it with `--game-dir`, or with the link `braintumbler://menu` from its Flatpak. Both just open the menu.
- A `braintumbler://` link, `--join <invite>` or a friend's Join in Discord starts the game the same way, and the menu joins that room as soon as it loads. If the game is already running, it joins from there. See [Discord Invites](discord.md).
- If it doesn't know which Psychonauts to start, a setup window asks. See [Choosing Your Game](#choosing-your-game).
- If the game still can't start, a message says why.

[Launcher Options and Where They Live in the Game](launcher-to-game.md) lists every setting the old launcher windows had.

### Choosing Your Game

Multiplayer uses the copy you chose before, or the one set in Brain Tumbler. Otherwise it looks in the usual Steam and GOG places, and starts the game if it finds one copy. The **Choose Your Game** window opens when it finds none, or more than one.

- It lists each copy with its store and folder. Pick one and press **Play**. You're only asked once.
- **Choose Folder** (**Choose App** on macOS) opens your system's own picker. If the game isn't there, the window says so and you can pick again. The folder above the game, or your Steam library, works too.
- If you don't have the game yet, **Steam** and **GOG** open its store pages. The window finds the game when you come back to it after installing.
- On Linux, multiplayer needs the Linux version of the game. If only the Windows version is installed, the window says how to switch Steam to the Linux one.

To choose another copy later:

| System | How |
| :--- | :--- |
| Windows | Hold **Shift** while opening the multiplayer starter |
| macOS | Hold **Option** while opening the multiplayer starter |
| Linux | Right-click its icon and pick **Choose Another Copy of Psychonauts** |

Starting it with `--choose-game` does the same on every system.

**This is an early version. The doors, the panels and joining have been tested outside the game only.**

## Doors

From left to right:

| Door | In single player | In multiplayer |
| :--- | :--- | :--- |
| 1 | New Game | Join a Game |
| 2 | Continue | Profile & Options |
| 3 | Load | Host a Game |
| 4 | Options | Options (the game's own) |

- **Host** opens a short list first:
  - **Play Co-op** shows the three save slots and what's in each. Choose an empty slot for the opening movie and Kids' Cabins, or a saved slot to resume. The host leads the group between areas and the team earns items and powers together. `X` empties a slot, after asking. See [Saving a Co-op Story](multiplayer-modes.md#saving-a-co-op-story).
  - **Other Game Modes** lists the modes. Pick one, and **Start Hosting** is next, with the few settings people change most and a way to **All Settings**. The mode starts with its normal rules.
  - **Advanced** has everything. It starts from the settings you used last, or in **Free-Roam Hangout** the first time.
  - **Who Can Join** and **Password** are here too, for all three.

  You can also host from [Brain Tumbler's Hosting tab](hosting-setups.md), which has the same settings.
- In **Advanced** you can change the game mode, the world you start in (not in Boss Rush, and in Co-op Campaign only with all 48 areas unlocked, as in the launchers), the save slot and story cutscenes (Co-op Campaign only), the rules, who can join, the room name and the password. Left and Right change the selected setting. The panel's top line explains the highlighted row, and on **Game Mode** it says how the mode is won.
  - **Who Can Join** is **Anyone Online** (the default, in the public list), **Friends I Invite** (online with a room code, not in the list) or **My Network Only** (local). To limit who can join, keep it online and set a **Password**.
  - **Room Code** shows for online rooms. It's a new code each time, unless you set your own: 4 to 32 letters, digits, dashes or underscores. Friends can then keep using the same one. If someone else's room has that code, the server refuses it and the game says so.
  - **Invites Include Password** shows once an online room has a password. See [Rooms With a Password](discord.md#rooms-with-a-password).
  - Enter on **Game Mode** or **Start In** opens the full list instead: all the modes, each with how it's won, and the ones your mods add, or all the worlds, grouped by area. Left and Right move ten worlds at a time. Enter picks, and Esc goes back without changing anything.
  - Picking **Free-Roam Hangout** makes the world peaceful: enemies don't attack, harmless animals can't be hurt, and bears, cougars and other dangerous animals leave you alone. Picking another mode puts back the rules you had before. To play Free-Roam differently, change those three in **Rules** after picking the mode; your choices are kept and used when the game starts.
- **Rules**, in **Advanced**, has the rest of the match settings, with the same values the launchers had. Each mode shows only the rules it uses:

  | Group | Rules |
  | :--- | :--- |
  | Co-op Campaign only | Unlock all PSI powers, unlock all key items, unlock all 48 areas, opening story movie, wait for everyone |
  | Timed modes | Round length, and for some modes the hiding countdown, starting seekers, the seeker start map (Hide & Seek), caught hiders become seekers, and target score |
  | Hot Potato, King of the Mind, Floor Is Lava, Battle Royale, Psychic Crown, Figment Hunt, Mental Race, Boss Rush, Hide & Seek, Capture the Brain, Scavenger Hunt | The mode's own [settings](multiplayer-modes.md#mode-settings), such as the first fuse, the laps or which bosses to fight |
  | Co-op Campaign and Boss Rush | Psychic revive, shared healing |
  | Every mode | Friendly fire, player collision, one-hit KO, enemies attack, the two animal rules, enemy damage, health and speed, gravity, player speed, player size, regenerate health, unlimited lives, unlimited PSI Blast and Confusion, fix known bugs (on by default), [new host when you leave](networking.md#when-the-host-leaves) (on by default), [rules pop-up](#reading-the-rules) (on by default), always-on host |
- **Join** opens on public online rooms from the PsyNet directory and refreshes the list automatically. The games come first, right after the switch between online and local, and everything else is below them. Up from the top row goes to the bottom of the list. Select a room to join it, choose **Switch to Local Games** for games on your network, or choose **Join by Code** to enter a room code, invite or address. If you copied an invite, Join by Code fills it in. **Switch to Online Games** takes you back to the public list.
  - Each room shows its name, mode and world, how many players it has and whether it has a password.
  - **Search** shows only rooms whose name, host, mode, world or code contains what you type. **Show** hides full rooms, or full and password rooms. **Sort** puts the most players, the name or the lowest ping first. A room's ping, like **80 ms**, is your ping to the PsyNet server plus its host's. It's missing for hosts on an older version, and on servers older than psynet-server 2.3. Rooms on another version come last, and picking one says who has to update. Each room shows its players (like **2/8 PLAYERS**), **FULL**, or **OTHER VERSION**, and lines with some space around them separate the groups of rows. A list too long for the screen scrolls and shows only the lines.
  - On a room, Left and Right move ten rooms at a time. `F` (`Y` on a controller) marks it as a favorite, or takes the mark off. Favorites have a `*` and come first.
  - The top line shows the server's ping: how long it takes to answer. It isn't the ping to a room's host, which the server doesn't know.
  - **Favorite and Recent Rooms** shows once you have any: your favorites, then the last rooms you joined by code or from the list, up to eight. A room that says **NOT LISTED** may be closed or private, and you can still try it. This is most useful with friends who set their own room code, because other rooms get a new one each time.
- **Profile & Options** opens the Profile panel: **Choose a Character** (which shows your current one), Your Name, **Options**, **My Character in Cutscenes** and **Help**.
- Turn on **My Character in Cutscenes** to keep your chosen model in live scenes that use the player. This preference is saved separately on each computer. It leaves movies and separately scripted actors unchanged.
  - **Options**: Psychic Compass radar, compact HUD, **UI Scale**, showing your game in Discord, Discord invites (the group title says whether Discord is connected), keep my IP private (connect through PsyNet only), [**Other Players in This Menu**](#other-players-in-the-menu), game port and **PsyNet Server**.
    - **PsyNet Server** lists the usual server and the last five you typed, each with its ping, or **NO ANSWER**. Pick one, or **Type a Server**.
  - **Help**: how to play together, the hotkeys for this system, the main chat commands, and what each mode is. The Host and Join panels and the `F2` menu have it too. Type `/help` in chat for all of them.
- **Choosing a character** shows the character you're looking at on the brain, in Raz's place, turning slowly so you can see every side. While the list is open a second camera shows the character close up, from the same direction as the brain's own camera, and the brain's own camera comes back when you leave the list. The panel sits at the left of the screen without darkening the rest, so the character stays in view beside the list. The model itself is the game's, on the brain: the menu is drawn flat over the game and can't put a 3D model inside the panel. The line under the title says who they are (`CharacterRegistry::about`). Stop on a character for a quarter of a second to load it: the last one fades out and the new one fades in. It says its line and does its first emote when it comes up. The characters you picked last are at the top, and the rest are in groups: campers, counselors and asylum, mental worlds, and creatures. Left and Right move between groups. Enter picks it and goes back to Profile, and Esc goes back without changing it. Your character stays on the brain after you pick it, and jumps through the door too.

Your character jumps through the door once hosting or connecting has worked. If it fails, they stay in the menu.

Quitting to the main menu from the game's own pause menu leaves the multiplayer game. A joiner leaves and the host's game goes on; a host closes their game for everyone. You land back on the brain with Join, Profile & Options and Host ready, instead of being loaded back into the session.

## The F2 Menu

During a game, `F2` (`⌥2` on macOS) opens a menu with tabs. Left and Right change tab. The line under the tabs explains the highlighted row, and the right side shows a setting's value or the key that does the same thing.

| Tab | What's in it |
| :--- | :--- |
| Play | Votes, chaos picks and duels waiting for you, **Read the Rules**, **Invite Friends**, starting and stopping rounds, choosing or voting for a mode, chat, emotes, going to or watching a teammate, saving the story, help, leaving |
| Invite | **Invite on Discord**, **Copy Invite**, **Copy Room Code**, whether invites include the password, and locking the room (host) |
| Character | Choose a character, next character, your merits and title |
| Travel | Camp, the Collective Unconscious, portals and the group's checkpoint |
| View | Leaderboard, last round's results, photo mode, compass radar, compact HUD |
| Match (host) | Match length, party playlist and how often each mode comes up in it, chaos rules and voting for them, the current mode's own settings, bringing everyone to you, ready checks, **Show Everyone the Rules** and the **Rules Pop-Up** |
| Rules (host) | World, player and enemy rules |

**Invite on Discord** opens Discord's own window for picking friends and channels. See [Discord Invites](discord.md). On Linux, copying needs `wl-copy`, `xclip` or `xsel`. Without one, the menu shows the invite so you can type it.

## Reading the Rules

**Read the Rules** on the Play tab, or `/rules` in chat, shows any player what the host has set:

| Tab | What's in it |
| :--- | :--- |
| How to Play | How the mode works and is won, then the chaos rules, voting for them, the party playlist and the match length |
| Changed | Only what isn't at its normal value |
| This Mode | The round length, target score and the mode's own settings |
| Everyone | Player, enemy, speed, cheat and fix rules |

It follows the host, so a change shows up while it's open.

The **rules pop-up** is a small card with the same rules in short. It's shown for 15 seconds when a player joins, when the mode changes, and when a round starts with different rules than last time, such as after a chaos vote. You can keep playing while it's up, and opening any menu closes it. In Co-op Campaign and the Hangout it only shows up if the host changed something.

The host turns it on or off with **Rules Pop-Up** on the Match tab, in the Rules list before hosting, with `/rules popup on` or `off`, or with `rules_popup` in `brain-tumbler.ini` (`BRAIN_TUMBLER_RULES_POPUP`). **Show Everyone the Rules**, or `/rules show`, shows it once even when it's off.

## UI Size

The menus and the HUD size themselves to the screen. They're laid out for 1280x720 and drawn bigger or smaller to match: 1.5 times at 1080p, 2 times at 1440p and 3 times at 4K, and smaller below 720p (down to three quarters). They never get so big that a menu stops fitting on the screen.

**UI Scale** in Options changes that size: 50%, 75%, 90%, 100%, 110%, 125%, 150%, 175% or 200% of the automatic size. 100% (Auto) is the automatic size. Left and Right change it, and Enter steps it up. It applies straight away, on the brain and during play, and it's saved with the other Options. `ui_scale` in `brain-tumbler.ini`, or `BRAIN_TUMBLER_UI_SCALE`, sets it too.

## Controls

The panels on the brain and the ones during play (the `F2` menu, the character, gamemode and portal lists) take the same input:

| Action | Keyboard | Mouse | Controller |
| :--- | :--- | :--- | :--- |
| Move | Up and Down, or W and S | Wheel | D-pad or left stick |
| Pick | Enter or Space | Left click | A |
| Back or close | Esc | Right click | B |
| Change a setting, change tab, turn a page, or move ten worlds or a group of characters | Left and Right, or A and D | | D-pad or left stick |
| A list's extra action: a random character, or the kind of portal | Tab | | Y |
| Mark a room as a favorite | F | | Y |
| Empty a save slot | X, twice | | X, twice |
| Open the quick menu during play | F2 (⌥2 on macOS) | | Both sticks pressed in |

The mouse picks the highlighted row, not the one under the pointer, because the game hides the pointer. The line at the bottom of a panel shows controller buttons once you use a controller.

**Typing with a controller.** While you use a controller, everything that takes text shows a keyboard on screen: room codes, names, passwords and chat. The D-pad moves, A types the letter, X deletes, Y is a space and B goes back. **DONE** at the bottom right saves or sends. A real keyboard works at the same time. Chat and the emote wheel are in the quick menu, which opens when you press both sticks in. Do that next to a portal and the first row takes you through it.

**Your input goes to the panel, not the game.** While one is open, Esc doesn't also open the pause menu, and Enter or a click doesn't act in the level. A key you were already holding still reaches the game until you let it go, and it doesn't move the panel's highlight. The key that closes a panel stays hidden until you let it go. The hiding stops by itself if the game stops drawing frames or another window is in front.

**Alt-tabbing doesn't pause multiplayer.** On Windows, the game's "While you were away" box is turned off while you're in a session, so you come straight back to the game. Single player still shows it. Linux and macOS builds are unchanged.

**The game's own pause menu comes first.** When you open it, any open panel closes, nothing is hidden from the game, and the multiplayer HUD hides until you close it.

## Saved Choices

The menu remembers your name, character, game mode, starting world, story cutscenes, online or local, the public list, the room name, your own room code, favorite and recent rooms, recent servers and characters, the online list's Show and Sort, the Rules and the Options. They're kept in `in-game-menu.ini`:

| System | Folder |
| :--- | :--- |
| Windows | `%APPDATA%\BrainTumblerMultiplayer` |
| Linux | `$XDG_CONFIG_HOME/brain-tumbler-multiplayer`, or `~/.config/brain-tumbler-multiplayer` |
| macOS | `~/Library/Application Support/BrainTumblerMultiplayer` |

These choices win over any the old launcher saved. The password isn't saved. Delete the file to start from the old launcher's settings again. Its PsyNet server and LAN choice don't carry over.

## Other Players in the Menu

Up to 6 other people who are in the multiplayer menu right now stand on your brain, with their names and characters. They can't be hit or talked to, and they leave when they join a game. **Options > Other Players in This Menu** has three settings:

- **ON:** you see each other.
- **HIDE ME:** you see them, and they don't see you.
- **OFF:** nobody is shown, and nothing is sent.

The PsyNet server passes these on, so it needs psynet-server 2.3 or later. On an older one you're alone. [PRIVACY.md](../PRIVACY.md) says what is sent.

## Not Built Yet

- Starting a [dedicated server](dedicated-server.md) from the menu. The Host door always starts a room where you play, so a dedicated server starts with a command

## How It Works

The starter starts the game with `mode = menu` in `brain-tumbler.ini` (`BRAIN_TUMBLER_MODE=menu`). Nothing in the game's program is patched for this. It all goes through the menu level's script, `st.STMU` in level `STMU`.

| Part | File |
| :--- | :--- |
| Labels, door takeover, holding Raz still, the jump | `kSharedLuaHelperChunkMenu` in `src/adapter/lua_bridge_script.h` |
| Panels, input, joining and hosting, the character on the brain | `src/ui/brain_menu.h` |
| Turning and fading the character on show | `__psycoop_brain_menu_turn` and `__psycoop_brain_menu_fade` in `kSharedLuaHelperChunkMenu` |
| The Rules list | `src/ui/menu_rules.h` |
| Read the Rules and the rules pop-up | `src/ui/game_rules.h` |
| Saved choices | `src/core/menu_settings.h` |
| Starting a session | `src/core/session_start.h` |
| Test, with a stand-in for the menu level | `tests/test_brain_menu.cpp` |

### The Menu Level's Script

| Name | What it does |
| :--- | :--- |
| `currentDoor` | The door Raz is standing at: 1 New Game, 2 Continue, 3 Load, 4 Options. `nil` when he isn't at one. Brain Tumbler makes 1 Join, 2 Profile & Options and 3 Host |
| `onItemSelected` | The game calls it when the player picks the door. It sets the state `JumpToDoor` |
| `stateJumpToDoor` | Plays the jump and the camera move, then calls `MainMenuProcessSelection(currentDoor)` |
| `MainMenuProcessSelection(n)` | Starts a new game, continues, loads or opens the options |
| `DrawMainMenuText(n)` | Shows a door's label |
| `PauseMenuControlHandler(1)` | Stops the menu taking input. `0` starts it again |
| `bProfileExist` | 1 with a saved game. Doors 2 and 3 only respond when it's set |
| `bStartPressed` | 1 once the player is past the title screen |

The trigger volumes are numbered the other way round: `tv_door1` is door 4 and `tv_door4` is door 1.

The labels are the strings `GLZZ001TO` to `GLZZ004TO` in `Global.StringTable.Global`. `/AButton/` in a label becomes the player's own key or button.

Without a saved game, the level never creates doors 2 and 3, so the menu adds them the way the level would.

### Order of Events

1. `onItemSelected` is replaced on the level script. Doors 1 to 3 set `__psycoop_menu_door`, which the C++ side reads.
2. The panel opens. Raz and the doors are held still until it closes and its key is up.
3. The session starts while `hold_world_entry` keeps it from loading a level.
4. Once connected, `__psycoop_brain_menu_jump` runs the level's own `JumpToDoor`.
5. At the end of the jump the level calls `MainMenuProcessSelection`. Ours marks the jump finished, and the hold is released.
6. The session loads the level as usual. If the jump never finishes, the hold is released after 10 seconds.

### The Character on the Brain

The menu level only has Raz's own model. Other characters come from the files Brain Tumbler caches from your installed game at startup (`src/mods/character_asset_cache.h`), the same way as in a session.

- `BrainMenu` calls `set_local_character`, which hides Raz and puts the character's model where he stands. `__psycoop_poll_local` keeps it on him every frame. Live scenes show Raz unless **My Character in Cutscenes** is enabled. The jump through a door on the brain always shows your chosen model.
- While Choose a Character is open, `__psycoop_brain_menu_turn(deg)` turns the model a little each frame. It turns upright around the vertical, without the tilt Raz has from the curve of the brain, so the model doesn't swing into the surface. Raz himself is turned directly, and put back the way he faced when the panel closes.
- `__psycoop_brain_menu_camera(1)` switches to another camera slot aimed at the character, a little to the right of the list, and `__psycoop_brain_menu_camera(0)` switches back. The brain's own camera is never changed. The second camera must be the scripted type, `SetCamera(1, 1)` (`kCAMERA_SCRIPT`). Type 0 is the developers' fly camera: while it's on, the game ignores `SetCameraPosition`, `SetCameraOrientation` and `SetCurrentCamera`, so a script can't aim it or leave it. Version 1.9.5 had this fault.
- The network manager leaves the menu level's character alone (`is_intro_or_menu_level`), and puts Raz back when a session ends. The menu then shows the player's character again.
