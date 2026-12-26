# Hosting Setups

A hosting setup is everything you choose when hosting: the game mode, the world, the room and every rule. You can set it up in three places, and they all use the same settings:

- **In the game:** Host a Game. See [In-Game Menu](in-game-menu.md).
- **In Brain Tumbler:** Settings > **Hosting**, or **Host a Game** on the front page. **Start Hosting** starts the game and opens the room.
- **In a JSON file:** export one from the Hosting tab, change it in a text editor, and import it again.

The game and the Hosting tab remember the same last setup, so a change in one shows in the other. The room's password isn't saved, so type it each time.

## Import and Export

**Export** saves the setup on the page. If it has a password or a room code, Brain Tumbler asks whether to put them in the file. Leave them out if you're sharing it.

**Import** checks the file first. A setting that doesn't exist, or can't have that value, is left out and named. The rest is used. A setup can't change your PsyNet server, your name or anything outside hosting.

## The File

```json
{
  "format": "brain-tumbler-hosting",
  "version": 1,
  "game_mode": "hide_and_seek",
  "start_level": "CAMA",
  "story_cutscenes": false,
  "room_name": "Friday Night",
  "who_can_join": "friends",
  "port": 27777,
  "rules": {
    "round_time_sec": 240,
    "enemies_attack": false
  }
}
```

`format` and `version` are required. You can leave out the rest: a missing rule goes back to normal, and other missing settings stay as they are. The file can be up to 64 KB.

| Setting | Values |
| :--- | :--- |
| `game_mode` | A mode's id, such as `freeroam`, `coop` or `hide_and_seek`. A mode from a Lua mod starts with `mod_` |
| `start_level` | A world's code, such as `CAMA`. Boss Rush, and co-op without all 48 areas unlocked, pick their own |
| `story_cutscenes` | Co-op only. New setups play story scenes by default. Set to `false` to skip them. |
| `room_name` | Up to 48 bytes, without `=`, `#`, `;`, `[` or `]`. Empty uses your name |
| `who_can_join` | `anyone` (public list), `friends` (online, not listed) or `network` (your network only) |
| `room_code` | 4 to 32 letters, digits, dashes or underscores. Empty makes a new one each time |
| `password` | Up to 64 bytes. Only in files that were exported with it |
| `invites_include_password` | `true` or `false` |
| `port` | 1024 to 65535 |
| `rules` | Any rule by its `brain-tumbler.ini` name |

`coop_save_slot` is `slot1`, `slot2`, `slot3`, `none` to not save, or empty for the story played last.

[hosting-options.json](../brain-tumbler/brain_tumbler/core/hosting-options.json) lists every mode, world and rule, with its normal value and limits.

## Start With a File

The multiplayer starter hosts with a setup when you give it `--host`:

| System | Command |
| :--- | :--- |
| Windows | `& "$env:LOCALAPPDATA\Programs\Brain Tumbler\multiplayer\BrainTumblerMultiplayer.exe" --host setup.json` |
| macOS | `"/Applications/Brain Tumbler.app/Contents/Helpers/BrainTumblerMultiplayer.app/Contents/MacOS/BrainTumblerMultiplayer" --host setup.json` |
| Linux | `brain-tumbler-multiplayer --host setup.json` |

A [dedicated server](dedicated-server.md#use-a-hosting-setup) can use one too.
