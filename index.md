---
title: Home
description: "Launcher and multiplayer for the original Psychonauts (2005) on Windows, Linux, Steam Deck and Mac."
---

<div class="hero">
  <div class="hero-header">
    <img class="hero-icon" src="{{ site.icon | relative_url }}" alt="Brain Tumbler icon">
    <div>
      <span class="hero-badge">Windows / Linux &amp; Steam Deck / Mac</span>
      <h1>Brain Tumbler</h1>
    </div>
  </div>
  <p class="hero-lead">Launcher and multiplayer for the original 2005 <em>Psychonauts</em>. Set the game up for a modern computer, or play it online with friends. Free, and no game files are included, so everyone needs their own copy from GOG or Steam.</p>
  <div class="hero-actions">
    <a class="btn btn-primary" href="{{ site.releases_url }}">Download</a>
    <a class="btn btn-secondary" href="{{ '/docs/getting-started.html' | relative_url }}">Getting Started</a>
    <a class="btn btn-secondary" href="{{ '/docs/multiplayer-modes.html' | relative_url }}">Modes &amp; Characters</a>
  </div>
</div>

Versions marked **Pre-release** on the [downloads page]({{ site.releases_url }}) are newer, but less tested in the real game.

## Single Player

- **Run it properly on a modern computer.** Pick your resolution, and fix the spinning camera and controller problems.
- **Make it look better.** See further, with sharper textures, a wider view and anti-aliasing.
- **Play your way.** Fix bugs in the original game, calm the wild animals or turn on cheats.

## Multiplayer

- **Play the story together.** Start from the beginning or resume a saved story. Everyone follows the host between areas and shares PSI powers, ranks and collectibles.
- **Split up in Free-Roam.** In Free-Roam Hangout, one player can be in the Milkman Conspiracy while another is in Black Velvetopia.
- **Choose from 100 characters.** Raz, the campers, the teachers, the bosses and more.
- **Switch to a party mode.** Hide & Seek, Tag, Battle Royale, Floor Is Lava, Boss Rush, races and others.
- **Mix systems.** Windows, Linux, Steam Deck and Mac players can join the same game.

## Install

<div class="card-grid">
  <a class="card" href="{{ site.releases_url }}">
    <h3>Windows 10 &amp; 11</h3>
    <p>Run <code>Brain_Tumbler_&lt;version&gt;_Windows_Setup.exe</code>. It finds your GOG or Steam copy.</p>
  </a>
  <a class="card" href="{{ '/linux.html' | relative_url }}">
    <h3>Linux &amp; Steam Deck</h3>
    <p>Install it in your app store on Steam Deck and Bazzite, or use the <code>.deb</code> on Ubuntu and Debian, or the <code>.pkg.tar.zst</code> on Arch.</p>
  </a>
  <a class="card" href="{{ '/docs/macos-guide.html' | relative_url }}">
    <h3>Mac</h3>
    <p>Open <code>Brain_Tumbler_&lt;version&gt;_macOS.dmg</code> and follow the Mac guide.</p>
  </a>
</div>

The [Code Signing Policy](docs/code-signing.md) says how releases are built, and how to check a download.

## Start a Game

1. Open Brain Tumbler and click **Multiplayer**. It starts *Psychonauts* on its main menu, the brain with doors. Set your name and character at the middle door, **Profile & Options**.
2. To host, walk to the right door, **Host a Game**. Pick a mode, choose **Start Hosting**, and send friends the room code. `/invite` in chat shows it.
3. To join, walk to the left door, **Join a Game**. Pick a public room, or choose **Join by Code**.

The [In-Game Menu guide](docs/in-game-menu.md) covers every option.

Everyone should be on the latest version. You don't need to forward any ports.

## Handy Controls

| What it does | Windows / Linux | Mac |
| :--- | :--- | :--- |
| Multiplayer menu | `F2` | `⌥2` |
| Chat and commands | `F3` or `/` | `⌥3` or `/` |
| Emote wheel | `B` | `B` |
| Drop a waypoint | `F5` | `⌥5` |
| Switch character | `F6` | `⌥6` |
| Teleport to a friend | `F7` | `⌥7` |

The [full list of modes, characters and commands](docs/multiplayer-modes.md) has the rest.

## Need Help?

[Troubleshooting](docs/troubleshooting.md) covers antivirus warnings, connection problems and where to find the log. For anything else, [open an issue](https://github.com/coreydwillis/brain-tumbler/issues).
