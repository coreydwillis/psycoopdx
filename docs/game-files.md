# Psychonauts File Formats

What Brain Tumbler knows about the game's files, so you can work on it without the game installed. Everything here was worked out by reading an installed copy. The repository holds names and layouts only, never game content.

For names, search the generated lists in [game-reference](game-reference/):

| List | What it answers |
| :--- | :--- |
| [functions.md](game-reference/functions.md) | Which functions can a game script call, and with what arguments? |
| [scripts.md](game-reference/scripts.md) | Which classes exist, in which levels, and what methods do they have? |
| [animations.md](game-reference/animations.md) | Which animations can a level load? |
| [skeletons.md](game-reference/skeletons.md) | Which animations fit which character models? |
| [models.md](game-reference/models.md) | Which models can a level load? |
| [sounds.md](game-reference/sounds.md) | What sound effects and music can be played? |

## Look Up More With `game_files.py`

If you have the game, `scripts/game_files.py` reads it without changing anything:

```sh
python scripts/game_files.py list dartnew/dance      # find files by name
python scripts/game_files.py scripts RankPower       # a class, its methods and levels
python scripts/game_files.py names Dart              # every name and text a script uses
python scripts/game_files.py functions Camera        # functions with Camera in the name
python scripts/game_files.py reference               # rebuild docs/game-reference
```

Set the game folder with `--game` or `PSYCHONAUTS_DIR`. The `functions` command reads the Windows GOG `Psychonauts.exe`. If you don't have the game, ask someone who does to run a command and paste the result.

## Where Things Are

| Path | Contents |
| :--- | :--- |
| `Psychonautsdata2.pkg` | 13,490 loose files: animations, textures, shaders, animation events |
| `WorkResource/Scripts/packfile/common.lpf` | 32 scripts that are always loaded |
| `WorkResource/PCLevelPackFiles/<LEVEL>.ppf` | One level's models, textures and scripts |
| `WorkResource/PCLevelPackFiles/<LEVEL>.apf` | One level's animations |
| `WorkResource/Sounds/*.icb`, `*.isb` | Sound cue names, and the sounds themselves |
| `WorkResource/Localization/<Language>/*.lub` | Compiled Lua tables with the text of each spoken line |

All numbers are little-endian. For the PS2 disc, see [Cut Content](cut-content.md#the-disc).

## `.pkg` Package

The header is 512 bytes and starts with eight `u32` values: magic, version, end of the index, file count, folder offset, folder count, names offset, extensions offset. Then:

- **File records**, 16 bytes each: `u8`, `u16` extension offset, `u8`, `u32` name offset, `u32` data offset, `u32` size. The data isn't compressed.
- **Folder nodes**, 12 bytes each: a letter, a padding byte, then five `u16` values: lower letter, higher letter, next letter, first file, end file. Folder paths are stored as a search tree, one letter per node.
- **Names**, then **extensions**, as zero-terminated text.

## `.lpf` and `.ppf` Scripts

A script is stored as a `u16` name length, the name, a zero byte, a `u32` size, and a compiled Lua 4.0 chunk that starts with `1B 4C 75 61 40`.

Differences from standard Lua 4.0:

- Instructions are 16 bits: 6 for the opcode, 10 for the argument. This limits the size of one function, so Brain Tumbler's own scripts are split into chunks.
- Numbers are 32-bit floats. Whole numbers above 16,777,216 lose precision.

The source name is always `(none)` and there are no line numbers, so the game's script errors don't say where they happened.

## `.ppf` Textures and Models

Textures come first, after `TPAK`. Models and scripts come after `MPAK`. Names are lowercase with backslashes.

**A texture** is a `u16` name length (counting the final zero), the name, 44 bytes of header, then the pixels, largest size first. The header is eleven `u32` values, counted from 0:

| Position | Meaning |
| :--- | :--- |
| 1 | Pixel format: 0 BGRA, 1 BGR, 2 RGB565, 3 ARGB1555, 4 ARGB4444, 9 DXT1, 10 DXT3, 11 DXT5 |
| 2 | 1 for a kind of texture Brain Tumbler doesn't read. Skip these |
| 4, 5 | Width, height |
| 6 | Number of sizes stored |
| 0, 3, 7 to 10 | Unknown |

**A model** is a `u16` name length, the name, a `u16` that has always been 3, a `u32` size, then the `.plb` file.

### `.plb` Model

It starts with `CYSP`, followed by the names of its textures and a tree of joints. After `HSEM` come the parts. Each part is drawn with one texture:

1. Material header, which starts 70 bytes before the point count, or 86 bytes before if its first `u32` is `0x0102....`. The `u16` at byte 8 is probably the texture number.
2. `u32` point count, then 16 bytes a point: three floats for x, y, z, and 4 bytes that are probably the packed normal.
3. `u32` 0, `u32` number of texture coordinate sets (always 1 so far), and a float scale.
4. Texture coordinates, two `i16` a point. Divide by 32767 and multiply by the scale. Values outside 0 to 1 wrap around.
5. In some parts, 12 more bytes a point, unknown.
6. `u32` 0, `u32` index count, `u32` unknown, then `u16` indices.

The indices are one triangle strip. Repeated indices join separate pieces, and every second triangle is flipped. Triangles that face away aren't drawn, and pixels with low alpha are skipped. Y is up and most characters face +Z. `salamander.plb` is stored upside down, facing +X.

A model can hold simpler copies of itself for use far away. Drawing them all puts them on top of each other. In `squirrel.plb`, parts 1 and 2 are the full model and parts 3 to 5 are the copy.

This was worked out from the bear, cougar, squirrel and salamander in `CAGP.ppf`. Other models haven't been checked.

#### Joints and Skin

Each joint in the tree is a `u16` number, a `u32` name length, the name, six floats, 2 unknown bytes and a `u32` child count, then the children. The floats are the position and the rotation in degrees (x, then y, then z) from the parent joint. A `u32` joint count comes before the tree. A file can have more than one tree: Raz's hat and backpack have their own.

After a part's indices come two more indices, then:

1. `u16` 0, `u16` number of joints the part uses, `u16` most joints per point (1 or 2)
2. A `u16` for each joint. Add `0x1000` for the second tree, `0x2000` for the third
3. 56 bytes for each joint, unknown
4. 12 bytes a point: 4 bytes, then two floats that add up to 1. The third byte picks the joint for the first float and the second byte the joint for the second float, both from the list in step 2

This was checked by posing all 100 playable characters with their own animations. Characters made to stand come out with their feet at height 0.

### Character Size and Height

`visual_scale` in `src/mods/character_registry.h` is the size a character is drawn at. The sizes keep the model under about 300 units tall and 340 wide while it stands and walks. Raz is 123 tall and Sasha 261.

`SetScale` sizes the whole object and `SetSkeletonScale` the bones inside it, and the game multiplies them. Use one, not both.

A model is placed with its origin at Raz's feet. Some animations go below that, so `__psycoop_anim_lift` in `src/adapter/lua_bridge_script.h` lists how far to raise the model for each one. The value is the middle of the lowest points over the animation, in the model's own units. To raise another character, add its animation there. If the character has an animation of itself standing, use that instead: Fred sat at a table in his old ones.

## Character Portraits

The launcher windows made portraits for their character picker from the player's own game files, so none are in the repository. The windows are gone and nothing shows portraits now. The Linux and macOS code is kept for a picker in the game; the Windows code went with its window, and is in the history before it was removed:

| System | File | Cache folder |
| :--- | :--- | :--- |
| Linux | `launcher/brain_tumbler_multiplayer/portraits.py` | `~/.cache/brain-tumbler-multiplayer/portraits` |
| Windows | Removed (was `platforms/windows/launcher/PortraitExtractor.cs`) | `%LOCALAPPDATA%\BrainTumblerMultiplayer\portraits` |
| macOS | `platforms/macos/Sources/LauncherCore/Portraits.swift` | `~/Library/Caches/BrainTumblerMultiplayer/portraits` |

A character's source decides how its portrait is made:

| Source | Portrait |
| :--- | :--- |
| A file name, such as `raz.dds` | The picture the game shows beside dialogue, from `textures\ui\sayline heads\` |
| A path that starts with `textures/` | A square cut from a larger picture, such as a boss health bar. The position is in the crop table |
| A path that ends in `.plb` | The 3D model, drawn from the angle in the model view table |

Don't cut a portrait out of `textures\characters\`. Those are flat skins that wrap around a model, not pictures.

A model view has a texture for each part (empty to skip it), a turn and a tilt in radians, the point to look at, and half the width of the view in game units. To aim at a head, use the middle of the head's points.

After changing a portrait that players may already have, raise the number in the `.portraits_v4` marker in both files. Without the marker, model portraits are drawn again. Other portraits are only made if they're missing, so changing one of those also needs code to delete the old file. `tests/test_launcher_security.py` checks that the angles and marker match.

## `.jan` Animation

The `u16` at byte 10 is the length in frames. Playback is 30 frames per second. The joint tree starts at byte 18. Each joint is:

1. `u32` name length, then the name
2. `u16` track count, then each track: `u16` type, `u16` key count, and the keys
3. `u16` child count, then each child joint

| Track type | Key |
| :--- | :--- |
| 0 | `u16` frame, three floats: position |
| 1 | `u16` frame, four floats: rotation as x, y, z, w |
| 2 | 14 bytes, probably scale |
| 3 | 8 bytes, unknown. In version 200 the value alone is 8 bytes |

About a quarter of the files are the older version 200 (the `u32` at byte 4). Their joint count is the `u32` at byte 36 and the joint tree starts at byte 80. Frame numbers are `u32`. A track with a key count of 0 is followed by one value without a frame, which holds for the whole animation.

An animation fits a model only if both have the same joints in the same order. With the wrong one, the character doesn't move. [skeletons.md](game-reference/skeletons.md) lists what fits what, and `test_every_character_animation_fits_its_skeleton` checks all 100 characters against it. The only exception is two of Napoleon's own animations, which have two eyelid joints the other way round. Similar characters can still differ: the Milkman looks like Boyd, but his crate adds 10 joints.

When a character has no fitting animation, `src/mods/character_asset_cache.h` can build one from the player's own game files:

- `kRetargets` converts another character's animation to this skeleton.
- `kMerges` completes an animation that covers only part of the body, such as a nod, with the character's idle animation.

Raise the number in the `.brain_tumbler_cache_v19` marker after changing which files are extracted or built. Otherwise players who already have the older files won't get the new ones. Some animations aren't in any level's `.apf` list. Leave the `.apf` name empty for those, and they're found through the package's own folder list.

## Sounds and Voice Lines

Cue names in `.icb` files are UTF-16. A spoken line is named like `BBAP008RA`:

| Part | Meaning |
| :--- | :--- |
| `BB` | Where it's from, such as `CA` for camp or `GL` for anywhere |
| `AP` | The conversation |
| `008` | The line number |
| `RA` | Who speaks: `RA` is Raz, `LI` Lili, `DO` Dogen, `SA` Sasha, `MI` Milla |

The same name is the key for its text in the `.lub` tables. A cue is only heard if its sound bank is loaded. Brain Tumbler writes these as `CUE@bank` and loads the bank first.
