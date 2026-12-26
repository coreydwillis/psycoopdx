# Game Modes & Playable Characters

## Built-In Game Modes

**Free-Roam Hangout** is the default. Friends can join and hang out there, then the host picks what to play from **Choose a Mode** in the `F2` menu. To play the story with its normal progress and saves, pick **Co-op Campaign** in Host a Game instead: the Hangout unlocks every power and area, and a story save only loads when the room starts in Co-op Campaign.

Switch modes before launch or live in-game as Host with **`F11`** (Linux/Windows) / **`⌥-`** (macOS), and start/restart competitive rounds with **`F10`** / **`⌥0`**:

### 1. Co-op Campaign (`coop`)
**Host a Game > Play Co-op** starts or resumes one shared story. The host leads the group between areas. Explore the current area together, collect items and unlock PSI powers as you play. Everyone shares story flags, goals, inventory pickups, collectibles and powers, including players who join later.

- **Moving between areas:** Take the normal exits. If a guest is still in another area after a short wait, their game loads the host's area. A guest watching a scene finishes it first. If the group takes different exits, the host's destination wins. Use **Go to a Teammate** to meet up within the area.
- **Independent travel:** Pick **Free-Roam Hangout** to explore different levels. The advanced Free-Roam Override and dedicated servers also allow independent travel.
- **Natural Gated Progression (Default):** A new Co-op Campaign starts where the game does: the opening movie, then the Kids' Cabins (`CAKC`). A saved one continues in its last level, without the movie. It respects Psychonauts' natural gated world progression unless the Host enables **Override Gated Progression (Free-Roam)** in the launcher or live via `/freeroam on` (which unlocks all 48 maps and the Hub Psychic Warp Portal).
- **Saving:** The story saves by itself in the slot you picked. See [Saving a Co-op Story](#saving-a-co-op-story).
- **Opening Story Cutscene & In-Game Cutscenes:** The opening movie (`INTRO.bik`) plays for everyone when a new story starts. Turn it off with **Opening Story Movie** in the rules. **Play Co-op** keeps scenes inside levels on. When hosting from **Advanced**, use **Story Cutscenes** to change this for the group.
- **My Character in Cutscenes:** Each player can turn this on in **Profile** to use their chosen model in live scenes that animate the player. It starts off. Prerecorded movies and scenes that use separate actors keep their original characters. Other models may move differently from Raz.
- **Waiting for Everyone:** A new story first loads the Main Grounds as a waiting room. When every player is ready (**I'm Ready** in the `F2`/`⌥2` menu, or `/ready`), a 5-second countdown runs and the story starts for all of them. The host can start without the rest with `F10`/`⌥0` or **Start the Story Now**. Nothing done in the waiting room is kept, and the camp's exits are closed. If someone stops being ready, or a new player joins, the countdown stops. To start at once instead, turn off **Wait for Everyone** in the rules. Saved stories, dedicated servers and games that start anywhere but the Kids' Cabins never wait.
- **Joining During a Cutscene:** Players who join during the opening movie see it from the start, then go into the story without waiting for the host. If the host is still in the menu, they wait there. In a level, each player watches their own scenes. Changes other players make to the level wait until your scene ends. If a scene never ends, use `/unstuck`.
- **Map Join / Leave Notifications:** Players automatically get a chime and HUD alert whenever a teammate joins or leaves the map they are currently in.
- **Co-op Discovery Feed:** Shows a banner and plays a sound whenever a teammate reaches a new PSI Rank (`RankUpPsi`) or unlocks a new PSI Power (`Find_PSI`).
- **Psychic Rally (`F4` / `⌥4`):** Using a quick-emote near teammates (`<= 4m`) triggers a **Psychic Rally** that restores **+2 Mental Health** with a cyan sparkle aura (5-second cooldown).

### Party, Sandbox & Competitive Modes (All 8 PSI Powers, Auto 3-Slot Kits, Key Items & All 48 Maps Unlocked)
All of the sandbox and competitive modes below automatically unlock all 8 PSI powers, equip the 3 most useful PSI powers for your mode and role into your 3 Quick-Pick slots (`RMB`, `E`, `Q`, re-equippable anytime via `/loadout`), unlock all key Psychonauts inventory items (Psychic Portal, Smelling Salts, Cobweb Duster, Dowsing Rod, Dream Fluff, Mental Magnet, and Ford's Bacon), open all 10 Collective Unconscious mental doors, and enable all 48 playable Psychonauts maps and the Hub Psychic Warp Portal so players can jump straight into any arena with full gear. Every rule below can be customized from the Host launcher or live via slash commands.

#### Saving a Co-op Story

There are three save slots, on the host's computer. **Host a Game > Play Co-op** shows what's in each one: the last area, the PSI rank and when it was saved. Pick one with a story to go on with it, or an empty one to start a new story. **Play Without Saving** starts a story that isn't kept.

- **It saves by itself** when the host enters an area, every minute, and when the host leaves. A message says so in each new area, and also says if the story isn't being saved.
- **To save it any time,** the host opens the quick menu with `F2` (`⌥2` on macOS) and picks **Save the Story**, or types `/save`. The row shows the slot, or **NOT SAVED**. Picking it for a story with no slot puts it in the first empty one.
- **What's kept:** the last area, PSI rank, powers, arrowheads, collected items and story progress. Going on starts everyone at the beginning of that area, not at the exact spot.
- **Changing modes:** Switching away from Co-op saves the story in its current slot and disconnects that slot from the session. To continue with earned powers, return to the brain and pick the slot under **Play Co-op**. A live switch back from a party mode keeps that session's unlocks.
- **Only the host's copy counts.** The same host has to open the story again. Everyone who joins gets its progress.
- **Save in the game's own pause menu** is for single player. It doesn't save the co-op story.
- **To empty a slot,** highlight it and press `X` twice (`X` on a controller too). The old story stays in the saves folder as `slot1-erased.save` until you erase that slot again. To get it back, rename it to `slot1.save`.
- A slot that says **Can't Be Read** has a story from another version or a damaged file. Nothing is saved over it.

In **Advanced**, **Save Slot** sets the same thing. **Latest** goes on with the story played last, or starts your first one. Hosting from Brain Tumbler uses this setting too.

| System | Saves folder |
| :--- | :--- |
| Windows | `%LOCALAPPDATA%\brain-tumbler-multiplayer\saves` |
| macOS | `~/Library/Application Support/BrainTumblerMultiplayer/saves` |
| Linux | `~/.local/share/brain-tumbler-multiplayer/saves` |

### 2. Hide & Seek (`hide_and_seek`)
- Host starts a round (`F10` / `⌥0` or `/hidestart [LEVEL]`) with customizable **Hiding Countdown** (`5-120s`), **Round Length** (`30-600s`), **Starting Seekers** (`1-3`), **Caught Hiders Join Seekers** (expanding team vs classic hunt), and **Seeker Start Map** (defaults to `CAMA` Main Hub).
- When the Seeker Start Map differs from the Arena Map, Seekers hold in the Seeker Start Map while Hiders scatter in the Arena, and Seekers automatically warp into the Arena the moment the hiding countdown ends.
- The bottom-right **Psychic Radar** automatically hides opposing teams during active Hide & Seek so Seekers can't see Hiders.
- Seekers earn **+100 pts** per tag (plus **DOUBLE TAG!** / **UNSTOPPABLE!** streak banners and **+150** win bonus); surviving Hiders earn **+250 pts**. Everyone hears it when only one Hider is left.
- **Censors:** turn on **Seekers Look Like Censors** (`hide_censors`) and everyone who seeks turns into a Censor until the round ends. With caught Hiders joining the Seekers and a 5-second countdown, it's a growing swarm with hardly any hiding.

### 3. Figment Hunt (`figment_hunt`)
- Collectible point race (first to 200 pts or highest score when timer ends): **Figments +10**, **First Find +15**, **PSI Cards / Vaults / Baggage +25**.
- Items stay collected, so each new round moves to another of the 17 maps with figments. All of them come up before any repeats. `/modeset hunt_maps 0` stays on the same map. The first round is played where the host is, or on one of those maps if there are no figments there. `/huntstart <world>` always uses the map you name.
- Everyone starts next to the host, after 3, 2, 1, GO.

### 4. King of the Mind (`king_of_the_mind` / `koth`)
- A golden 3D Thought Bubble **Psychic Beacon** spawns in the arena (tracked on the Psychic Radar) and shifts to a new zone every **30 seconds**.
- Hold the beacon on your own (`<= 2.8m`) to score **+10 pts/s**. While players from different sides share it, nobody scores.
- **Shove them out:** punches, slams and PSI powers push other players without hurting them. The host's own PvP setting comes back after the round.
- Lead changes trigger **NEW KING!** announcements. Reach the host's score goal or finish with the highest score when time runs out. The default is **200 points in 180 seconds**.

### 5. Mental Race (`mental_race` / `race`)
- Everyone is moved to a shared start line where the host stands and held there for a 3-2-1-GO countdown, which begins once all players have loaded (or after 20 seconds). The round clock starts at GO.
- A 5-checkpoint course placed on real spots across the map, in the order that makes the shortest run. Maps without enough known spots get a loop around the players. Each player's next checkpoint is shown as a 3D Thought Bubble beacon in-world and a cyan blip on the Psychic Radar (`CP 1/5` .. `CP 5/5`).
- Clearing each checkpoint awards **+25 pts** (`PsiCard` sound). The first player to finish wins and gets **+100 pts**. The others then have 20 seconds to finish for **+60** in second place, **+30** in third, and **+10** after that.
- If nobody reaches the leader's next checkpoint for a minute, it moves to the start line.

### 6. Co-op Boss Rush Gauntlet (`boss_rush`)
- Fight all 7 bosses back-to-back with your Co-op team: **Linda the Lungfish (`LLLL`)**, **Oleander's Brain Tank (`NIBA`)**, **Kochamara (`LOCB`)**, **Den Mother (`MMDM`)**, **Jasper Rolls (`THFB`)**, **El Odio (`BVMA`)**, and **The Butcher (`MCBB`)**.
- Automatically unlocks all 8 PSI powers, all key items, Co-op Psychic Revive, and Shared Co-op Healing while tracking a live count-up speedrun clock (`STAGE 1/7` .. `STAGE 7/7`) and Boss HP / Target HUD bar.
- Boss Rush always plays the scenes in the boss levels, even with **Story Cutscenes** off, because they bring in the bosses and start the fights. Each player can skip them with the game's own skip button.
- Linda stays in her lair when she's beaten. Her stage is finished when the team has left the lair for her mind (`LOMA`).
- Boss Rush advances automatically after a credited defeat, whichever player is running the boss's area. The host takes that player's word for it, because the boss only runs in their game. A boss that disappears with more than 20% health left only counts as beaten after about 17 seconds, because some bosses hide between phases. Use `/nextboss` or **Boss Rush: Next Boss Stage** in the F2 menu to skip a stalled stage. Skipped stages and stages before a practice start give no points or merits. A full clear requires beating every boss in the run.
- The host can choose the bosses, how many there are and shared lives in the [mode settings](#mode-settings). The five best times for each set of bosses are kept in `boss-rush-times.txt`, next to the co-op saves on the host's computer. `/bossbest` shows them.

### 7. Psychic Crown (`keep_away` / `crown`)
- A golden 3D **Psychic Crown** relic spawns at a varied map landmark (tracked by a golden `CROWN` radar blip and 3D beacon while unclaimed).
- Touch the relic to claim the crown, surround yourself with a golden/psychic aura, and earn **+5 pts/s** while evading rivals.
- **Taking it:** touch the holder (`<= 1.55m`), once their **2.5-second steal shield** is over, or knock them out. A knockout gives the crown to whoever landed the last hit in the past 8 seconds. If nobody did, or the holder leaves, it drops where they stood. PvP is on during the round, and the host's own setting comes back after it.
- **It gets more valuable:** whoever takes the crown gets **25 pts**, plus 15 for every 10 seconds the holder had it (`crown_step`), up to **150**. The panel shows what it's worth.
- The host chooses the score goal, which defaults to **200 points**.

### 8. Floor Is Lava (`floor_is_lava` / `lava`)
- Climb to high ground before each 5-second **Psychic Lava** wave erupts. Your live HUD displays your exact altitude above or below the rising lava line (`ALTITUDE: +1.8m (SAFE)` vs `DANGER - CLIMB!`).
- A red sheet shows how high the lava is. It is faint between waves, when it rises to the height of the next one, and bright while it can eliminate you.
- Anyone below the lava during a wave is out. Surviving a wave gives **+30 pts**, and the last Psychonaut standing wins **+150 pts**. If the lava takes everyone who is left at once, whoever was highest wins.
- **A fair start:** everyone starts together at the lowest place on the map, and waits there for 3, 2, 1, GO. The host's game tries the lowest collectibles within 80 m and the lowest place anyone has stood, and uses the first one with solid ground. That takes a few seconds in the first round on a map. If it picks a bad place, stand somewhere better and send `/markspot`. With [spots of your own](#your-own-spots) on a map, the lowest one is used.
- **It fits the map:** the lava rises in even steps and stops just under the highest place players can get to, with about a quarter of the round left. The host's game judges that from the highest collectible within 80 m. If someone stands somewhere higher, the lava follows, and it remembers that place for later rounds with the same gravity, speed and size, until the session ends. With nothing to go by, such as on a dedicated server, it stops 4.6 m up until someone climbs higher.
- **Knock players in:** punches, slams and PSI powers push other players back without hurting them. Knocking someone into the lava gives **+40 pts**. The host's own PvP setting comes back after the round.

### 9. Psychic Freeze Tag (`freeze_tag` / `freeze`)
- 1 to 3 rotating **Taggers** (`initial_seekers`) freeze **Runners** in Psychic Stasis on contact (**+25 pts** per freeze, pausing the frozen player's controls and highlighting them in pulsing cyan on the Psychic Radar).
- **Team Thaw Rescue:** Any unfrozen Runner who runs up to a frozen teammate (`<= 2.4m`) **thaws** them back into the match (**+25 pts** rescue bonus + **2.5-second thaw shield**). A freeze lasts at least 1.5 seconds, so two Runners standing together can't undo it at once.
- **Head start:** Taggers can't move for the first 8 seconds, and the round clock starts after that.
- **Bigger groups get more Taggers:** at least one for every 5 players, even if the host's **Starting Seekers** is lower.
- Taggers win (**+150 pts** + Win) if every Runner is frozen at the same time; unfrozen Runners win (**+100 pts** + Win) if at least one Runner is still free in the arena when the round timer expires.

### 10. Psychic Hot Potato (`hot_potato` / `potato` / `bomb`)
- One player starts holding a ticking **Psychic Bomb** with a shrinking fuse (`15s -> 12.5s -> 10s -> 8s` across waves) and a pulsing red `BOMB` radar marker.
- Run into any alive rival (`<= 1.45m`) after the **1.5-second pass shield** expires to hand off the bomb for **+20 pts**.
- When the fuse hits zero, the Psychic Bomb detonates (`FirestartingDetonate` SFX), eliminating the holder. Every surviving player earns **+30 pts** per wave, and the last Psychonaut standing wins **+150 pts** + Win.

### 11. Psychic Battle Royale (`battle_royale` / `br`)
- **Slow-Fall Sky Drop:** Every round begins with all players gliding slowly down from high in the sky into the map (`WASD` to steer your landing spot, releasing automatically the moment your feet touch ground or when the 12-second Sky Drop timer ends).
- **Shrinking Golden Safe Zone:** A golden 3D Safe Zone beacon pulses in the arena and smoothly shrinks its safe radius over time. Players caught outside the zone take **Psychic Storm** damage every 2 seconds, and anyone who stays outside for 30 seconds is out, while Friendly Fire PvP is live across the map.
- **Auto Combat Loadout:** Automatically equips **PSI-Blast (`RMB`)**, **Shield (`E`)**, and **Levitation (`Q`)** into your 3 power slots. A knockout gives **+40 pts** to the player who landed the last hit, if it was in the last 8 seconds and the host saw them attack nearby. Players on 1.6.0 or older don't report hits, so knocking them out gives no points. The **Last Mind Standing** wins **+150 PTS** + Win. If time runs out, the best score among the players still in wins. The next round starts by itself.
- **Hits instead of health:** set **Hits Until You're Out** (`br_hits`) to 3 and everyone is out after three hits, for a game of dodgeball in a shrinking ring. Hits push but don't hurt, and each gives **+10 pts**. A hit counts if the host saw the attacker attack nearby, and not within 1.5 seconds of the last one. The storm still hurts.
- **Teams:** with **Red and Blue Teams** (`br_teams`), the round is over when one side has nobody left. If time runs out, the side with more players left wins, then the one with more points.

### 12. Free-Roam Hangout (`freeroam` / `hangout`)
- A relaxed open-world sandbox across all 48 playable Psychonauts maps with all 8 PSI powers, all key items, all 10 Collective Unconscious doors, the Hub Psychic Warp Portal unlocked, and a peaceful world: enemies don't attack, harmless animals can't be hurt, and dangerous animals leave you alone. If you host with different settings in **Rules** or `brain-tumbler.ini`, yours are used. Switching to another mode puts the normal rules back.
- Drop Diablo-style portals (`/townportal`, `/cuportal`, `/dropportal`), trigger character emotes with the `B` Radial Emote Wheel, toggle enemies back on anytime with `/peaceful off` (or `/enemiesattack on`), challenge friends with `/duel`, or hide the HUD for group screenshots with `/photo`.

### 13. Capture the Brain (`capture_brain` / `brain`)
- Always red against blue. Each team has a brain in a jar, about 45 m apart when the map has room, and everyone starts next to their own.
- Walk up to the other team's jar to take their brain, then carry it to your own jar. The first team to 3 wins (`brain_goal`), or the one with the most when time runs out. A tie goes on for one more minute, and the next brain wins.
- Touch a thief to stop them, and the brain goes straight home. They get a 2-second head start first. A thief who's knocked out drops the brain. Their team can pick it up again, yours can send it home by touching it, and after 15 seconds it goes back by itself.
- Friendly fire is on during the round, but teammates can't hurt each other. The radar and the markers in the world show where to go: the brain to take, your jar when you have it, and your own brain when it's gone.

### 14. Scavenger Hunt (`scavenger_hunt` / `scavenger`)
- 16 items are spread over the Kids' Cabins, Campgrounds, Lodge, GPC & Wilderness, Reception, Boathouse, Sasha's Lab and Asylum Grounds, two on each. The first player to find them all wins. `scav_items` sets a shorter list.
- Everyone starts together at the Campgrounds, after 3, 2, 1, GO.
- Everyone finds their own. Taking an item leaves it there for the others.
- You can move between those eight maps on foot, or with `/goto <map>` and the world list in the `F2` menu. The rest of the game is closed until the round ends.
- The panel shows how many you have, your time, and which maps you haven't finished. The results show the winner's time. A hunt ends after 30 minutes if nobody finishes.
- The items are thought bubbles this mode puts on the map, in the same places for everyone. They aren't the ones from Ford's scavenger hunt, so your story save doesn't matter and doesn't change.
- It's not in the Party Playlist, because it takes a while.

### Starting and Finishing Rounds
- **Starting:** the host presses `F10` (`⌥0` on macOS) or picks **Start Round** in the `F2` menu. Rounds don't start just because someone joined. To have them start by themselves, set **Start a Round** to a number of players (`/autostart 4`). Once that many are in the game, the round starts 10 seconds later. A round also starts once everyone is ready (`/ready`). On a [dedicated server](dedicated-server.md) and with the Party Playlist on, rounds start by themselves with 2 players.
- **Losing all your health:** it works the same way in every mode with rounds. Your character dies, turns into a glowing figment, and comes back after about 5 seconds with full health, where you last stood. Until then you can't tag, score or carry anything. It doesn't cost a life. In Battle Royale it puts you out of the round instead. In Boss Rush and Co-op a teammate can revive you. Drowning and falling out of the map still work the game's own way.
- **Being out:** in modes that put players out (Floor Is Lava, Hot Potato, Battle Royale, classic Hide & Seek, and modes from mods that do), you die the same way, and then fly around as a figment until the round is over. Move as usual, and look up or down to climb or dive. You fly about as fast as you run. Nothing can hurt you, and you can't hurt anyone. `/spectate` still follows another player. A Seeker can't see figments, because one could give away a hiding place. In Freeze Tag, players who are caught stay frozen where they are, because teammates have to reach them.
- **The winner:** whoever won cheers and then dances, and can move at any time to stop. Nobody can be hurt between rounds. Everyone who's out sees **BACK IN 7** count down, then returns with full health to the last place they stood. Teammates of the winners come back right away to celebrate.
- **The break:** the next round starts 30 seconds after the last one. The host can change that with **Break Between Rounds** or `/roundbreak` (10 to 120 seconds), or choose to start each round by hand (`/roundbreak off`). After Boss Rush, the host always starts the next run.
- **Talking to characters:** nobody can start a conversation with a character in these modes, because it would take over their camera and controls. Co-op, Free-Roam Hangout, Boss Rush and modes from mods keep conversations.
- **Results:** when a round ends, the scoreboard shows the podium, the MVP, who held the crown or bomb the longest, who ran the most, and what fits the mode: the most finds, passes, knockouts or steals, the closest escape from the lava, or how long each boss took. `/lastround` shows them again.
- **Ready early:** between rounds, the next one starts as soon as everyone is ready (`/ready`, or **I'm Ready** in the `F2` menu). Otherwise it starts when the time runs out.
- **Matches:** `/firstto 5` plays until someone has won 5 rounds (2 to 10, or `off`). Turning it on sets everyone's wins to 0. After a match is won, the next round starts a new one.
- **Coming back:** a player who drops out and rejoins with the same name keeps their wins. If the same round is still going, they also keep their score and their place in it, including having been found.

### Mode Settings
The host can change these with `/modeset <name> <value>` or on the **Match** page of the `F2` menu. `/modeset` lists the ones for the current mode, and `/modeset reset` puts them all back. Changes made in a game last until it ends.

To keep a setting, change it before hosting in **Host > Rules**.

| Setting | Mode | What It Changes | Normal | Range |
|---|---|---|---|---|
| `potato_fuse` | Hot Potato | First fuse, in seconds | 15 | 8 to 30 |
| `potato_shrink` | Hot Potato | Seconds the fuse loses each wave | 2.5 | 0 to 5 |
| `koth_move` | King of the Mind | Seconds before the beacon moves | 30 | 10 to 90 |
| `lava_rise` | Floor Is Lava | How far the lava rises each wave (0 fits the map) | 0 | 0 to 600 |
| `lava_rest` | Floor Is Lava | Seconds before each wave | 6 | 3 to 15 |
| `lava_time` | Floor Is Lava | Seconds the lava stays | 5 | 3 to 15 |
| `zone_start` | Battle Royale | Safe zone size at the start | 2800 | 1000 to 6000 |
| `zone_end` | Battle Royale | Safe zone size at the end | 260 | 150 to 900 |
| `crown_step` | Psychic Crown | Points the crown gains every 10 seconds someone holds it | 15 | 0 to 50 |
| `hunt_maps` | Figment Hunt | Whether each new round moves to another map (1 is on, 0 is off) | 1 | 0 or 1 |
| `potato_pass` | Hot Potato | How close you have to be to pass the bomb | 145 | 80 to 300 |
| `race_laps` | Mental Race | Laps around the course. The time limit grows with them | 1 | 1 to 5 |
| `boss_count` | Boss Rush | How many bosses a run has, picked at random from the ones that are on | 7 | 1 to 7 |
| `boss_lives` | Boss Rush | Lives the team shares. Each knockout takes one, and the run ends when they're gone (0 is unlimited) | 0 | 0 to 15 |
| `boss_linda`, `boss_tank`, `boss_kochamara`, `boss_den_mother`, `boss_jasper`, `boss_odio`, `boss_butcher` | Boss Rush | Whether that boss can come up | 1 | 0 or 1 |
| `hide_sight` | Hide & Seek | Every this many seconds, the Seekers see a random hider from behind for 3 seconds. Nobody can be caught while they look (0 is never) | 0 | 0 to 120 |
| `race_air` | Mental Race | How high the checkpoints float, for a race with Levitation | 0 | 0 to 600 |
| `brain_goal` | Capture the Brain | Brains a team needs to win | 3 | 1 to 10 |
| `scav_items` | Scavenger Hunt | Items to find | 16 | 4 to 16 |
| `br_hits` | Battle Royale | Hits until you're out (0 uses health) | 0 | 0 to 10 |
| `hide_censors` | Hide & Seek | Whether Seekers look like Censors | 0 | 0 or 1 |
| `koth_teams`, `crown_teams`, `br_teams` | King of the Mind, Psychic Crown, Battle Royale | Red and blue [teams](#teams) | 0 | 0 or 1 |

Distances are in game units, with 100 to a metre.

### Your Own Spots

King of the Mind, Mental Race and Capture the Brain place their beacons, checkpoints and jars around a map's collectibles, and on some maps that's an odd place. To choose the places yourself, host a game, stand somewhere good and send `/markspot`. Do it at least twice on a map, up to 12 times. From then on your spots are used there, whenever you host. Mental Race needs at least four, each 6 m from the start.

They're kept in `arena-spots.txt`, in the same folder as the Co-op saves, one per line: the level, then x, y and z. You can copy lines from a friend's file.

### Teams

King of the Mind, Psychic Crown and Battle Royale can be played in red and blue teams. Turn on **Red and Blue Teams** in the mode's settings. The next round starts in teams. Capture the Brain is always played in teams.

- A team's points count together. The first team to the target score wins, or the last one standing in Battle Royale, and everyone on it gets the win.
- Sides are kept even. To ask for one, use **My Team** in the `F2` menu or `/team red`, `/team blue` or `/team auto`. It counts from the next round. Anyone who joins late goes to the smaller team.
- Teammates can't hurt or push each other, or steal the crown from each other. On the radar they're red or blue.
- In King of the Mind, teammates in the beacon take turns scoring, so standing there together isn't faster. It does make the beacon harder to take.

### Game Modes From Mods
A mod can add its own game modes. They appear in the mode lists with the built-in ones, in **Host a Game** too, and only the host needs the mod. The Party Playlist includes the ones with a time limit when there are enough players. `/playlist skip <id>` leaves one out. See the [Modding API](modding-api.md#game-modes).

### During a Round
- **Joining mid-round:** in Floor Is Lava, Hot Potato and Battle Royale, a player who joins after the round started sits it out and plays from the next round. In Hide & Seek they can still hide during the countdown. After that they join as a Seeker, or sit the round out if caught hiders don't become Seekers.
- **Staying on the map:** during a round everyone stays on the round's map. The game's own exits lead back to it, near where the player was, and `/hub`, `/goto`, `/warp`, `/tp` and portals wait until the round ends. The host's game brings back anyone who is somewhere else. Going to the main menu still works. This covers every mode except Co-op Campaign, Free-Roam Hangout, Boss Rush, which moves between maps, and modes from mods. Scavenger Hunt has eight maps, and you can go anywhere in them. In Hide & Seek, Seekers can still wait on their own map while everyone hides.
- **Not making it back:** a player who is still away from the arena after 45 seconds is out in Floor Is Lava, Hot Potato and Battle Royale. In Hide & Seek a hider counts as caught. If nobody who chases is left in the arena for 45 seconds in Freeze Tag or Hide & Seek, someone there takes over.
- **The next round:** it stays in the arena (Figment Hunt moves to a new map), even if the host has left, and brings back anyone who is somewhere else. King of the Mind, Mental Race, Figment Hunt, Psychic Crown and Floor Is Lava wait up to 30 seconds for the host to load before the clock starts.
- **Who goes first:** the first seeker, tagger or bomb holder is picked at random, and the role then rotates each round. If two players are in reach at the same moment, the closer one counts.
- **Votes:** a `/vote` for a mode or a rule can't start during a round, so a round can't be cut short or have PvP switched mid-fight. A vote that started before the round and passes during it applies when the round ends. World votes already worked this way.
- **Chaos Mutators:** `/chaos off` puts back the host's own gravity, speed, scale, collision, PvP and one-hit KO settings. Switching to Co-op, Free-Roam or Boss Rush ends a mutator, and the Party Playlist doesn't roll one for Boss Rush. In a playlist, Boss Rush is one random boss instead of the whole run, and the team has 10 minutes to beat it. A mutator can't change during a round of a mode that turns PvP on, such as Battle Royale or King of the Mind. Those manage PvP themselves.
- **Round length:** Battle Royale follows the host's round time (60 to 360 s after the sky drop).

## Psychic Merit Badges, Smart Lobby Ready-Checks, Party Chaos & Quality of Life
- **Per-Mode & Role 3-Slot PSI Power Loadouts (`/loadout`):** Every mode and role (such as Hide & Seek Hiders getting Invisibility/Levitation/Confusion while Seekers get Clairvoyance/Levitation/PSI-Blast, or Battle Royale fighters getting PSI-Blast/Shield/Levitation) automatically maps its 3 best powers into `RMB`, `E`, and `Q` once per round without overwriting manual remaps mid-round or touching Gated Story Co-op progression.
- **Psychic Merit Badges (`/merits`, `/title <name|next|clear>`):** Earn 10 session achievements across all 14 modes (**First Catch**, **Crown Thief**, **Untouchable**, **Mind Duelist**, **Mind Collector**, **Psychic Champion**, **Psychic Medic**, **Astral Sprinter**, **Boss Slayer**, and **Camp Legend**) with golden unlock announcements and equippable `<Title>` badges shown next to your name on the `F9` Roster (also accessible via `F2` Quick Menu and Lua 5.4 Mod API).
- **Smart Lobby Ready-Check (`/readycheck [sec|cancel]`):** Host starts a synced 20-second Ready-Check banner across the whole lobby with a dynamic `F2` Quick Menu **I'm Ready** button. Once 100% of players confirm Ready, the match automatically launches a 3-2-1-GO! countdown (and starts the active competitive round if waiting).
- **Chaos Mutators (`/chaos`):** sets of silly rules for everyone. The host picks one in the `F2` menu or with `/chaos <number>`:

  | Number | Name | What it does |
  |---|---|---|
  | 1 | Moon Giants | 50% gravity, 160% size |
  | 2 | Tiny Turbo | 55% size, 165% speed |
  | 3 | Heavy Brawlers | 150% gravity, 125% size, collision and PvP |
  | 4 | Glass Cannon | 150% speed, one-hit KO |
  | 5 | Psychic Anarchy | 75% gravity, 135% size, 135% speed, collision and PvP |
  | 6 | Turbo | 150% speed |
  | 7 | One-Hit KO | One hit knocks you out |
  | 8 | Bumper Brawl | Collision and PvP |

  - **Two at once:** `/chaos 1 6` stacks two that don't change the same thing.
  - **Voting:** with `/chaos vote`, or **Vote for Chaos Rules** in the `F2` menu, everyone picks the next round's rules after each round. There are two single sets, a stacked pair and normal rules. Pick in the `F2` menu or with `/pick <number>`. A tie is settled at random, and if nobody picks, the rules stay as they are. The Party Playlist's Chaos setting always asks, and rolls the next set if nobody picks.
  - The `F9` player list shows the rules that are on.
- **Random Party Mode (`/randommode` / `/shuffle`):** The host can roll a random party mode. All 13 come up once before any repeats. Use `/randommode` or `F2 -> Roll Random Party Mode`.
- **Multiplayer Lobby Map & Mode Voting (`/vote <mode|world>`, `/yes`, `/no`):** Any connected player (Host or Client) can propose switching modes (e.g. `/vote potato`, `/vote lava`) or warping the lobby to a map (`/vote milkman`, respects Co-op Gated mode and active competitive round locks). A live 20-second countdown banner (`VOTE: <label> (X/Y YES, Zs) - /yes or /no`) and dynamic `F2` Quick Menu **Vote YES / Vote NO** buttons appear for everyone; strict majority (`> 50%`) executes automatically.
- **Server-Wide Gravity, Player Speed, Character Scale & One-Hit KO:** Scale gravity (`25%`..`200%`, including **50% Moon Gravity**), player movement/animation/levitation/grind speed (`50%`..`250%`, including **150% Turbo Speed**), character size (`50%`..`175%`, including **Tiny** and **Giant** modes), or enable **One-Hit KO Hardcore Mode** (`/onehit on|off`) across the entire lobby from any launcher, `F2` Quick Menu, or `/gravity`, `/moon`, `/speed`, `/turbo`, `/scale`, `/tiny`, `/giant`, and `/onehit`.
- **Session Leaderboard & MVP (`/mvp`):** View cumulative session wins and points across all rounds played with top-3 podium rankings (`/mvp`, `/leaderboard`, or `F2 -> Session Leaderboard & MVP`).
- **Synced Psychic Countdown (`3... 2... 1... GO!`):** Host can trigger a synchronized countdown (`/countdown [3-10]`, `/cd`, or `F2 -> Start 3-2-1-GO! Psychic Countdown`) with a big pulsing banner and synchronized audio chimes for races, boss fights and group photos.
- **Shared Team Psychic Checkpoints:** Drop a glowing emerald 3D Checkpoint Beacon + radar marker anywhere in a map (`/checkpoint`, `/cp`, or `F2 -> Drop Team Checkpoint Here`) so any teammate can warp right back with `/returncp` or `F2 -> Warp to Team Checkpoint`.
- **Teammate Spectate Mode (Ghost Cam):** Toggle invisible third-person ghost camera behind any teammate in your current level via `/spectate [player|next|off]` (alias `/spec`) or `F2 -> Spectate Teammate`. Auto-switches if your target leaves and restores your saved position and visibility when exiting.
- **Multiplayer Photo Mode:** Hide the status bar, toast feed, mode scoreboard, radar, roster, and hotkey strip for group screenshots via `/photo [on|off]` (alias `/hud`) or `F2 -> Photo Mode`, while keeping `F2`, `B` (Emote Wheel), and `F3` interactive whenever opened.

---

## All 100 Playable Characters (Available in Every Level)

On first launch, Brain Tumbler caches the roster's models, textures, and animations in WorkResource from your installed copy of *Psychonauts*. Alternate characters use the same controls and abilities as Raz. Available animations and voice lines vary by character. Oversized models are scaled to fit the default gameplay camera, and models that would sink into the floor are raised onto it. Only the picture changes: every character moves and collides like Raz.

Cycle characters live in-game with **`F6`** (Linux/Windows) / **`⌥6`** (macOS), or via `/char <name>`:

| Command | Character | Mesh Path |
| :--- | :--- | :--- |
| `/char raz` | Razputin Aquato | `characters/dartnew.plb` |
| `/char lili` | Lili Zanotto | `characters/lili.plb` |
| `/char dogen` | Dogen Boole | `characters/dogen.plb` |
| `/char sasha` | Sasha Nein | `characters/sasha.plb` |
| `/char milla` | Milla Vodello | `characters/milla.plb` |
| `/char ford` | Ford Cruller | `characters/janitor.plb` |
| `/char oleander` | Coach Oleander | `characters/coach.plb` |
| `/char boyd` | Boyd Cooper | `characters/boyd.plb` |
| `/char straitjacket` | Straitjacket Raz | `characters/dart_straightjacket.plb` |
| `/char bobby` | Bobby Zilch | `characters/bobbyziltch.plb` |
| `/char censor` | Censor | `characters/censorlevel1.plb` |
| `/char sheegor` | Sheegor (Turtle Lady) | `characters/sheegor.plb` |
| `/char loboto` | Dr. Loboto | `characters/drloboto.plb` |
| `/char gman` | G-Man | `characters/gman.plb` |
| `/char gloria` | Gloria Von Gouton | `characters/gloria.plb` |
| `/char fred` | Fred Bonaparte | `characters/fredbonaparte.plb` |
| `/char chloe` | Chloe Barge | `characters/chloe.plb` |
| `/char benny` | Benny Fideleo | `characters/benny.plb` |
| `/char maloof` | Maloof Canola | `characters/maloof.plb` |
| `/char mikhail` | Mikhail Bulgakov | `characters/mikhail.plb` |
| `/char phoebe` | Phoebe Love | `characters/phoebe.plb` |
| `/char quentin` | Quentin Hedgemouse | `characters/quentin.plb` |
| `/char vernon` | Vernon Tripe | `characters/vernon.plb` |
| `/char matador` | El Odio (Matador) | `characters/matador.plb` |
| `/char napoleon` | Napoleon Bonaparte | `characters/napoleon.plb` |
| `/char bvraz` | Velvetopia Raz (Neon Rig) | `characters/bv_raz.plb` |
| `/char ninjaford` | Ninja Ford | `characters/janitorninja.plb` |
| `/char chefford` | Chef Ford | `characters/janitorcook.plb` |
| `/char kidcoach` | Young Oleander | `characters/kidcoach.plb` |
| `/char cobra` | El Cobra (Luchador) | `characters/luchalibre_cobra.plb` |
| `/char butcher` | The Butcher | `characters/butcher.plb` |
| `/char fredtshirt` | Casual Fred (Unused Model) | `characters/fredbonaparte_tshirt.plb` |
| `/char crystal` | Crystal Flowers | `characters/crystal.plb` |
| `/char elton` | Elton Fir | `characters/elton.plb` |
| `/char nils` | Nils Lutefisk | `characters/nils.plb` |
| `/char jt` | J.T. Hoofburger | `characters/jt.plb` |
| `/char kitty` | Kitty Bubai | `characters/kitty.plb` |
| `/char franke` | Franke Athens | `characters/franke.plb` |
| `/char clem` | Clem Foote | `characters/clem.plb` |
| `/char scoutford` | Scoutmaster Ford | `characters/janitorscoutmaster.plb` |
| `/char skipperford` | Admiral Ford | `characters/janitorskipper.plb` |
| `/char tiger` | El Tiger (Luchador) | `characters/luchalibre_tiger.plb` |
| `/char dragon` | El Dragon (Luchador) | `characters/luchalibre_dragon.plb` |
| `/char eagle` | El Eagle (Luchador) | `characters/luchalibre_eagle.plb` |
| `/char edgar` | Edgar Teglee | `characters/edgarteglee.plb` |
| `/char crispin` | Crispin Whytehead | `characters/crispenwhitehead.plb` |
| `/char becky` | Becky (Stagehand) | `characters/becky.plb` |
| `/char jasper` | Jasper Rolls (Critic) | `characters/jasper.plb` |
| `/char phantom` | The Phantom | `characters/phantom.plb` |
| `/char denmother` | Den Mother | `characters/denmother.plb` |
| `/char squirt` | Rainbow Squirt | `characters/rainbowsquirt.plb` |
| `/char kochamara` | Kochamara (Ultra Coach) | `characters/ultracoach.plb` |
| `/char knifethrower` | Knife Thrower | `characters/knifethrower.plb` |
| `/char augustus` | Augustus Aquato | `characters/razdad_evil.plb` |
| `/char demonbunny` | Meat Circus Bunny | `characters/bunnydemon.plb` |
| `/char burlycensor` | Burly Censor | `characters/burlycensor.plb` |
| `/char bulldog` | Bulldog Painter | `characters/bvpainterbulldog.plb` |
| `/char knight` | Hearty Knight | `characters/ww_heartyknight.plb` |
| `/char milka` | Milka Phage | `characters/milka.plb` |
| `/char chops` | James Chops | `characters/chops.plb` |
| `/char elka` | Elka Doom | `characters/elka.plb` |
| `/char bear` | Camp Bear | `characters/bear.plb` |
| `/char cougar` | Camp Cougar | `characters/cougar.plb` |
| `/char elodio` | El Odio | `characters/bull.plb` |
| `/char linda` | Linda | `characters/lungfish.plb` |
| `/char megacensor` | Mega Censor | `characters/megacensor.plb` |
| `/char squirrel` | Camp Squirrel | `characters/squirrel.plb` |
| `/char salamander` | Camp Salamander | `characters/salamander.plb` |
| `/char collie` | Collie Painter | `characters/bvpaintercollie.plb` |
| `/char dalmatian` | Dalmatian Painter | `characters/bvpainterdalmation.plb` |
| `/char stbernard` | St. Bernard Painter | `characters/bvpainterstbernard.plb` |
| `/char lampita` | Lampita Pasionado | `characters/flamencodancer.plb` |
| `/char bigcensor` | Big Censor | `characters/censorlevel2.plb` |
| `/char bombcensor` | Bomb Censor | `characters/censorsuicide.plb` |
| `/char pokeylope` | Mr. Pokeylope | `characters/pokeylope.plb` |
| `/char milkman` | The Milkman | `characters/milkman_andmilkcrate.plb` |
| `/char pigtaildancer` | Pigtail Dancer | `characters/dancera.plb` |
| `/char afrodancer` | Afro Dancer | `characters/dancerb.plb` |
| `/char conedancer` | Cone Hat Dancer | `characters/dancerd.plb` |
| `/char tophatdancer` | Top Hat Dancer | `characters/dancere.plb` |
| `/char zealot` | Lungfish Zealot | `characters/lfcminizealot.plb` |
| `/char lungfishofficer` | Lungfish Officer | `characters/lowrezlfcpoliceman.plb` |
| `/char lungfishlady` | Lungfish Lady | `characters/lowrezlfcwoman.plb` |
| `/char lungfishgent` | Lungfish Gentleman | `characters/lowrezlfctophat.plb` |
| `/char hellhound` | Hellhound | `characters/hound.plb` |
| `/char thistle` | Thistle | `characters/thistle.plb` |
| `/char flower` | Happy Flower | `characters/flower.plb` |
| `/char puppy` | Happy Puppy | `characters/puppies.plb` |
| `/char harpy` | Harpy | `characters/harpie.plb` |
| `/char birdie` | Happy Bird | `characters/birdie.plb` |
| `/char snails` | Bucket of Snails | `characters/ww_bucketofsnails.plb` |
| `/char carpenter` | Waterloo Carpenter | `characters/ww_carpenter.plb` |
| `/char militia` | Peasant Militia | `characters/ww_militia.plb` |
| `/char soldier` | Waterloo Soldier | `characters/ww_soldier.plb` |
| `/char cannon` | Walking Cannon | `characters/walkingcannon.plb` |
| `/char nightmare` | Nightmare | `characters/demon.plb` |
| `/char rat` | Asylum Rat | `characters/as_rat.plb` |
| `/char rabbit` | Circus Rabbit | `characters/meatcircus_bunny.plb` |
| `/char seagull` | Seagull | `characters/seagull.plb` |
| `/char crow` | Asylum Crow | `characters/crow.plb` |

## Synced Animations, Radial Emote Wheel, Native Particle FX & Held Items
- **Emote Wheel (`B`, or `F2` > Open Emote Wheel):** Point the mouse at Wave, Cheer, Dance, Taunt, Laugh, Help, Follow, or GG and click. You can also use the arrow keys or `WASD`, then `Enter` or `Space`. Right-click, `Esc`, or `B` closes it. Your character and camera stay still while it's open. Each character uses its own animations and voice lines, listed in `src/mods/emote_tables.h`.
- **Melee Combos & Palm Bomb:** Giant psychic punching arm (`raz_meleearmrt_2.plb`) across 3-hit combos, uppercuts, slams, and Palm Bomb, plus the game's own `PalmBombFX` shockwave when a slam lands and `Global.Effects.RazDamageFX` hit sparks.
- **Thought Bubble & Levitation:** Double-jump burst (`Global.Effects.PsiBallRingsBounceFX` + `Global.Effects.BallPopFX`), Levitation rolling ball (`Global.Effects.PsiBallRingsFX`), Balloon float/glide, and PSI Shield sphere (`thoughtbubble.plb`).
- **PSI Powers:** Native `Global.Effects.PsiBlastFX` + `Global.Effects.PsiRailFX` + `psirail.plb` beams, `Global.Effects.FireStartFX` + `Global.Effects.FireStartExplodeFX` flames for Pyrokinesis, `Global.Effects.ConfusionEmitterObject` swirling clouds for Confusion, `Global.Effects.invisibilityShockwaveFX` ripple shockwaves + fade for Invisibility, and psychic ring pulses + auras for Telekinesis & Clairvoyance.
- **Cobweb Duster & Held Items:** Shown on all 100 characters, for you and for other players, with spinning `Duster_Spinners.plb` + `Global.Effects.DusterEndFX` suction sparkles.
- **Psychic Waypoint Pings (`F5` / `⌥5`):** 8-second glowing 3D Thought Bubble beacon + floating label + radar marker.

## Interactive In-Game Chat & Quick Menu
- **Quick Menu (`F2` / `⌥2`):** `Left`/`Right` changes tab, `Up`/`Down` selects (hold to scroll), `Enter` picks, and `Esc` closes. The line under the tabs explains the highlighted row. See [The F2 Menu](in-game-menu.md#the-f2-menu). The mouse and a controller work too. See [Controls](in-game-menu.md#controls).
- **Diablo-Style Droppable World Portals (`[E]` to Enter):** Any player can conjure a glowing, spinning 3D Psychic Portal right in front of them in the world (`F2` Quick Menu, `/townportal`, `/cuportal`, or `/dropportal <world>`) that replicates live to every player in the same map and shows up on the Psychic Radar.
  - **Town Portals (Cyan-Blue Glow):** Drop a shared portal back to Whispering Rock Main Grounds (`CAMA`), including in gated Co-op but not during a round that keeps players on its map, so your whole team can step through with `[E]`.
  - **Collective Unconscious Doors (Golden Glow):** Drop a shared golden door straight into Psychonauts' native **Collective Unconscious** room (`CASA` at `PlayerCULocator`) with all 10 Mental World doors (`CU_BBdoor`..`CU_MCdoor`) unlocked and walkable, or jump straight there with `/cu` or `F2`.
  - **Destination Portals (Violet-Magenta Glow):** In Free-Roam Co-op or any Party Mode, drop a shared portal to any of the 48 playable Psychonauts levels (or press `TAB` in the Portal Picker to toggle between **Drop Shared Portal**, **Jump Solo**, and **Host Party Warp**).
- **Hub Psychic Warp Portal (`E` in Main Campgrounds):** When Free-Roam or a Party Mode is active, a glowing Thought Bubble portal also stands ready in Whispering Rock Main Grounds (`CAMA` and `CAMA_NIGHT`). Walk inside and press `E` to open the 5-category level picker.
- **In-Game Chat & Slash-Command Console (`F3` / `⌥3` or `/`):** Opens a framed bottom-left chat box and locks character movement while typing. Press `TAB` to autocomplete slash commands, character names (`/char `), worlds (`/goto `, `/warp `, `/dropportal `, `/seekermap `), modes (`/mode `), `/portal on|off`, `/freeroam on|off`, `/caughtjoin on|off`, and `/allpowers on|off`, use `Up`/`Down` to recall recent messages, `Enter` to send, and `Esc` (or `F3`/`⌥3`) to close.

## Chat Commands Reference
- `/char <name>` - Switch playable character (type `/char` alone to list all character IDs, or `/char random` for a surprise pick)
- `/goto <world>` - In Free-Roam, travel independently to any of the 48 playable levels using friendly names (`camp`, `cabins`, `beach`, `lodge`, `sasha`, `tumbler`, `milla`, `lungfish`, `milkman`, `theater`, `waterloo`, `velvetopia`, `asylum`, `loboto`, `meat`, etc.) or codes (`SACU`, `MMI1`, `CAMA_NIGHT`, etc.); blocked during active competitive rounds
- `/hub` (alias `/camp`) - Leave the current map and return straight to the Whispering Rock Main Grounds hub (`CAMA`), except during a round that keeps players on its map
- `/cu` (aliases `/unconscious`, `/doors`) - Enter Psychonauts' Collective Unconscious door room with all 10 Mental World doors unlocked
- `/cuportal` - Drop a glowing golden shared door right in front of you that warps any teammate pressing `E` straight into the Collective Unconscious
- `/allitems [on|off]` - Toggle server-wide Unlock All Key Items (Psychic Portal, Smelling Salts, Cobweb Duster, Dowsing Rod, Dream Fluff, Mental Magnet, Ford's Bacon) and unlock all 10 Collective Unconscious doors (Host)
- `/collision [on|off]` - Toggle solid player-to-player body collision & blocking (Host; synced server-wide)
- `/friendlyfire [on|off]` (alias `/ff`) - Toggle PvP Friendly Fire damage and knockback for melee combos, Palm Bombs, and PSI powers (Host; synced server-wide)
- `/difficulty [easy|normal|hard|nightmare|raid]` (alias `/diff`) - View or set the server-wide Enemy & Boss Difficulty preset (Host; bosses target all players fairly via proximity, threat, and rotation, every player can damage bosses cooperatively, and a live Boss Health & Target HUD bar displays for everyone in the arena)
- `/enemydmg <0-400>` / `/enemyhp <50-500>` / `/enemyspeed <50-250>` - Fine-tune Enemy & Boss Damage, Health, and Speed multipliers live (also accepts multiplier format like `1.5x`; Host)
- `/revive [on|off]` - Toggle Co-op Psychic Revive so downed teammates enter 20-second stasis and can be rescued when any teammate walks close (Host; default ON in Co-op)
- `/sharedheal [on|off]` - Toggle Shared Co-op Healing so grabbing health orbs shares `+1 HP` with teammates in the same map (Host; default ON in Co-op)
- `/emote <wave|cheer|taunt|help|follow|boss|gg>` (shortcuts `/helpme`, `/followme`, `/gg`) - Trigger tactical Co-op callouts with synced overhead speech bubbles, character voices, psychic aura pulses, and automatic waypoint ping on `/helpme`
- `/townportal` (alias `/tpportal`) - Drop a glowing cyan Diablo-style shared Town Portal right in front of you so any player in the map can press `E` to return to Main Hub (`CAMA`)
- `/dropportal <world>` (alias `/conjure`) - Drop a glowing violet shared Psychic Portal to any of the 48 playable worlds right in front of you for everyone in the map to walk through with `E`
- `/closeportal` - Close your currently open world portal
- `/stats` - Display live Team Stats (PSI Rank, Arrowheads, unlocked PSI Powers, collectibles, active portals, and player count)
- `/portal [on|off]` - Toggle the 3D Hub Psychic Warp Portal in Main Campgrounds (Host)
- `/worlds` - Show quick overview of all 48 playable Psychonauts worlds and aliases
- `/unstuck` - Ends a cutscene that won't finish, then repositions you upward (or beside a nearby Co-op teammate) (10s cooldown; also in `F2`/`⌥2` Quick Menu)
- `/tp [player]` - Teleport or warp to a specific teammate (not during a round)
- `/w <player> <message>` (aliases `/whisper`, `/msg`) - Send a private whisper to one connected player
- `/team [red|blue|auto]` - Ask for a side from the next round, or show which one you're on
- `/ready` - Toggle Ready status (`[RDY]` in roster and waiting HUD). In a round-based mode, the round starts once everyone is ready. A new co-op story does too
- `/autostart <2-16|off>` - Start rounds by themselves once this many players are here, or leave it to the host (Host)
- `/roundbreak <10-120|off>` - Seconds between rounds, or have the host start each one (Host)
- `/readycheck [seconds|cancel]` (alias `/rc`) - Start or cancel a synced Lobby Ready-Check (Host); auto-starts the countdown/round once 100% of players confirm Ready
- `/merits` / `/title <name|next|clear>` - View all 10 Psychic Merit Badges and equip/cycle/clear your synced Roster title badge
- `/players` (alias `/who`) - Print connected players with slot, character, world, ping, and role flags
- `/mode <coop|freeroam|hide_and_seek|figment_hunt|koth|race|boss_rush|keep_away|floor_is_lava|freeze_tag|hot_potato|battle_royale|capture_brain|scavenger_hunt>` - Change lobby gamemode across all 14 modes (Host; broadcasts a synced objective briefing and chime to all players)
- `/brstart [world] [seconds]` (aliases `/battleroyale`, `/br`, `/royale`) - Start a Psychic Battle Royale sky-drop survival round (Host)
- `/hangout` (alias `/chill`) - Switch to Free-Roam Hangout open sandbox mode (Host)
- `/loadout` (aliases `/powers`, `/kit`) - Re-equip the recommended 3-slot PSI power kit (`RMB`, `E`, `Q`) for the active mode and role
- `/potatostart [world] [fuse_sec]` (aliases `/hotpotato`, `/bombstart`) - Start a Psychic Hot Potato bomb-passing elimination round (Host)
- `/freezestart [world] [seconds]` - Start a Psychic Freeze Tag round (Host)
- `/lavastart [world] [seconds]` (alias `/floorislava`) - Start a Floor Is Lava survival round (Host)
- `/brainstart [world]`, `/scavengerstart` - Start a Capture the Brain or Scavenger Hunt round (Host)
- `/crownstart [world] [seconds] [goal]` (alias `/keepawaystart`) - Start a Psychic Crown round (Host)
- `/chaos [number] [number]` (alias `/mutator`) - Turn on the next Chaos Mutator, or the ones you name. `/chaos list` shows them, `/chaos off` goes back to normal rules, and `/chaos vote` lets everyone pick after each round (Host)
- `/pick <number>` - Pick the next round's chaos rules while there's a vote
- `/bossbest` - Show the best Boss Rush times for the bosses picked now (Host)
- `/modeset [name value|reset]` - Show or change the settings of the current mode (Host)
- `/firstto <2-10|off>` (alias `/match`) - Play until someone has won that many rounds (Host)
- `/lastround` - Show the last round's results again
- `/playlist skip <mode>` - Leave a mode out of the Party Playlist, or put it back (Host)
- `/playlist twice <mode>` - Play a mode twice as often in the Party Playlist, or stop that (Host)
- `/playlist [on|chaos|off]` (alias `/autorotate`) / `/nextmode` - Auto-rotate through the party modes after every round (optionally with fresh Chaos Mutators each round in `chaos` mode), or skip straight to the next mode (Host). From Free-Roam Hangout, the first mode starts 10 seconds after 2 players are there, or as many as `/autostart` is set to. In Co-op it waits for `/nextmode`, so it never cuts off the story
- `/randommode` (alias `/shuffle`) - Pick a random non-repeating competitive party mode (Host)
- `/vote <mode|world>` / `/yes` / `/no` - Start a 20-second lobby vote to switch modes or warp worlds, or cast a YES/NO vote (All players)
- `/duel <player>` / `/accept` / `/decline` - Challenge a connected teammate in the same level to a 1v1 Psychic Duel (auto-enables PvP with a 3-2-1-GO! countdown, awards `+50 pts` and `1W` to the winner, and restores Friendly Fire when finished; also available via dynamic `F2` Quick Menu buttons)
- `/onehit [on|off]` (alias `/hardcore`) - Toggle Server-Wide One-Hit KO Hardcore Mode (Host)
- `/regen [on|off]` / `/lives [on|off]` / `/ammo [on|off]` - Regenerate Health, Unlimited Lives, and Unlimited PSI Blast and Confusion (Host)
- `/fixbugs [on|off]` - Fix mistakes in the original game, the same ones as **Fix Known Bugs** in the launcher (Host)
- `/peaceful [on|off]` / `/enemiesattack [on|off]` (aliases `/noenemies`, `/pacifist`) - Toggle whether enemies & bosses attack or damage players (auto-Peaceful in Free-Roam Hangout; Host)
- `/mvp` (alias `/leaderboard`) - Display cumulative Session Leaderboard & MVP top-3 rankings
- `/scale <50-175|tiny|small|normal|big|giant>` / `/tiny` / `/giant` - Change server-wide character scale across all players (Host)
- `/countdown [3-10]` (alias `/cd`) - Trigger a synchronized `3... 2... 1... GO!` banner & chime countdown across the whole lobby (Host)
- `/spectate [player|next|off]` (alias `/spec`) - Enter, cycle, or exit invisible Ghost Cam following a teammate in your current level
- `/photo [on|off]` (alias `/hud`) - Toggle Multiplayer Photo Mode (hide HUD overlays for screenshots while keeping `F2`, `B`, and `F3` interactive)
- `/radar [on|off]` / `/compacthud [on|off]` (alias `/compact`) - Show or hide the Psychic Compass Radar independently of Photo Mode, or toggle Compact HUD layout (hides bottom hotkey strip and trims the status pill)
- `/bossstart [1-7]` / `/nextboss` - Start a Boss Rush run, or practice from one of the seven stages on or manually advance to the next boss arena (Host)
- `/gravity <25-200|moon|low|normal|heavy>` / `/moon` - Change server-wide gravity or toggle 50% Moon Gravity (Host)
- `/speed <50-250|slow|normal|fast|turbo|hyper>` / `/turbo` - Change server-wide player movement speed or toggle 150% Turbo Speed (Host)
- `/checkpoint` (alias `/cp`) / `/returncp` / `/clearcp` - Drop, warp back to, or clear a shared Team Psychic Checkpoint beacon in your current map
- `/stopround` - Cancel an active competitive round back to Waiting without switching modes (Host; also in Quick Menu during active rounds)
- `/allpowers <on|off>` - Toggle server-wide Unlock All PSI Powers for every player in the lobby (Host)
- `/bring <player>` - Summon one specific player directly to the Host's level and position (Host)
- `/lock [on|off]` - Lock or unlock the lobby against new joiners (Host)
- `/kick <player> [reason]` / `/ban <player> [reason]` / `/unban` - Kick or session-ban a player, or clear session bans (Host)
- `/rules` - [Read the rules](in-game-menu.md#reading-the-rules) the host has set
- `/rules show` - Show everyone the rules pop-up (Host)
- `/rules popup <on|off>` - Show it by itself when players join or the rules change (Host)
- `/hidestart [world]` / `/huntstart [world]` / `/kothstart [world]` / `/racestart [world]` - Start competitive rounds using friendly names or codes (Host; auto-reanchors beacons on arena change and ends with a Top-3 Podium summary)
- `/scores` / `/resetscores` - Display or reset scoreboard
- `/warp <LEVEL>` - Warp all players to a level code (`CAMA`, `CAGP`, `CAKC`, `CASA`, `MMI1`, `BVES`, `NIMP`, `MIFL`, etc.) (Host)
- `/cutscenes [on|off]` - Toggle Story Co-op vs Open-World cutscene skipping (Host)
- `/save` - Save the Co-op Campaign story now (Host)
- `/freeroam [on|off]` - Toggle Co-op Free-Roam Override to unlock gated areas and the Hub Psychic Warp Portal (Host)
- `/hidetime <5-120>` / `/roundtime <30-600>` - Customize Hide & Seek hiding countdown or competitive round length in seconds (Host)
- `/markspot` / `/markspot undo` / `/markspot clear` - Save where you stand as a good spot on this map, take back the last one, or remove them all (Host). See [Your Own Spots](#your-own-spots)
- `/seekers <1|2|3>` / `/caughtjoin [on|off]` / `/seekermap <world>` - Customize starting seekers, whether caught Hiders become Seekers, and the Seeker Start Map (Host)
- `/invite` - Display your active Online Room Code or LAN UDP port and player count
- `/mods` / `/reloadmods` - List or live hot-reload sandboxed Lua 5.4 community mods
- `/leave` - Leave the multiplayer session and return to Main Menu
- `/help` - Display available slash commands in the HUD
