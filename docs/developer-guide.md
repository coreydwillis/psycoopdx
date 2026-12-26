# Working on Brain Tumbler Without the Game

This is the map for changing Brain Tumbler when you can't run Psychonauts, for example when you only have this repository. It covers where things are, how a frame runs, and what you can and can't check. Some names in the C++ and Lua code still start with `psycoop`, from the multiplayer mod's old name.

Read [Game Internals](game-internals.md) for how the game behaves, and [File Formats](game-files.md) for how to look up game functions, scripts, animations and sounds.

## How One Frame Runs

Each system calls into Brain Tumbler once per drawn frame:

| System | File | Called from |
| :--- | :--- | :--- |
| Windows | `src/core/dll_main.cpp` | `tick_win32_game_frame`, from Direct3D 9 `Present` |
| Linux | `src/adapter/linux_preload_adapter.cpp` | `SDL_GL_SwapBuffers` |
| macOS | `src/adapter/macos_dylib_adapter.cpp` | `flushBuffer` |

All three then do the same steps:

1. `net.tick` reads the player from the game, sends and receives packets, and moves the other players.
2. `gamemode.tick` runs the mode's rules, and `mods.tick` runs Lua mods.
3. The keyboard and mouse are read into an `OverlayKeySnapshot`.
4. `overlay.tick` handles chat, menus and the emote wheel.
5. `tick_gamemode_effects` applies the results to the game, including pausing the player.
6. The overlay is drawn.

The game can stop drawing, for example when its window is hidden. On macOS, timers keep running the steps. On Linux, a thread calls `net.tick_without_game` after 2 seconds without a frame, which keeps a hosted game listed and lets players join, without touching the game. Windows has neither.

The opening movie plays inside step 1 and draws its own frames. Those only run `net.tick_without_game`, so players can join meanwhile. The host shares where a new story is as `storyStart` (waiting, starting or started), and each player plays the movie and loads the first level on their own when it says starting.

**The three files are near copies. A change to one usually belongs in all three.** Shared logic goes in a header that all of them include.

## Where to Make a Change

| To change | Edit |
| :--- | :--- |
| Chat, menus, emote wheel, keys | `src/ui/ingame_overlay_controller.h` |
| Mouse for the emote wheel, and keys kept from the game while a menu panel is open | `src/ui/overlay_mouse.h`, with `src/core/win32_input_hook.h` on Windows |
| How it's drawn | `src/ui/gl_hud_overlay.h` (Linux, macOS) and `src/ui/win32_hud_overlay.h` (Windows) |
| Anything that runs inside the game | `src/adapter/lua_bridge_script.h` |
| A new action the rest of the code can ask the game for | `src/adapter/engine_adapter.h`, then each system's adapter |
| Characters | `src/mods/character_registry.h` |
| Emote animations and voice lines | `src/mods/emote_tables.h` |
| Levels | `src/mods/world_registry.h` |
| Game modes, rules, chat commands | `src/mods/gamemode_manager.cpp`, `gamemode_team_modes.cpp` and `gamemode_scavenger_hunt.cpp` next to it, `src/net/network_manager.cpp` |
| Packets | `src/net/packet.h`, `src/net/network_manager.cpp` |
| Effects on other players | [Effects on Other Players](#effects-on-other-players) |
| Character portraits | [Character Portraits](game-files.md#character-portraits) |
| Settings | `src/core/config.h`, and every launcher |
| Hosting rules, worlds and modes | `src/ui/menu_rules.h`, then [the list for the launcher](#hosting-options) |
| What players read about a mode's rules | `src/ui/game_rules.h`. Change its lines when you change how a mode plays |
| Hosting setup files | `src/ui/hosting_file.h`, and `Hosting` in each launcher |
| [Leftover levels](cut-content.md) | `brain-tumbler/native/levels/cut-levels.cpp`, and `CutContent` in each launcher |
| The launcher (single player settings, graphics and fixes) | `brain-tumbler/`, with its own [development guide](../brain-tumbler/docs/development.md) |

The starters are separate programs that must do the same things (there are no launcher windows any more, see [Launcher to Game](launcher-to-game.md)):

| System | Starter | Logic |
| :--- | :--- | :--- |
| Linux | `launcher/brain_tumbler_multiplayer/__main__.py`, `starter.py`, `setup_window.py`, `dialogs.py` | `core.py`, `network_helpers.py` |
| Windows | `platforms/windows/launcher/Program.cs`, `Starter.cs`, `GameSetupForm.cs` | `MultiplayerCore.cs`, `GameFinder.cs` |
| macOS | `platforms/macos/Sources/BrainTumblerMultiplayer/App.swift`, `Starter.swift`, `GameSetup.swift` | `Sources/LauncherCore/MultiplayerCore.swift`, `GameFinder.swift` |

`parity/features.json` lists where each starter feature is on each system, and `scripts/check_parity.py` fails if one is missing. Windows writes settings to `brain-tumbler.ini`. Linux and macOS pass them as `BRAIN_TUMBLER_*` environment variables. Windows starter code must build as C# 7.3.

The **Online** list in the game's Join menu refreshes every 5 seconds (`kOnlineRefreshSec` in `src/ui/brain_menu.h`). Hosts send their room to the server every 5 seconds, so asking more often shows nothing new.

## The Lua Bridge

Brain Tumbler controls the game by running Lua text in the game's own Lua 4.0. The functions it needs are in `lua_bridge_script.h`, named `__psycoop_*`.

- C++ calls them with `do_string(L, "__psycoop_set_controls_paused(1)")`.
- C++ reads answers from globals, such as `read_global_float(L, "__psycoop_in_hub_portal")`.
- Changing level wipes them. `ensure_helpers` loads them again when `__psycoop_helpers_loaded` isn't set. Anything kept in a Lua global is lost at that point, so keep lasting state in C++.

| Chunk | What's in it |
| :--- | :--- |
| `0`, `0b` | Cutscene skipping, sharing collectibles, doors and kills, control pause |
| `Scenes` | Holding other players' changes during a cutscene, and the story saved before a level loads |
| `1`, `1a` | Sounds, voice lines, messages, pings, emote effects, warping |
| `1b` | Portals, effects on other players, creature sharing |
| `2`, `2b` | Your own character's model and animations, reading your position and state |
| `3` | Other players: creating, moving, naming |
| `3b` | Player collision, items, Collective Unconscious, King of the Mind spots |
| `Lava`, `Exits`, `Ghost` | The lava's surface, keeping players on the round's map, and players who are out |
| `4`, `4a`, `4b` | Combat, difficulty, spectating, scaling, power loadouts, bosses, revive, checkpoints |

### Effects on Other Players

The game plays its own effects for your character. Other players are models without the game's player script, so Brain Tumbler adds theirs:

- `__psycoop_sync_actor_fx` adds objects that stay attached: the punching arm, levitation bubble and beam.
- `__psycoop_sync_actor_particles` starts particle effects. It runs every frame for each player you can see, and picks effects from the player's animation name and the `kFx` bits in `src/sync/sync_types.h`.
- `__psycoop_burst_fx` plays one effect class. At most four run at once, and each stops after 26 ticks.

Use the class the game uses for the same move, and play it as often as the game does. Find classes in [scripts.md](game-reference/scripts.md) by searching for `global.effects`. Check which levels have them: Black Velvetopia has its own versions, named `Global.Effects.BVRaz.BV...`.

| Move | Effect | When |
| :--- | :--- | :--- |
| Ground slam | `PalmBombFX` | Once, when `palmbomb_end` starts |
| Crane chop | `MeleeCraneFX` | Once, when `crane` starts |
| Double jump | `PsiBallRingsBounceFX`, `BallPopFX` | Once per jump (keyed by action sequence) |
| Psi blast | `PsiBlastFX`, `PsiRailFX` | Every 10 ticks at most |
| Hurt | `RazDamageFX` | Every 16 ticks at most |

For a move with one impact, remember the last state and play the effect when it changes, as `__psycoop_fx_slam` does. A timer such as `__psycoop_fx_ready` repeats for as long as the animation lasts.

### Rules for Bridge Code

- **Use Lua 4.0 only.** No `#`, `string.`, `table.`, `for ... in pairs`, `true` or `false`. Use `strlen`, `strsub`, `strfind`, `while`, `next`, and `1` or `nil`.
- **Zero is true.** Compare with `== 1`.
- **Functions can't see outer locals.** Use globals, or `%name` to copy a value in.
- Check that a game function exists before calling it: `if PausePlayerControls then`.
- Check entities with `IsDead(ent) == 1` before using them. A dead one can crash the game.
- Escape any player text you put into a script. Use the existing escaping helpers.
- Keep each chunk well under 32,768 characters. A test checks this, because Microsoft's compiler and the game both have limits.
- Don't undo something you didn't do. The game uses the same flags, so remember what you found and put that back. `__psycoop_set_controls_paused` is an example.

## Pausing the Player and Taking Input

Chat, menus, the emote wheel and some modes stop the player from moving. `locks_controls()` in the overlay says when. `tick_gamemode_effects` then calls the game's `PausePlayerControls`, which is an on/off flag and not a counter.

Pausing doesn't hide the mouse or keyboard from the game's own menus and camera, so the emote wheel also hides input:

| System | Where events are caught |
| :--- | :--- |
| Windows | DirectInput `GetDeviceData` (mouse) and `GetDeviceState` (keyboard) |
| Linux | `SDL_PollEvent` and `SDL_GetRelativeMouseState` |
| macOS | `-[NSApplication nextEventMatchingMask:untilDate:inMode:dequeue:]` |

These rules keep input from getting stuck:

- Only new presses and movement are hidden. Releases always reach the game.
- The wheel closes if the window loses focus, the level changes, a cutscene starts or you disconnect.
- If frames stop for half a second, hiding turns off by itself.
- After a choice, the player stays paused until the button is released, for at most 0.75 seconds.

Windows and macOS can't tell when the game's own pause menu is open, so Brain Tumbler's keys still work there. Linux can, and ignores them.

## Packets

`PacketType` in `src/net/packet.h` lists them all. Numbers are fixed-width and little-endian.

Players can only play together on the same `kProtocolVersion`. Both sides compare it when someone joins, and the online and local lists mark rooms with another one. Raise it by one, in `packet.h` and in each launcher (a test compares them), when players on the last release shouldn't join:

- a packet's layout or meaning changed
- there's a new game mode or shared rule that the last release doesn't know

Once per release is enough. Fixes that work with the last release don't need it.

Don't change `kPacketFormat`, the byte in front of every packet, or the start of the Hello, Welcome and Reject packets. Add fields at the end. An older game must still be able to read them, or it times out instead of being told to update.

Anything received is untrusted. Check lengths, clean text, and check that the sender is allowed to do it.

## Add an Action: Checklist

1. Find a game function for it in [functions.md](game-reference/functions.md), or a class method in [scripts.md](game-reference/scripts.md).
2. Write a `__psycoop_*` function in `lua_bridge_script.h`.
3. Add a virtual function to `engine_adapter.h`, and override it in `dll_main.cpp`, `linux_preload_adapter.cpp`, `macos_dylib_adapter.cpp` and `decomp_engine_adapter.h`.
4. Call it from the network, mode or overlay code.
5. Add a test with a mock adapter. `tests/test_security.cpp` has several.
6. If players see it, update every launcher's guide page, the docs and `parity/features.json`.

## What You Can Check

Without the game:

```sh
cmake -B build && cmake --build build --parallel && ctest --test-dir build --output-on-failure
python -m unittest tests.test_launcher_security tests.test_label_build
python scripts/check_parity.py
python scripts/sync_names.py --check
python scripts/sync_tweaks.py --check
```

Pull requests also build the game library and launcher on all three systems.

| Test | Covers |
| :--- | :--- |
| `test_security` | Overlay, characters, emotes, untrusted input |
| `test_gamemode_and_resilience` | Modes, rules, reconnecting |
| `test_party_modes` | Mode rules in a four-player lobby |
| `test_host_migration` | Another player taking over when the host leaves, on a LAN and through PsyNet |
| `test_coop_scenes` | Story start, shared pickups and powers, save and rejoin, level following, independent travel and cutscenes |
| `test_peer_channel` | Message delivery on a bad connection |
| `test_overlay_mouse` | Emote wheel mouse, hidden input, control pause |
| `test_game_rules` | Reading the rules, and the rules pop-up |
| `test_brain_menu` | Hosting and joining from the [in-game menu](in-game-menu.md) |
| `test_hosting_file` | [Hosting setups](hosting-setups.md): bad files, and that the launcher's list is up to date |
| `test_psynet`, `test_relay_server` | Online connections and the room server |
| `test_discovery_and_entities`, `test_loopback_session`, `test_net_protocol`, `test_sync_table` | Local lobbies, shared world state, packets |
| `test_win32_scanner` | Finding the game's functions on Windows |
| `test_lua_mod_host` | Mods |
| `test_decomp_adapter` | The future native adapter |
| `test_launcher_security.py` | Linux launcher, and rules that apply to all launchers |

### Checking the co-op campaign in the game

The loopback tests request each registered map using a stand-in game. Use two real clients to check the story scripts and characters before signing off on a campaign playthrough.

1. Pick different models. Enable **Profile > My Character in Cutscenes** on only one client. Host **Play Co-op** in an empty slot. Ready up and check that both see the opening movie and start at the Kids' Cabins with the normal starting inventory.
2. Play through Basic Braining. Have the guest collect a figment and the host complete a goal. Check both journals, then check that each new PSI power works on both clients. In live player scenes, check the model on each screen and that control returns afterward.
3. At a camp exit, let the guest leave first. They should return to the host. Then have the host move on while the guest finishes a scene. Check the guest follows, the next objective works and neither player is stuck behind a locked door.
4. Save with **Save the Story**, quit both games and resume the same slot. Join late from the second computer. Check the area, objectives, inventory, powers and collected objects against the previous session.
5. Continue through each mental world, nightfall, the asylum and Meat Circus. Repeat the save check at chapter boundaries. Verify scripted travel, boss defeats, the final scene and return to the menu. Record the first divergent objective, level code, player role and last save if progression stalls.
6. Start a separate Free-Roam game. Check the players can stay in different areas, then reopen the campaign and verify the party loadout stayed out of the story save.

### The Real PsyNet Server

The tests above use their own server. Before a release, run the [PsyNet workflow](../.github/workflows/psynet.yml) by hand: **Actions > PsyNet > Run workflow**. It lists rooms on the public server from Windows, Linux and macOS, then hosts, finds and joins a room there from the built Linux Flatpak with a stand-in game, and checks that the room has a ping, that players in the menu see each other, and that 6 players can join from one connection. Give it the number of a Launcher run to test that build, or leave it empty for the newest release.

`python scripts/check_psynet.py` does the first part from your own computer, and says whether the server is new enough for room pings and other players in the menu. If it gets an answer and the game doesn't, look at the game's settings and which copy is installed.

**Only the game can show** whether an animation looks right, a sound is heard, a function does what its name suggests, or input feels right. Tests use a stand-in for the game. Say in the pull request what wasn't tried in the game.

## Cheats, Tweaks and Fixes

[The launcher](../brain-tumbler/README.md) and multiplayer have the same ones. The code is in [shared/tweaks](../shared/tweaks/README.md). After changing it, run `python scripts/sync_tweaks.py` and `python brain-tumbler/scripts/embed_tweaks.py`.

For a new on/off option, add a line to `src/core/shared_options.h` and a field to `CoopConfig` and the three starters. The menus, chat commands and sync read that list. `tests/test_shared_options.py` fails when an option is missing.

## Hosting Options

The in-game menu's rules are the only list. The launcher's Hosting tab reads a copy, `brain-tumbler/brain_tumbler/core/hosting-options.json`. After changing a rule, a mode or a world, make it again:

```sh
./build/test_hosting_file --write brain-tumbler/brain_tumbler/core/hosting-options.json
```

`test_hosting_file` fails when it's out of date. The three launchers and the game each read setups themselves, and `brain-tumbler/tests/hosting-setup-mistakes.json` checks that they all leave out the same mistakes.

## Scripts

| Script | What it does |
| :--- | :--- |
| `game_files.py` | Reads an installed game. See [File Formats](game-files.md) |
| `check_parity.py` | Checks that every starter has every feature in `parity/features.json` |
| `sync_names.py` | Copies `moderation/blocked-names.txt` into each starter's shared logic and the game library |
| `sync_tweaks.py` | Puts `shared/tweaks/tweaks.lua` into the game library |
| `sync_decomp.py` | Reports new findings in `psychonauts-decomp` |
| `label_build.py` | Gives a test build its own version. See [Test builds](#test-builds) |
| `generate_icons.py` | Makes every icon from the SVG |
| `launch_linux_gog.sh`, `launch_macos_gog.sh` | Start the game with multiplayer, without the starter |

## Releases

Set Brain Tumbler's version in `brain-tumbler/platforms/shared/product.json` and `brain-tumbler/brain_tumbler/__init__.py`, add it to the metainfo file (a finished version replaces its own test versions there), write what's new in `.github/release-notes.md`, and merge that to main. `.github/workflows/tag-release.yml` then tags the merge commit `v<version>` and starts `.github/workflows/release.yml`, which builds every system's files and publishes them as a pre-release. It's offered only in apps where **Get Test Versions** is on. That starts on for versions with a label, like `-rc.1` or `-alpha.0`, and off for the rest. After testing it, edit the release on GitHub and untick **Set as a pre-release** to make it official. If the two files disagree, or the version is older than the newest release, the tag job fails and nothing is released. Pushes to main that keep an already released version do nothing.

The version in `CMakeLists.txt` and `launcher/brain_tumbler_multiplayer/__init__.py` is the multiplayer part's own version. Raise it when multiplayer changes. It doesn't decide who can play together: that's [`kProtocolVersion`](#packets).

Before publishing, the release workflow gives every file a GitHub attestation, which players can [check](code-signing.md). If that step fails, nothing is published.

### Test builds

Between releases, main's version ends in `-alpha.0`, like `2.1.0-alpha.0`. `tag-release.yml` never publishes those. Once a version is released, move main to the next one.

The Launcher and CI Build workflows run `scripts/label_build.py` first. It adds the workflow's run number and the commit, like `2.1.0-alpha.0+128.7120afe`. The launcher, the top left of the brain, the multiplayer log and the file names all show it. Each workflow counts its own runs, so compare the commit as well. Update checks ignore the part after the `+`.

To label a build you make yourself, run `python scripts/label_build.py <number> <commit>` on a clean checkout, and don't commit what it changes.

A new test Flatpak replaces the one that's installed. Before build numbers were added, test Flatpaks were on the `master` branch and stayed installed beside the release, which kept opening the old one. Remove one of those with `flatpak uninstall io.github.coreydwillis.brain-tumbler//master`.

### Updates on Linux

The Linux app updates from a signed Flatpak repository on the website, at `/flatpak/repo/`. The [Pages workflow](../.github/workflows/pages.yml) builds it with `scripts/flatpak_repo.py` each time, from the `.flatpak` files of the releases:

- `stable` is the newest official release.
- `beta` is the newest release of any kind, for people who installed the test version.

Making a pre-release official moves it to `stable` in a few minutes. Nothing has to be uploaded. Only releases with the current app ID are used.

The updates are signed with the `FLATPAK_GPG_KEY` repository secret, made once with `scripts/make_flatpak_key.sh`. Without it, the website has no update source and builds everything else.

Bazaar, `flatpak update` and **Update Now** all use this source. Flatpak doesn't let an app update itself to a version with more sandbox permissions, so after such a change players have to update in their app store. Say so in the release notes.

`brain-tumbler/scripts/test_flatpak_repo.sh` installs, updates and restarts a built Flatpak from a source of its own. The Launcher workflow runs it.

Pushing a `v*` tag yourself still starts a release too, and `release.yml` can be run by hand from Actions with the tag's name.

## Build Workflows

The workflows in `.github/workflows` use GitHub's own actions, like `actions/checkout`. GitHub retires the old Node versions those actions run on, and a build that still uses one shows a warning such as "Node.js 20 is deprecated" and later stops working. To keep that from happening:

- Every action is on its newest major version. All of them run on Node 24, except `actions/jekyll-build-pages`, which runs in Docker and has no Node version to retire.
- `.github/dependabot.yml` checks the actions every week and opens one pull request when any of them has a newer release. Merge it once its checks pass.
- When you add a workflow step, use the newest major version of the action. The action's own page on GitHub lists it.

To keep checks fast:

- A new push to a pull request cancels the CI Build, Platform Parity and Launcher runs it replaces.
- CI Build and Launcher skip a merge to main when its files are identical to a pull request that already passed them (`scripts/already_tested.sh`). Direct pushes get the full build. A merged change's downloadable builds are on its pull request's run.
