This release keeps co-op players together through the story, lets you pick your cutscene model, adds support for playing leftover levels from your own PS2 disc, fixes persistent green rings under other players, sets recommended camera FOV to 90, and fixes the Windows elevation error on GOG installs.

You need your own copy of Psychonauts from GOG or Steam.

## What's new

- **Shared co-op story flow.** Play Co-op starts cleanly with the opening movie, Kids' Cabins, normal equipment, and story scenes enabled. The host leads area travel so the party stays together through the campaign, while Free-Roam Hangout and party modes keep independent travel.
- **Cutscene model choice.** Players can choose which character model appears in cutscenes.
- **Leftover PS2 levels.** Extract and play leftover levels directly from your own PS2 disc.
- **Fixed persistent green rings.** Removed the continuous ring emitter that stayed stuck under remote players during levitation, telekinesis, and clairvoyance, while keeping the rolling ball mesh, power auras, and one-shot double-jump bounce/pop.
- **Fixed Windows elevation error on GOG installs (#272).** Brain Tumbler now launches `Psychonauts.exe` with `RunAsInvoker` in both Single Player and Multiplayer so Windows overrides the `RUNASADMIN` registry layer written by GOG's offline installer.
- **Recommended camera FOV set to 90.** Updated recommended Enhanced Graphics defaults across Windows, macOS, and Linux from 115 degrees to 90 degrees.
- **Cleaner Settings menu.** Shortened and tightened the Settings menu across platforms.

## Install

| System | File |
| :--- | :--- |
| Windows | `Brain_Tumbler_..._Windows_Setup.exe` |
| Mac | `Brain_Tumbler_..._macOS.dmg` |
| Steam Deck, Bazzite and other Flatpak systems | **Install Test Version** on the [Linux page](https://coreydwillis.github.io/brain-tumbler/linux.html) |
| Ubuntu, Debian, Mint | `Brain_Tumbler_..._Linux_amd64.deb` |
| Arch | `brain-tumbler-...-x86_64.pkg.tar.zst` |

The Windows files aren't signed yet, so your browser or Windows may warn about them. [What to do about it](https://coreydwillis.github.io/brain-tumbler/docs/troubleshooting.html#your-browser-or-windows-warns-about-the-download).

If something goes wrong, [open an issue](https://github.com/coreydwillis/brain-tumbler/issues/new/choose).
