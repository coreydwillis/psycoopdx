# Cut Content

The US PS2 disc of Psychonauts still has 11 test levels and early maps that the PC game doesn't. Brain Tumbler can convert them from your own disc image and start them on Windows, Linux and macOS.

Brain Tumbler has no game files and doesn't download any. You need your own copy of the PS2 disc, as an `.iso` file.

## Play the Levels

1. In Brain Tumbler, open **Settings > Cut Content**.
2. Choose your PS2 disc image. Converting takes a few seconds and adds about 180 MB to the game folder.
3. Pick a level, and choose **Play Level**.

**Remove** takes the levels out again. The disc image is only read, and none of the game's own files are changed.

- **Nothing is saved** while you play a leftover level, so your story stays as it was. Settings you change in the game may not stay. Close the game to go back to your story.
- They work in single player, with the original game. The Recomp engine and multiplayer don't have them.
- Your gameplay options and cheats work in them.

| Level | What's there |
| :--- | :--- |
| ActionLand | A gym for testing Raz's moves |
| ActionLand at Night | The same gym with night lighting |
| Combat Test | Several fighting areas |
| Early Asylum Room | A small room |
| Early Lungfishopolis Arena | Scenery only |
| Early Nightmares | The largest one. Scenery only |
| Bottle Arena | An empty round arena |
| Fire Cave | An empty cave with fire outside |
| Gravity Cube | A cube with gravity on every side |
| Rounded Gravity Cube | The same with rounded edges |
| Collision Test | Has no lights, so it's black |

The levels were never finished. Many objects do nothing, because their scripts aren't in the PC game. The teleport pads in ActionLand and Combat Test use a script written for Brain Tumbler. Early Lungfishopolis Arena crashed once in 28 test runs, and the cause isn't known.

Only the US release works, SLUS-21120.

## How It Works

`brain-tumbler/native/levels/cut-levels.cpp` is a small program that all three launchers run:

```text
cut-levels check IMAGE        says which disc it is
cut-levels add IMAGE GAME     converts every level into the game folder
cut-levels list GAME          the levels that are ready to play
cut-levels remove GAME        takes them out
```

It prints one line for each step, with tabs between the words. `note` lines say what was left out of a level.

For each level it writes `<LEVEL>.ppf` and `<LEVEL>.apf` beside the game's own. `brain-tumbler-cut-content.txt` in the same folder records the name, size and checksum of each converted file. If another mod replaces a file, Brain Tumbler leaves it alone when removing levels and stops before converting again. It prepares the new files in a temporary folder before replacing any levels. If a conversion is interrupted, make sure no converter is running before moving the leftover 'brain-tumbler-cut-content.tmp' folder out of the level folder.

A new `.ppf` starts as a copy of a PC level's, which brings Raz's scripts, models and textures. The program then takes out that level's own script and adds the scene, models and textures from the disc. The `.apf` is a plain copy.

`sources()` in the program lists each disc and its levels. To support another one, add it there.

### Starting a Level

The launcher puts `cut_level_<name>` first in `PSY_TWEAKS`. `PsyLauncherCutLevel` in [`tweaks.lua`](../shared/tweaks/tweaks.lua) then loads the level from the start menu.

The game saves by itself when a level starts, which would replace the player's story. So the graphics library turns saving off first, and the level doesn't start if it can't:

- **Windows:** `block_saves` in `d3d9_proxy.cpp` changes the game's save function to return at once.
- **Linux and macOS:** `psysaves.h` sends anything written to a save or profile to `/dev/null`, and saves can't be removed or renamed.

## The Disc

`RESOURCE.PAK` holds the files. All numbers are little-endian.

| Offset | Contents |
| :--- | :--- |
| 0 | `0xFEFE0003` |
| 4 | Number of files |
| 12 | For each file: hash of its name, offset divided by 4, size |

There are no names. A name is hashed in lowercase with forward slashes, such as `workps2/levels/cmbt.pl2`, with Bob Jenkins's one-at-a-time hash. Each letter is added as a signed byte.

### `.pl2` Models

The same as a [`.plb`](game-files.md#plb-model), except for:

- **Parts:** the points are PS2 graphics (VIF) packets. Each batch has positions in slot 2, normals in 3, colors in 4, and texture coordinates from 5. In a strip, a batch repeats the last two points of the one before.
- **Collision:** triangle numbers are 3 bytes in place of 4.

What the PC game needs in a part:

- one set of texture coordinates for each texture, and one even without a texture
- colors exactly when part flag `0x40` is set
- tangents when any of the flags `0x960000` is set, or the part has a reflection

Parts that bend with a skeleton aren't converted, so a few characters are missing.

### `.ps2` Textures

`PS2`, a type byte, width, height, and the offset of the palette, then one byte for each pixel. The palette has 256 RGBA colors with bits 3 and 4 of the index swapped, and alpha from 0 to 128. With `0x80` in the type, the pixels are in the order of PS2 graphics memory.
