# Brain Tumbler Documentation

The guides are split into two groups. **Player guides** are for anyone who wants to install Brain Tumbler and play. **Under the hood** is for modders, server hosts, and anyone curious about how it works.

## Player Guides

Start here if you just want to play.

- [Getting Started](getting-started.md): install Brain Tumbler, host a game, and join your friends.
- [In-Game Menu](in-game-menu.md): host, join, and change settings from the main menu with the brain. An early version.
- [Hosting Setups](hosting-setups.md): host from Brain Tumbler, and import or export the settings as a JSON file.
- [Cut Content](cut-content.md): play leftover levels from your own PS2 disc.
- [Launcher Options and Where They Live in the Game](launcher-to-game.md): where each setting from the old launcher window went.
- [Game Modes & Characters](multiplayer-modes.md): all 14 modes, all 100 characters, and every chat command.
- [macOS Guide](macos-guide.md): playing on a Mac, including crossplay with Windows and Linux friends.
- [Discord Invites](discord.md): Join and Invite to Join from Discord. See what friends see and how to turn it off.
- [Troubleshooting](troubleshooting.md): fixes for common problems and how to report a bug.

## Under the Hood

For the technically curious, modders, and server hosts.

- **[How Brain Tumbler Works](how-it-works.md): the best place to start.** How Brain Tumbler hooks into the game, syncs players, and connects over the internet.
- [Multiplayer Architecture](multiplayer.md): independent levels, Area Host authority, shared progression, and sync tables.
- [Game Networking](networking.md): how messages are delivered, working with older versions, and what the host checks.
- [Technical Architecture](architecture.md): code layers and the two-phase plan for native decomp support.
- [Game Internals](game-internals.md): the game's Lua 4.0 engine, packfiles, and per-platform binary hooks.
- [Psychonauts File Formats](game-files.md): how the game stores scripts, models, textures, animations and sounds, how portraits are made, and [searchable lists](game-reference/) of what's in the game.
- [Host a PsyNet 2 Server](psynet-2.md): use your own server, and how online connections work. The server is in [psynet-server](https://github.com/coreydwillis/psynet-server).
- [Dedicated Server](dedicated-server.md): run a room where the host doesn't play, including on a Linux server with no monitor.
- [Host Admin Guide](server-admin-guide.md): in-game host commands, player voting, and Always-On Host Mode.
- [Online Matchmaking Design](online-matchmaking-design.md): the original plan for online lobbies, before PsyNet 2.
- [Nebula Integration](nebula-integration.md): adding Brain Tumbler to the Nebula GOG app.
- [Lua 5.4 Modding API](modding-api.md): write and hot-reload your own `mods/*.lua` scripts.

## Contributing & Planning

- **[Working on Brain Tumbler Without the Game](developer-guide.md): the map for making changes.** Where everything is, the rules for game scripts, and what you can test.
- [Development Guide](development.md): build from source, run the tests, and sync findings from `psychonauts-decomp`.
- [Roadmap](roadmap.md): what works today and what's coming next.
- [Code Signing Policy](code-signing.md): how releases are built, and how to check a download.
- [Terms of Service](../TERMS.md) and [Privacy Policy](../PRIVACY.md): the rules for online play, and what information is used.
