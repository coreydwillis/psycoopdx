from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
from dataclasses import dataclass
from pathlib import Path

from .launcher_sync import (
    BrainTumblerSettings,
    apply_inherited_linux_openal_fix,
    apply_inherited_profile_fixes,
    build_inherited_linux_env,
    load_brain_tumbler_settings,
    parse_safe_extra_args,
)
from .network_helpers import MAX_INVITE, without_invite_password

STEAM_APP_ID = "3830"

CHARACTERS: tuple[tuple[str, str], ...] = (
    ("raz", "Razputin Aquato"),
    ("lili", "Lili Zanotto"),
    ("dogen", "Dogen Boole"),
    ("sasha", "Sasha Nein"),
    ("milla", "Milla Vodello"),
    ("ford", "Ford Cruller"),
    ("oleander", "Coach Oleander"),
    ("boyd", "Boyd Cooper"),
    ("straitjacket", "Straitjacket Raz"),
    ("bobby", "Bobby Zilch"),
    ("censor", "Censor"),
    ("sheegor", "Sheegor (Turtle Lady)"),
    ("loboto", "Dr. Loboto"),
    ("gman", "G-Man"),
    ("gloria", "Gloria Von Gouton"),
    ("fred", "Fred Bonaparte"),
    ("chloe", "Chloe Barge"),
    ("benny", "Benny Fideleo"),
    ("maloof", "Maloof Canola"),
    ("mikhail", "Mikhail Bulgakov"),
    ("phoebe", "Phoebe Love"),
    ("quentin", "Quentin Hedgemouse"),
    ("vernon", "Vernon Tripe"),
    ("matador", "El Odio (Matador)"),
    ("napoleon", "Napoleon Bonaparte"),
    ("bvraz", "Velvetopia Raz"),
    ("ninjaford", "Ninja Ford"),
    ("chefford", "Chef Ford"),
    ("kidcoach", "Young Oleander"),
    ("cobra", "El Cobra (Luchador)"),
    ("butcher", "The Butcher"),
    ("fredtshirt", "Casual Fred"),
    ("crystal", "Crystal Flowers"),
    ("elton", "Elton Fir"),
    ("nils", "Nils Lutefisk"),
    ("jt", "J.T. Hoofburger"),
    ("kitty", "Kitty Bubai"),
    ("franke", "Franke Athens"),
    ("clem", "Clem Foote"),
    ("scoutford", "Scoutmaster Ford"),
    ("skipperford", "Admiral Ford"),
    ("tiger", "El Tiger (Luchador)"),
    ("dragon", "El Dragon (Luchador)"),
    ("eagle", "El Eagle (Luchador)"),
    ("edgar", "Edgar Teglee"),
    ("crispin", "Crispin Whytehead"),
    ("becky", "Becky (Stagehand)"),
    ("jasper", "Jasper Rolls (Critic)"),
    ("phantom", "The Phantom"),
    ("denmother", "Den Mother"),
    ("squirt", "Rainbow Squirt"),
    ("kochamara", "Kochamara (Ultra Coach)"),
    ("knifethrower", "Knife Thrower"),
    ("augustus", "Augustus Aquato"),
    ("demonbunny", "Meat Circus Bunny"),
    ("burlycensor", "Burly Censor"),
    ("bulldog", "Bulldog Painter"),
    ("knight", "Hearty Knight"),
    ("milka", "Milka Phage"),
    ("chops", "James Chops"),
    ("elka", "Elka Doom"),
    ("bear", "Camp Bear"),
    ("cougar", "Camp Cougar"),
    ("elodio", "El Odio"),
    ("linda", "Linda"),
    ("megacensor", "Mega Censor"),
    ("squirrel", "Camp Squirrel"),
    ("salamander", "Camp Salamander"),
    ("collie", "Collie Painter"),
    ("dalmatian", "Dalmatian Painter"),
    ("stbernard", "St. Bernard Painter"),
    ("lampita", "Lampita Pasionado"),
    ("bigcensor", "Big Censor"),
    ("bombcensor", "Bomb Censor"),
    ("pokeylope", "Mr. Pokeylope"),
    ("milkman", "The Milkman"),
    ("pigtaildancer", "Pigtail Dancer"),
    ("afrodancer", "Afro Dancer"),
    ("conedancer", "Cone Hat Dancer"),
    ("tophatdancer", "Top Hat Dancer"),
    ("zealot", "Lungfish Zealot"),
    ("lungfishofficer", "Lungfish Officer"),
    ("lungfishlady", "Lungfish Lady"),
    ("lungfishgent", "Lungfish Gentleman"),
    ("hellhound", "Hellhound"),
    ("thistle", "Thistle"),
    ("flower", "Happy Flower"),
    ("puppy", "Happy Puppy"),
    ("harpy", "Harpy"),
    ("birdie", "Happy Bird"),
    ("snails", "Bucket of Snails"),
    ("carpenter", "Waterloo Carpenter"),
    ("militia", "Peasant Militia"),
    ("soldier", "Waterloo Soldier"),
    ("cannon", "Walking Cannon"),
    ("nightmare", "Nightmare"),
    ("rat", "Asylum Rat"),
    ("rabbit", "Circus Rabbit"),
    ("seagull", "Seagull"),
    ("crow", "Asylum Crow"),
)

# (id, display_name, role_subtitle, uses_raz_rig, accent_hex)
CHARACTER_DETAILS: tuple[tuple[str, str, str, bool, str], ...] = (
    ("raz", "Razputin Aquato", "Psychic Cadet", True, "#5ee06a"),
    ("lili", "Lili Zanotto", "Psychic Camper", False, "#e85698"),
    ("dogen", "Dogen Boole", "Tin-Foil Telepath", False, "#5ca4f6"),
    ("sasha", "Sasha Nein", "Psychonauts Agent", False, "#8fa3b8"),
    ("milla", "Milla Vodello", "Levitation Master", False, "#3ad4a2"),
    ("ford", "Ford Cruller", "Camp Leader", False, "#d99a4e"),
    ("oleander", "Coach Oleander", "Basic Braining Coach", False, "#7ea85a"),
    ("boyd", "Boyd Cooper", "The Milkman", False, "#b57ee0"),
    ("straitjacket", "Straitjacket Raz", "Asylum Disguise", True, "#c8cee0"),
    ("bobby", "Bobby Zilch", "Camp Bully", False, "#f27c38"),
    ("censor", "Censor", "Mental Security", False, "#e64855"),
    ("sheegor", "Sheegor (Turtle Lady)", "Turtle Lady", False, "#b07ae8"),
    ("loboto", "Dr. Loboto", "Mad Dentist", False, "#6be39a"),
    ("gman", "G-Man", "Road Crew Agent", False, "#7b93ad"),
    ("gloria", "Gloria Von Gouton", "Theater Star", False, "#f2b85c"),
    ("fred", "Fred Bonaparte", "Asylum Orderly", False, "#5e8ff2"),
    ("chloe", "Chloe Barge", "Space Believer", False, "#73e6b8"),
    ("benny", "Benny Fideleo", "Bobby's Sidekick", False, "#eb9e57"),
    ("maloof", "Maloof Canola", "Whispering Rock Camper", False, "#d984c7"),
    ("mikhail", "Mikhail Bulgakov", "Bear Fighter", False, "#e05c52"),
    ("phoebe", "Phoebe Love", "Camp Drummer", False, "#f570ad"),
    ("quentin", "Quentin Hedgemouse", "Camp DJ", False, "#57d6f5"),
    ("vernon", "Vernon Tripe", "Camp Storyteller", False, "#b8d170"),
    ("matador", "El Odio (Matador)", "Velvetopia Boss", False, "#f53d57"),
    ("napoleon", "Napoleon Bonaparte", "Waterloo General", False, "#527af5"),
    ("bvraz", "Velvetopia Raz", "Neon Blacklight Raz", True, "#fa47e0"),
    ("ninjaford", "Ninja Ford", "Secret Ninja Disguise", False, "#38dbba"),
    ("chefford", "Chef Ford", "Lodge Chef", False, "#f5efdb"),
    ("kidcoach", "Young Oleander", "Meat Circus Kid", False, "#eb7547"),
    ("cobra", "El Cobra (Luchador)", "Velvetopia Wrestler", False, "#3de06b"),
    ("butcher", "The Butcher", "Meat Circus Boss", False, "#db3d3d"),
    ("fredtshirt", "Casual Fred", "Off-Duty Orderly", False, "#b8d6f5"),
    ("crystal", "Crystal Flowers", "Camp Cheerleader", False, "#fa8fd1"),
    ("elton", "Elton Fir", "Lake Explorer", False, "#70db9e"),
    ("nils", "Nils Lutefisk", "Whispering Rock Camper", False, "#8fb8f5"),
    ("jt", "J.T. Hoofburger", "Camp Guitarist", False, "#ebad57"),
    ("kitty", "Kitty Bubai", "Camp Cheerleader", False, "#f56bb8"),
    ("franke", "Franke Athens", "Camp Cheerleader", False, "#b87af5"),
    ("clem", "Clem Foote", "Camp Cheerleader", False, "#5ce0c7"),
    ("scoutford", "Scoutmaster Ford", "Camp Ranger", False, "#9ed670"),
    ("skipperford", "Admiral Ford", "Boathouse Captain", False, "#47a3f5"),
    ("tiger", "El Tiger (Luchador)", "Velvetopia Wrestler", False, "#fa9e2e"),
    ("dragon", "El Dragon (Luchador)", "Velvetopia Wrestler", False, "#f54747"),
    ("eagle", "El Eagle (Luchador)", "Velvetopia Wrestler", False, "#f5db47"),
    ("edgar", "Edgar Teglee", "Velvetopia Artist", False, "#e0579e"),
    ("crispin", "Crispin Whytehead", "Asylum Orderly", False, "#d1e6f5"),
    ("becky", "Becky (Stagehand)", "Gloria's Theater", False, "#b38feb"),
    ("jasper", "Jasper Rolls (Critic)", "Theater Critic", False, "#e6a35c"),
    ("phantom", "The Phantom", "Masked Saboteur", False, "#9e47c7"),
    ("denmother", "Den Mother", "Milkman Boss", False, "#db578f"),
    ("squirt", "Rainbow Squirt", "Milkman Scout", False, "#57db85"),
    ("kochamara", "Kochamara (Ultra Coach)", "Lungfishopolis Boss", False, "#fa5238"),
    ("knifethrower", "Knife Thrower", "Meat Circus Troupe", False, "#f0705c"),
    ("augustus", "Augustus Aquato", "Circus Acrobat", False, "#e03d6b"),
    ("demonbunny", "Meat Circus Bunny", "Flaming Menace", False, "#fa6b8f"),
    ("burlycensor", "Burly Censor", "Heavy Enforcer", False, "#eb3342"),
    ("bulldog", "Bulldog Painter", "Velvetopia Painter", False, "#eb8a57"),
    ("knight", "Hearty Knight", "Waterloo Champion", False, "#c7d1e6"),
    ("milka", "Milka Phage", "Camp Secret Agent", False, "#a36be0"),
    ("chops", "James Chops", "Whispering Rock Camper", False, "#f09e66"),
    ("elka", "Elka Doom", "Whispering Rock Camper", False, "#b58ce0"),
    ("bear", "Camp Bear", "Whispering Rock Wildlife", False, "#ac8059"),
    ("cougar", "Camp Cougar", "Whispering Rock Wildlife", False, "#cfad77"),
    ("elodio", "El Odio", "Black Velvetopia Boss", False, "#be4e56"),
    ("linda", "Linda", "Lake Oblongata", False, "#8f9f63"),
    ("megacensor", "Mega Censor", "Mind Enemy", False, "#bc7959"),
    ("squirrel", "Camp Squirrel", "Whispering Rock Wildlife", False, "#e29a61"),
    ("salamander", "Camp Salamander", "Whispering Rock Wildlife", False, "#7fb384"),
    ("collie", "Collie Painter", "Velvetopia Painter", False, "#c9563f"),
    ("dalmatian", "Dalmatian Painter", "Velvetopia Painter", False, "#d8d64a"),
    ("stbernard", "St. Bernard Painter", "Velvetopia Painter", False, "#d99b3c"),
    ("lampita", "Lampita Pasionado", "Flamenco Dancer", False, "#d8343b"),
    ("bigcensor", "Big Censor", "Mind Enemy", False, "#8c4a52"),
    ("bombcensor", "Bomb Censor", "Mind Enemy", False, "#f08a3c"),
    ("pokeylope", "Mr. Pokeylope", "Asylum Turtle", False, "#8fae62"),
    ("milkman", "The Milkman", "Conspiracy Legend", False, "#e8ecf4"),
    ("pigtaildancer", "Pigtail Dancer", "Party Dancer", False, "#8f86d6"),
    ("afrodancer", "Afro Dancer", "Party Dancer", False, "#d22f8c"),
    ("conedancer", "Cone Hat Dancer", "Party Dancer", False, "#e2603a"),
    ("tophatdancer", "Top Hat Dancer", "Party Dancer", False, "#6a4fd0"),
    ("zealot", "Lungfish Zealot", "Resistance Fighter", False, "#4f86c9"),
    ("lungfishofficer", "Lungfish Officer", "Lungfishopolis Police", False, "#2f7f86"),
    ("lungfishlady", "Lungfish Lady", "Lungfishopolis Citizen", False, "#c9793f"),
    ("lungfishgent", "Lungfish Gentleman", "Lungfishopolis Citizen", False, "#7d4a96"),
    ("hellhound", "Hellhound", "Theater Enemy", False, "#4456b8"),
    ("thistle", "Thistle", "Theater Actor", False, "#a9c93c"),
    ("flower", "Happy Flower", "Theater Actor", False, "#46c7dd"),
    ("puppy", "Happy Puppy", "Theater Actor", False, "#cf9b4a"),
    ("harpy", "Harpy", "Theater Enemy", False, "#8a3fc2"),
    ("birdie", "Happy Bird", "Theater Actor", False, "#62b6e0"),
    ("snails", "Bucket of Snails", "Waterloo Piece", False, "#b7a173"),
    ("carpenter", "Waterloo Carpenter", "Waterloo Piece", False, "#cfae6b"),
    ("militia", "Peasant Militia", "Waterloo Piece", False, "#a8642f"),
    ("soldier", "Waterloo Soldier", "Waterloo Piece", False, "#4c79c4"),
    ("cannon", "Walking Cannon", "Waterloo Enemy", False, "#6c5a86"),
    ("nightmare", "Nightmare", "Mind Enemy", False, "#6a3aa8"),
    ("rat", "Asylum Rat", "Asylum Pest", False, "#9a6f62"),
    ("rabbit", "Circus Rabbit", "Meat Circus Pet", False, "#f2b8bd"),
    ("seagull", "Seagull", "Lake Oblongata Wildlife", False, "#c9d3dc"),
    ("crow", "Asylum Crow", "Asylum Wildlife", False, "#5a5f8c"),
)

LAUNCHER_PREFS_PATH = Path.home() / ".local" / "share" / "brain-tumbler-multiplayer" / "launcher.json"


def load_launcher_prefs() -> dict:
    try:
        if LAUNCHER_PREFS_PATH.is_file():
            data = json.loads(LAUNCHER_PREFS_PATH.read_text(encoding="utf-8"))
            if isinstance(data, dict):
                # Auto-clean invalid legacy bare-port relay values (e.g. "27779")
                raw_relay = str(data.get("relay_server", "") or "").strip()
                if raw_relay and raw_relay.isdigit():
                    data["relay_server"] = ""
                return data
    except (OSError, ValueError):
        pass
    return {}


def save_launcher_prefs(prefs: dict) -> None:
    try:
        LAUNCHER_PREFS_PATH.parent.mkdir(parents=True, exist_ok=True)
        LAUNCHER_PREFS_PATH.write_text(json.dumps(prefs, indent=2), encoding="utf-8")
    except OSError:
        pass

GAMEMODES: tuple[tuple[str, str], ...] = (
    ("freeroam", "Free-Roam Hangout"),
    ("coop", "Co-op Campaign"),
    ("hide_and_seek", "Hide & Seek"),
    ("figment_hunt", "Figment Hunt"),
    ("king_of_the_mind", "King of the Mind"),
    ("mental_race", "Mental Race"),
    ("boss_rush", "Boss Rush"),
    ("keep_away", "Psychic Crown"),
    ("floor_is_lava", "Floor Is Lava"),
    ("freeze_tag", "Psychic Freeze Tag"),
    ("hot_potato", "Psychic Hot Potato"),
    ("battle_royale", "Psychic Battle Royale"),
    ("capture_brain", "Capture the Brain"),
    ("scavenger_hunt", "Scavenger Hunt"),
)

GAMEMODE_SUMMARIES: dict[str, tuple[str, str]] = {
    "coop": (
        "CO-OP CAMPAIGN",
        "Explore Whispering Rock or split across Mental Worlds with shared PSI powers, collectibles, breakables, F4 Psychic Rally (+2 health), and team Discovery Feed.",
    ),
    "freeroam": (
        "FREE-ROAM HANGOUT",
        "Chill open sandbox with all 8 PSI powers, key items, Collective Unconscious doors, and 48 maps unlocked! Drop 3D Town Portals (/townportal), emote (B), or take photos (/photo).",
    ),
    "hide_and_seek": (
        "HIDE & SEEK",
        "Seekers freeze while Hiders scatter. Opposing teams stay hidden on Psychic Radar. +100 pts per tag, +250 pts for surviving Hiders. Seekers can look like Censors.",
    ),
    "figment_hunt": (
        "FIGMENT HUNT",
        "Collectible point race: Figments +10, First Find +15 bonus, PSI Cards / Vaults / Baggage +25.",
    ),
    "king_of_the_mind": (
        "KING OF THE MIND",
        "Hold the golden beacon on your own (+10 pts/s), and hit rivals to shove them out. Nobody scores while it's shared, and it moves every 30s.",
    ),
    "mental_race": (
        "MENTAL RACE",
        "Follow your personal cyan 3D & radar beacons through a 5-checkpoint circuit (+25 pts each, +100 pt finish bonus).",
    ),
    "boss_rush": (
        "BOSS RUSH GAUNTLET",
        "Fight all 7 Psychonauts bosses back-to-back with your co-op team (Linda, Brain Tank, Kochamara, Den Mother, Jasper Rolls, El Odio, The Butcher). Speedrun timer, All PSI Powers, Revive & Shared Healing ON!",
    ),
    "keep_away": (
        "PSYCHIC CROWN",
        "Hold the golden crown (+5 pts/s). Touch the holder or knock them out to take it, for 25 pts and more the longer they've had it. First to the target score wins!",
    ),
    "floor_is_lava": (
        "FLOOR IS LAVA",
        "Climb to high ground before each Psychic Lava wave erupts! Surviving each wave awards +30 pts as the lava rises higher; last Psychonaut standing wins +150 pts!",
    ),
    "freeze_tag": (
        "PSYCHIC FREEZE TAG",
        "Taggers freeze Runners in psychic stasis (+25 pts)! Unfrozen teammates touch frozen allies to thaw them (+25 pts & 2.5s thaw shield)!",
    ),
    "hot_potato": (
        "PSYCHIC HOT POTATO",
        "A ticking Psychic Bomb shrinks from 15s down to 8s each wave! Touch an alive rival after the 1.5s shield to pass it (+20 pts); detonation eliminates the holder and last standing wins (+150 pts)!",
    ),
    "battle_royale": (
        "PSYCHIC BATTLE ROYALE",
        "Float slowly down from the sky into the map (steer with WASD), stay inside the shrinking golden Safe Zone beacon, and battle rivals to be Last Mind Standing (+150 pts)! Red and blue teams, or a set number of hits, are options.",
    ),
    "capture_brain": (
        "CAPTURE THE BRAIN",
        "Red against blue. Carry the other team's brain from their jar to yours, and touch a thief to get your own back. The first team to 3 wins.",
    ),
    "scavenger_hunt": (
        "SCAVENGER HUNT",
        "Everyone gets the same list of 16 items across eight maps around camp and Asylum Grounds. Finding one doesn't take it from anyone else, and the first with all of them wins.",
    ),
}

TIMED_MODES = frozenset({
    "hide_and_seek", "figment_hunt", "king_of_the_mind",
    "mental_race", "keep_away", "floor_is_lava", "freeze_tag",
    "battle_royale", "capture_brain",
})
SHARED_SCORE_MODES = frozenset({"figment_hunt", "king_of_the_mind", "keep_away"})
# The game clamps these modes' round length and score goal to its own limits.
ROUND_LIMITS = {"battle_royale": (60, 360), "capture_brain": (60, 600)}
SCORE_LIMITS = {"figment_hunt": (50, 1000)}


def mode_rules_preview(mode: str, round_sec: int, score_goal: int, hide_sec: int) -> str:
    details = []
    if mode == "hide_and_seek":
        details.append(f"{max(5, min(120, hide_sec))}s to hide")
    if mode in TIMED_MODES:
        low, high = ROUND_LIMITS.get(mode, (30, 600))
        seconds = max(low, min(high, round_sec))
        details.append(f"{seconds}s after the sky-drop" if mode == "battle_royale" else f"{seconds}s round")
    if mode in SHARED_SCORE_MODES:
        low, high = SCORE_LIMITS.get(mode, (50, 500))
        details.append(f"{max(low, min(high, score_goal))} pts to win")
    if mode == "hot_potato":
        details.append("Starts with a 15s fuse")
    return " · ".join(details)


START_LEVEL_CATEGORIES: tuple[tuple[str, tuple[tuple[str, str], ...]], ...] = (
    (
        "Campgrounds (Day)",
        (
            ("CAMA", "Main Grounds (CAMA)"),
            ("CAGP", "GPC & Wilderness (CAGP)"),
            ("CAKC", "Kids' Cabins (CAKC)"),
            ("CABH", "Boathouse & Beach (CABH)"),
            ("CARE", "Reception Area (CARE)"),
            ("CALI", "Main Lodge (CALI)"),
            ("CABU", "Bunkhouse (CABU)"),
            ("CAJA", "Ford's Sanctuary (CAJA)"),
            ("CASA", "Sasha's Lab (CASA)"),
            ("LLLL", "Lair of the Lungfish (LLLL)"),
        ),
    ),
    (
        "Campgrounds (Night)",
        (
            ("CAMA_NIGHT", "Main Grounds - Night (CAMA_NIGHT)"),
            ("CAGP_NIGHT", "GPC & Wilderness - Night (CAGP_NIGHT)"),
            ("CAKC_NIGHT", "Kids' Cabins - Night (CAKC_NIGHT)"),
            ("CABH_NIGHT", "Boathouse & Beach - Night (CABH_NIGHT)"),
            ("CARE_NIGHT", "Reception Area - Night (CARE_NIGHT)"),
            ("CALI_NIGHT", "Main Lodge - Night (CALI_NIGHT)"),
        ),
    ),
    (
        "Thorney Towers Asylum",
        (
            ("ASGR", "Asylum Grounds (ASGR)"),
            ("ASCO", "Asylum Lower Floors (ASCO)"),
            ("ASUP", "Asylum Upper Floors (ASUP)"),
            ("ASLB", "Dr. Loboto's Lab (ASLB)"),
            ("ASRU", "Asylum Ruins (ASRU)"),
        ),
    ),
    (
        "Mental Worlds I",
        (
            ("BBA1", "Basic Braining: Course 1 (BBA1)"),
            ("BBA2", "Basic Braining: Course 2 (BBA2)"),
            ("BBLT", "Basic Braining: Finale (BBLT)"),
            ("SACU", "Sasha's Shooting Gallery (SACU)"),
            ("NIMP", "Brain Tumbler: Woods (NIMP)"),
            ("NIBA", "Brain Tumbler: Brain Tank (NIBA)"),
            ("MIFL", "Milla's Dance Party: Lounge (MIFL)"),
            ("MIMM", "Milla's Dance Party: Race (MIMM)"),
            ("MILL", "Milla's Dance Party: Party (MILL)"),
            ("LOMA", "Lungfishopolis (LOMA)"),
            ("LOCB", "Lungfishopolis: Kochamara (LOCB)"),
            ("MMI1", "Milkman: Neighborhood (MMI1)"),
        ),
    ),
    (
        "Mental Worlds II",
        (
            ("MMI2", "Milkman: Book Depository (MMI2)"),
            ("MMDM", "Milkman: Den Mother (MMDM)"),
            ("THMS", "Gloria's Theater: Stage (THMS)"),
            ("THCW", "Gloria's Theater: Catwalks (THCW)"),
            ("THFB", "Gloria's Theater: Boss (THFB)"),
            ("WWMA", "Waterloo World (WWMA)"),
            ("MCTC", "Meat Circus: Tent City (MCTC)"),
            ("MCBB", "Meat Circus: The Big Top (MCBB)"),
        ),
    ),
    (
        "Black Velvetopia",
        (
            ("BVES", "Edgar's Sanctuary (BVES)"),
            ("BVRB", "Bull Run (BVRB)"),
            ("BVMA", "Matador Arena (BVMA)"),
            ("BVWT", "Wrestler: El Tiger (BVWT)"),
            ("BVWE", "Wrestler: El Eagle (BVWE)"),
            ("BVWD", "Wrestler: El Dragon (BVWD)"),
            ("BVWC", "Wrestler: El Cobra (BVWC)"),
        ),
    ),
)

START_LEVELS: tuple[tuple[str, str], ...] = tuple(
    item for _cat, items in START_LEVEL_CATEGORIES for item in items
)


def find_level_category_and_index(level_code: str) -> tuple[int, int]:
    code = (level_code or "CAMA").upper()
    for ci, (_cat, items) in enumerate(START_LEVEL_CATEGORIES):
        for li, (lc, _lbl) in enumerate(items):
            if lc == code:
                return ci, li
    return 0, 0


@dataclass
class LauncherConfig:
    mode: str = "host"
    host: str = "127.0.0.1"
    port: int = 27777
    name: str = "Raz"
    character: str = "raz"
    gamemode: str = "freeroam"
    skip_intro: bool = True
    keep_cutscenes: bool = True
    start_level: str = "CAMA"
    relay_host: str = ""
    relay_port: int = 27779
    room_code: str = ""
    host_fingerprint: str = ""  # from an invite's #FINGERPRINT; the game then joins only that host
    join: str = ""  # menu mode: an invite or braintumbler:// link the game joins once its menu loads
    server_name: str = ""
    lobby_password: str = ""
    public_listing: bool = True
    play_online: bool = False  # menu mode: Host starts online
    relay_only: bool = False
    unlock_all_powers: bool = False
    unlock_all_items: bool = False
    hub_warp_portal: bool = True
    show_story_intro: bool = True
    free_roam_override: bool = False
    coop_save_slot: str = ""
    hide_time_sec: int = 20
    round_time_sec: int = 180
    caught_join_seekers: bool = True
    initial_seekers: int = 1
    seeker_start_map: str = "CAMA"
    score_goal: int = 200
    player_collision: bool = False
    friendly_fire: bool = False
    enemy_damage_pct: int = 100
    enemy_health_pct: int = 100
    enemy_speed_pct: int = 100
    gravity_pct: int = 100
    player_speed_pct: int = 100
    player_scale_pct: int = 100
    one_hit_ko: bool = False
    regenerate_health: bool = False
    unlimited_lives: bool = False
    unlimited_ammo: bool = False
    fix_known_bugs: bool = True
    enemies_attack: bool = True
    attack_passive_animals: bool = True
    peaceful_aggressive_animals: bool = False
    coop_revive: bool = True
    shared_healing: bool = True
    show_radar: bool = True
    compact_hud: bool = False
    dedicated_host: bool = False
    dedicated_server: bool = False  # host is the authority but not a player (brain-tumbler-server)
    server_console: str = ""  # folder for brain-tumbler-server's console commands and status.json


# "menu" opens the game's brain menu, with doors to host or join (docs/in-game-menu.md)
LAUNCH_MODES = ("host", "client", "menu", "standby")

COOP_SAVES_DIR = Path.home() / ".local" / "share" / "brain-tumbler-multiplayer" / "saves"


def read_coop_save_summary(slot_id: str, saves_dir: Path = COOP_SAVES_DIR) -> dict | None:
    """Reads lightweight header metadata from a .save Co-op save file for launcher display."""
    clean = "".join(ch for ch in (slot_id or "").lower() if ch.isalnum() or ch in "_-")[:24]
    if not clean or clean in ("new", "none", "unsaved"):
        return None
    p = saves_dir / f"{clean}.save"
    if not p.is_file():
        return None
    try:
        lines = p.read_text(encoding="utf-8", errors="ignore").splitlines()
    except OSError:
        return None
    if not lines or lines[0].strip() != "BRAINTUMBLERSAVE1":
        return None
    meta: dict = {"slot": clean, "last_level": "CAMA", "psi_rank": 0, "collected_count": 0}
    for line in lines[1:20]:
        if "=" not in line or line.startswith(("C|", "E|")):
            break
        k, v = line.split("=", 1)
        if k == "last_level" and v.strip():
            meta["last_level"] = v.strip()
        elif k in ("psi_rank", "collected_count", "saved_at"):
            try:
                meta[k] = int(v.strip())
            except ValueError:
                pass
    return meta


def list_coop_save_slot_options(saves_dir: Path = COOP_SAVES_DIR) -> list[tuple[str, str]]:
    """Returns selectable (slot_id, label) choices for Co-op Campaign saves."""
    level_names = {code: name.split(" (")[0] for code, name in START_LEVELS}
    opts: list[tuple[str, str]] = [("", "New Co-op Adventure (No Save Slot)")]
    for idx in (1, 2, 3):
        sid = f"slot{idx}"
        info = read_coop_save_summary(sid, saves_dir)
        if info:
            lvl = level_names.get(info["last_level"], info["last_level"])
            opts.append((sid, f"Slot {idx} - {lvl} (Rank {info['psi_rank']})"))
        else:
            opts.append((sid, f"Slot {idx} - New Save"))
    return opts


def delete_coop_save_slot(slot_id: str, saves_dir: Path = COOP_SAVES_DIR) -> bool:
    clean = "".join(ch for ch in (slot_id or "").lower() if ch.isalnum() or ch in "_-")[:24]
    if not clean or clean in ("new", "none", "unsaved"):
        return False
    p = saves_dir / f"{clean}.save"
    try:
        if p.is_file():
            p.unlink()
            return True
    except OSError:
        pass
    return False


def parse_steam_library_folders(vdf_path: Path) -> list[Path]:
    """Parses Steam's libraryfolders.vdf to locate Psychonauts across secondary drives / SD cards."""
    libraries: list[Path] = []
    try:
        if not vdf_path.is_file():
            return libraries
        text = vdf_path.read_text(encoding="utf-8", errors="ignore")
    except OSError:
        return libraries
    for m in re.finditer(r'"path"\s+"([^"]+)"', text):
        raw = m.group(1).replace("\\\\", "\\").strip()
        if raw:
            p = Path(raw)
            if p not in libraries:
                libraries.append(p)
    return libraries


def discover_steam_psychonauts_dirs() -> list[Path]:
    """Finds all candidate Steam Psychonauts install directories (native Steam, Flatpak Steam, extra libraries)."""
    steam_roots = [
        Path.home() / ".local" / "share" / "Steam",
        Path.home() / ".steam" / "steam",
        Path.home() / ".steam" / "root",
        Path.home() / ".var" / "app" / "com.valvesoftware.Steam" / ".local" / "share" / "Steam",
    ]
    out: list[Path] = []
    seen: set[str] = set()

    def add_candidate(d: Path) -> None:
        key = str(d)
        if key not in seen:
            seen.add(key)
            out.append(d)

    for root in steam_roots:
        add_candidate(root / "steamapps" / "common" / "Psychonauts")
        for lib in parse_steam_library_folders(root / "steamapps" / "libraryfolders.vdf"):
            add_candidate(lib / "steamapps" / "common" / "Psychonauts")
    return out


def detect_install_edition(game_dir: Path) -> str:
    """Identifies whether a detected Psychonauts directory is GOG, Native Steam, or Proton Steam."""
    has_linux = (game_dir / "Psychonauts").is_file()
    has_win = (game_dir / "Psychonauts.exe").is_file()
    if not has_linux and not has_win:
        return ""
    low = str(game_dir).lower()
    is_steam = (
        "steamapps" in low
        or (game_dir / "steam_api.dll").is_file()
        or (game_dir / "libsteam_api.so").is_file()
        or (game_dir / "steam_appid.txt").is_file()
    )
    if is_steam:
        return "Steam Ready" if has_linux else "Steam (Proton)"
    return "GOG Ready" if has_linux else "Windows Ready"


@dataclass(frozen=True)
class GameCopy:
    """A Psychonauts install on this computer."""

    path: Path
    store: str  # "Steam", "GOG" or "" when it can't be told
    playable: bool  # False for the Windows version, which multiplayer for Linux can't start


def game_copy(folder: Path) -> GameCopy | None:
    """The copy in exactly this folder, or None when the game isn't there."""
    edition = detect_install_edition(folder)
    if not edition:
        return None
    gog = "gog" in str(folder).lower() or (folder.parent / "gameinfo").is_file() or any(folder.glob("goggame-*"))
    store = "Steam" if edition.startswith("Steam") else "GOG" if gog else ""
    return GameCopy(folder, store, (folder / "Psychonauts").is_file())


def game_copy_near(folder: Path) -> GameCopy | None:
    """The copy a player means when they pick `folder`: there, or one step off, such as the Steam
    library, the GOG folder above `game`, or a folder inside the game."""
    near = [folder, folder / "game", folder / "Psychonauts", folder / "Psychonauts" / "game",
            folder / "common" / "Psychonauts", folder / "steamapps" / "common" / "Psychonauts", folder.parent]
    copies = [copy for copy in map(game_copy, near) if copy]
    return next((copy for copy in copies if copy.playable), copies[0] if copies else None)


def brain_tumbler_game_dir() -> Path | None:
    """The folder chosen in Brain Tumbler."""
    pl = load_brain_tumbler_settings()
    return Path(pl.game_dir).expanduser() if pl.found and pl.game_dir else None


def find_game_copies() -> list[GameCopy]:
    """Every copy in the usual places, the ones multiplayer can start first."""
    places = [
        Path.home() / "Games" / "GOG" / "Psychonauts" / "game",
        Path.home() / "GOG Games" / "Psychonauts" / "game",
        Path.home() / "Games" / "Psychonauts" / "game",
        Path.home() / "Games" / "Psychonauts",
        *discover_steam_psychonauts_dirs(),
    ]
    launcher_dir = brain_tumbler_game_dir()
    if launcher_dir:
        places[:0] = [launcher_dir, launcher_dir / "game"]
    found: dict[Path, GameCopy] = {}
    for place in places:
        try:
            copy = game_copy(place)
            # ~/.steam/steam links to ~/.local/share/Steam, which is still one copy
            real = place.resolve()
        except OSError:
            continue
        if copy and real not in found:
            found[real] = copy
    return sorted(found.values(), key=lambda copy: not copy.playable)


def resolve_game_dir(candidate: str | Path | None) -> Path:
    """Finds the Psychonauts game directory (the given one, Brain Tumbler's, GOG or Steam)."""
    if candidate:
        p = Path(candidate).expanduser()
        for folder in (p, p / "game"):
            if game_copy(folder):
                return folder
    copies = find_game_copies()
    if copies:
        return copies[0].path
    return Path(candidate).expanduser() if candidate else (Path.home() / "Games" / "GOG" / "Psychonauts" / "game")


def sanitize_ini_value(value: str, max_len: int = 64) -> str:
    """Strips newlines, NULs, and control characters to prevent INI / env injection."""
    clean = "".join(ch for ch in (value or "") if ord(ch) >= 0x20 and ord(ch) != 0x7F)
    return clean.strip()[:max_len]


def kept_ini_settings(ini_path: Path) -> str:
    """Discord settings a player set by hand, which the launcher has no switch for."""
    kept: dict[str, str] = {}
    try:
        lines = ini_path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return ""
    for line in lines:
        m = re.fullmatch(
            r"\s*(?:(discord_presence|discord_invites)\s*=\s*(true|false|1|0|yes|no|on|off)|(discord_app_id)\s*=\s*([0-9]{17,20}))\s*",
            line, re.IGNORECASE)
        if m:
            kept[(m[1] or m[3]).lower()] = (m[2] or m[4]).lower()
    return "".join(f"{k} = {v}\n" for k, v in kept.items())


def changed_world_rules(cfg: LauncherConfig) -> list[tuple[str, bool]]:
    """The enemy and animal rules that differ from normal. The game treats any that are written as the
    player's choice, and otherwise uses the mode's defaults (Free-Roam is peaceful)."""
    normal = (("enemies_attack", True), ("attack_passive_animals", True), ("peaceful_aggressive_animals", False))
    return [(key, getattr(cfg, key)) for key, usual in normal if getattr(cfg, key) != usual]


def write_ini(game_dir: Path, cfg: LauncherConfig) -> Path:
    ini_path = game_dir / "brain-tumbler.ini"
    mode = cfg.mode if cfg.mode in LAUNCH_MODES else "standby"
    port = cfg.port if 1 <= int(cfg.port) <= 65535 else 27777
    host = sanitize_ini_value(cfg.host, 64) or "127.0.0.1"
    name = sanitize_ini_value(cfg.name, 32) or "Raz"
    char_ids = {c[0] for c in CHARACTERS}
    character = cfg.character if cfg.character in char_ids else "raz"
    gm_ids = {m[0] for m in GAMEMODES}
    gamemode = cfg.gamemode if cfg.gamemode in gm_ids else "freeroam"
    raw_lvl = "".join(ch for ch in (cfg.start_level or "") if ch.isalnum() or ch == "_")[:16]
    start_level = raw_lvl if (mode == "client") else (raw_lvl or "CAMA")
    relay_host = sanitize_ini_value(cfg.relay_host, 64)
    relay_port = cfg.relay_port if 1 <= int(cfg.relay_port) <= 65535 else 27779
    room_code = "".join(ch for ch in (cfg.room_code or "") if ch.isalnum() or ch in "-_")[:32]
    host_fingerprint = "".join(ch for ch in (cfg.host_fingerprint or "") if ch.isalnum())[:16]
    server_name = sanitize_ini_value(cfg.server_name, 48).replace("|", "-")
    lobby_password = sanitize_ini_value(cfg.lobby_password, 64)
    save_slot = "".join(ch for ch in (cfg.coop_save_slot or "").lower() if ch.isalnum() or ch in "_-")[:24]
    seeker_map = "".join(ch for ch in (cfg.seeker_start_map or "CAMA") if ch.isalnum() or ch == "_")[:16] or "CAMA"
    hide_time = max(5, min(120, int(cfg.hide_time_sec)))
    round_time = max(30, min(600, int(cfg.round_time_sec)))
    init_seekers = max(1, min(3, int(cfg.initial_seekers)))
    score_goal = max(50, min(1000, int(cfg.score_goal)))
    enemy_dmg = max(0, min(400, int(cfg.enemy_damage_pct)))
    enemy_hp = max(50, min(500, int(cfg.enemy_health_pct)))
    enemy_spd = max(50, min(250, int(cfg.enemy_speed_pct)))
    grav_pct = max(25, min(200, int(cfg.gravity_pct)))
    pspd_pct = max(50, min(250, int(cfg.player_speed_pct)))
    pscale_pct = max(50, min(175, int(cfg.player_scale_pct)))
    content = (
        "; Generated by Brain Tumbler's Lobby Launcher\n"
        "[multiplayer]\n"
        f"mode = {mode}\n"
        f"host = {host}\n"
        f"port = {port}\n"
        f"name = {name}\n"
        f"character = {character}\n"
        f"gamemode = {gamemode}\n"
        f"skip_intro = {'true' if cfg.skip_intro else 'false'}\n"
        f"keep_cutscenes = {'true' if cfg.keep_cutscenes else 'false'}\n"
        f"start_level = {start_level}\n"
        f"relay_host = {relay_host}\n"
        f"relay_port = {relay_port}\n"
        f"room_code = {room_code}\n"
        f"host_fingerprint = {host_fingerprint}\n"
        f"join = {sanitize_ini_value(without_invite_password(cfg.join), MAX_INVITE)}\n"
        f"server_name = {server_name}\n"
        f"public_listing = {'true' if cfg.public_listing else 'false'}\n"
        f"play_online = {'true' if cfg.play_online else 'false'}\n"
        f"unlock_all_powers = {'true' if cfg.unlock_all_powers else 'false'}\n"
        f"unlock_all_items = {'true' if cfg.unlock_all_items else 'false'}\n"
        f"hub_warp_portal = {'true' if cfg.hub_warp_portal else 'false'}\n"
        f"show_story_intro = {'true' if cfg.show_story_intro else 'false'}\n"
        f"free_roam_override = {'true' if cfg.free_roam_override else 'false'}\n"
        f"coop_save_slot = {save_slot}\n"
        f"hide_time_sec = {hide_time}\n"
        f"round_time_sec = {round_time}\n"
        f"caught_join_seekers = {'true' if cfg.caught_join_seekers else 'false'}\n"
        f"initial_seekers = {init_seekers}\n"
        f"seeker_start_map = {seeker_map}\n"
        f"score_goal = {score_goal}\n"
        f"player_collision = {'true' if cfg.player_collision else 'false'}\n"
        f"friendly_fire = {'true' if cfg.friendly_fire else 'false'}\n"
        f"enemy_damage_pct = {enemy_dmg}\n"
        f"enemy_health_pct = {enemy_hp}\n"
        f"enemy_speed_pct = {enemy_spd}\n"
        f"gravity_pct = {grav_pct}\n"
        f"player_speed_pct = {pspd_pct}\n"
        f"player_scale_pct = {pscale_pct}\n"
        f"one_hit_ko = {'true' if cfg.one_hit_ko else 'false'}\n"
        f"regenerate_health = {'true' if cfg.regenerate_health else 'false'}\n"
        f"unlimited_lives = {'true' if cfg.unlimited_lives else 'false'}\n"
        f"unlimited_ammo = {'true' if cfg.unlimited_ammo else 'false'}\n"
        f"fix_known_bugs = {'true' if cfg.fix_known_bugs else 'false'}\n"
        f"coop_revive = {'true' if cfg.coop_revive else 'false'}\n"
        f"shared_healing = {'true' if cfg.shared_healing else 'false'}\n"
        f"show_radar = {'true' if cfg.show_radar else 'false'}\n"
        f"compact_hud = {'true' if cfg.compact_hud else 'false'}\n"
        f"dedicated_host = {'1' if cfg.dedicated_host else '0'}\n"
        f"dedicated_server = {'1' if cfg.dedicated_server else '0'}\n"
        f"server_console = {sanitize_ini_value(cfg.server_console, 512)}\n"
        + "".join(f"{key} = {'true' if on else 'false'}\n" for key, on in changed_world_rules(cfg))
        + kept_ini_settings(ini_path)
    )
    ini_path.write_text(content, encoding="utf-8")
    return ini_path


def find_bundled_so() -> Path | None:
    here = Path(__file__).resolve().parent.parent
    candidates = [
        here / "libbraintumbler.so",
        here.parent / "build-linux32" / "libbraintumbler.so",
        Path("/app/share/brain-tumbler-multiplayer/libbraintumbler.so"),
    ]
    for c in candidates:
        if c.is_file():
            return c
    return None


def stage_so_for_host() -> Path | None:
    """Atomically stages libbraintumbler.so into ~/.local/share/brain-tumbler-multiplayer (avoids SIGBUS on live instances)."""
    src = find_bundled_so()
    if not src:
        return None
    dst_dir = Path.home() / ".local" / "share" / "brain-tumbler-multiplayer"
    dst_dir.mkdir(parents=True, exist_ok=True)
    dst = dst_dir / "libbraintumbler.so"
    tmp = dst_dir / f".libbraintumbler.so.{os.getpid()}.tmp"
    shutil.copy2(src, tmp)
    os.replace(tmp, dst)
    return dst


def is_flatpak() -> bool:
    return Path("/.flatpak-info").is_file()


def _read_display_settings(game_dir: Path | None = None) -> tuple[int, int, bool]:
    """Reads ScreenWidth/ScreenHeight/FullScreen from Psychonauts DisplaySettings.ini."""
    candidates = [Path.home() / ".local" / "share" / "Psychonauts" / "DisplaySettings.ini"]
    if game_dir:
        candidates.append(game_dir / "DisplaySettings.ini")
    width, height, fullscreen = 1280, 720, False
    for ini in candidates:
        if ini.is_file():
            try:
                for line in ini.read_text(encoding="utf-8", errors="ignore").splitlines():
                    key, sep, val = line.partition("=")
                    if not sep:
                        continue
                    k = key.strip().lower()
                    v = val.strip().lower()
                    if k == "screenwidth":
                        width = max(640, int(v))
                    elif k == "screenheight":
                        height = max(480, int(v))
                    elif k == "fullscreen":
                        fullscreen = v in ("true", "1", "yes")
            except (OSError, ValueError):
                pass
            break
    return width, height, fullscreen


def _gamescope_available() -> bool:
    return shutil.which("gamescope") is not None


def launch_psychonauts(game_dir: Path, cfg: LauncherConfig, headless: bool = False) -> subprocess.Popen:
    """Starts the game. headless=True (brain-tumbler-server) skips Gamescope and turns sound off;
    the caller points DISPLAY at a virtual screen."""
    binary = game_dir / "Psychonauts"
    if not binary.is_file():
        if (game_dir / "Psychonauts.exe").is_file():
            raise FileNotFoundError(
                "Detected a Windows/Proton Steam install (Psychonauts.exe) without the native Linux binary. "
                "In Steam -> Psychonauts -> Properties -> Compatibility, uncheck 'Force Steam Play' to use the "
                "native Linux build (recommended), OR copy dinput8.dll into the folder and set Steam Launch Options "
                "to: WINEDLLOVERRIDES=\"dinput8=n,b\" %command%"
            )
        raise FileNotFoundError(
            f"Could not find native Psychonauts binary at {binary}. "
            "Run brain-tumbler-multiplayer --choose-game to choose another copy."
        )

    from .content_filter import valid_public_name
    if not valid_public_name(cfg.name, 32) or not valid_public_name(cfg.server_name, 48):
        raise ValueError("Invalid player or lobby name. Use visible text within the UTF-8 length limit.")

    staged_so = stage_so_for_host()
    if not staged_so:
        raise FileNotFoundError(
            "Could not find libbraintumbler.so to inject multiplayer. Please reinstall Brain Tumbler."
        )

    write_ini(game_dir, cfg)

    is_steam_install = (
        "steamapps" in str(game_dir).lower()
        or (game_dir / "libsteam_api.so").is_file()
        or (game_dir / "steam_appid.txt").is_file()
    )

    safe_mode = cfg.mode if cfg.mode in LAUNCH_MODES else "standby"
    safe_port = cfg.port if 1 <= int(cfg.port) <= 65535 else 27777
    safe_host = sanitize_ini_value(cfg.host, 64) or "127.0.0.1"
    safe_name = cfg.name.strip() or "Raz"
    safe_char = cfg.character if cfg.character in {c[0] for c in CHARACTERS} else "raz"
    safe_gm = cfg.gamemode if cfg.gamemode in {m[0] for m in GAMEMODES} else "freeroam"
    raw_lvl = "".join(ch for ch in (cfg.start_level or "") if ch.isalnum() or ch == "_")[:16]
    safe_lvl = raw_lvl if (safe_mode == "client") else (raw_lvl or "CAMA")
    safe_relay_host = sanitize_ini_value(cfg.relay_host, 64)
    safe_relay_port = cfg.relay_port if 1 <= int(cfg.relay_port) <= 65535 else 27779
    safe_room_code = "".join(ch for ch in (cfg.room_code or "") if ch.isalnum() or ch in "-_")[:32]
    safe_fingerprint = "".join(ch for ch in (cfg.host_fingerprint or "") if ch.isalnum())[:16]
    safe_server_name = sanitize_ini_value(cfg.server_name, 48).replace("|", "-")
    # Spaces around a password are part of it
    safe_password = "".join(ch for ch in cfg.lobby_password or "" if ord(ch) >= 0x20 and ord(ch) != 0x7F)[:64]

    # Inherit Brain Tumbler settings & modernization fixes if installed on this system
    pl_settings: BrainTumblerSettings = load_brain_tumbler_settings()
    if pl_settings.found:
        apply_inherited_profile_fixes(
            pl_settings,
            data_dir=Path.home() / ".local" / "share" / "Psychonauts",
            game_dir=game_dir,
        )
        apply_inherited_linux_openal_fix(game_dir, pl_settings.linux_use_system_openal)

    want_gamescope = (
        not headless
        and (pl_settings.use_gamescope if pl_settings.found else True)
        and _gamescope_available()
    )
    inherited_env = build_inherited_linux_env(pl_settings, using_gamescope=want_gamescope)
    if headless:
        # No speakers on a server: OpenAL Soft and SDL both have silent drivers
        inherited_env["ALSOFT_DRIVERS"] = "null"
        inherited_env["SDL_AUDIODRIVER"] = "dummy"
        inherited_env["SDL_VIDEODRIVER"] = "x11"

    compat_sdl_dir = Path("/app/share/brain-tumbler-multiplayer/lib32")
    has_flatpak_sdl_compat = is_flatpak() and (compat_sdl_dir / "libSDL-1.2.so.0").is_file()

    ld_parts: list[str] = []
    if has_flatpak_sdl_compat:
        # Prefer bundled 32-bit sdl12-compat + Flatpak Compat.i386 SDL2/SDL3/OpenAL
        # BEFORE "." so Psychonauts runs natively on Wayland inside the Flatpak sandbox.
        ld_parts.append(str(compat_sdl_dir))
        ld_parts.append("/app/lib/i386-linux-gnu")
    ld_parts.append(".")
    existing_ld = os.environ.get("LD_LIBRARY_PATH", "")
    if existing_ld:
        ld_parts.append(existing_ld)
    if is_flatpak() and "/app/lib/i386-linux-gnu" not in ld_parts and "/app/lib/i386-linux-gnu" not in existing_ld:
        ld_parts.append("/app/lib/i386-linux-gnu")

    if has_flatpak_sdl_compat and not want_gamescope:
        inherited_env["SDL12COMPAT_OPENGL_SCALING"] = "0"
        if os.environ.get("WAYLAND_DISPLAY"):
            inherited_env["SDL_VIDEODRIVER"] = "wayland"
            inherited_env["SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR"] = "1"
        elif os.environ.get("DISPLAY"):
            inherited_env["SDL_VIDEODRIVER"] = "x11"
        # SDL2/SDL3 via sdl12-compat uses pipewire/pulseaudio automatically (SDL 1.2 "pulse" is invalid)
        if inherited_env.get("SDL_AUDIODRIVER") == "pulse":
            inherited_env.pop("SDL_AUDIODRIVER", None)
    if is_flatpak():
        # Share ~/.local/share/Psychonauts (DisplaySettings.ini, Profiles, saves) with native & Brain Tumbler
        inherited_env["XDG_DATA_HOME"] = str(Path.home() / ".local" / "share")

    # Always provide an OpenAL Soft config with 1024 sources on Linux so Psychonauts' CAudioDrv
    # never hits AL_OUT_OF_MEMORY or cuts off streamed music/voice lines after character switches.
    if "ALSOFT_CONF" not in inherited_env:
        alsoft_dir = Path.home() / ".local" / "share" / "brain-tumbler-multiplayer"
        try:
            alsoft_dir.mkdir(parents=True, exist_ok=True)
            alsoft_path = alsoft_dir / "alsoft.conf"
            alsoft_path.write_text("[general]\nsources = 1024\nperiods = 4\nperiod_size = 1024\n", encoding="utf-8")
            inherited_env["ALSOFT_CONF"] = str(alsoft_path)
        except OSError:
            pass

    launch_settings = [
        f"LD_LIBRARY_PATH={':'.join(ld_parts)}",
        *[f"{k}={v}" for k, v in inherited_env.items()],
        f"BRAIN_TUMBLER_MODE={safe_mode}",
        f"BRAIN_TUMBLER_HOST={safe_host}",
        f"BRAIN_TUMBLER_PORT={safe_port}",
        f"BRAIN_TUMBLER_NAME={safe_name}",
        f"BRAIN_TUMBLER_CHAR={safe_char}",
        f"BRAIN_TUMBLER_GAMEMODE={safe_gm}",
        f"BRAIN_TUMBLER_SKIP_INTRO={'1' if cfg.skip_intro else '0'}",
        f"BRAIN_TUMBLER_KEEP_CUTSCENES={'1' if cfg.keep_cutscenes else '0'}",
        f"BRAIN_TUMBLER_START_LEVEL={safe_lvl}",
        f"BRAIN_TUMBLER_RELAY_HOST={safe_relay_host}",
        f"BRAIN_TUMBLER_RELAY_PORT={safe_relay_port}",
        f"BRAIN_TUMBLER_ROOM_CODE={safe_room_code}",
        f"BRAIN_TUMBLER_HOST_FINGERPRINT={safe_fingerprint}",
        f"BRAIN_TUMBLER_JOIN={sanitize_ini_value(cfg.join, MAX_INVITE)}",
        f"BRAIN_TUMBLER_SERVER_NAME={safe_server_name}",
        f"BRAIN_TUMBLER_PASSWORD={safe_password}",
        f"BRAIN_TUMBLER_RELAY_ONLY={'1' if cfg.relay_only or os.environ.get('BRAIN_TUMBLER_RELAY_ONLY') == '1' else '0'}",
        f"BRAIN_TUMBLER_PUBLIC={'1' if cfg.public_listing else '0'}",
        f"BRAIN_TUMBLER_PLAY_ONLINE={'1' if cfg.play_online else '0'}",
        f"BRAIN_TUMBLER_UNLOCK_ALL_POWERS={'1' if cfg.unlock_all_powers else '0'}",
        f"BRAIN_TUMBLER_UNLOCK_ALL_ITEMS={'1' if cfg.unlock_all_items else '0'}",
        f"BRAIN_TUMBLER_HUB_PORTAL={'1' if cfg.hub_warp_portal else '0'}",
        f"BRAIN_TUMBLER_SHOW_STORY_INTRO={'1' if cfg.show_story_intro else '0'}",
        f"BRAIN_TUMBLER_FREE_ROAM={'1' if cfg.free_roam_override else '0'}",
        f"BRAIN_TUMBLER_SAVE_SLOT={''.join(ch for ch in (cfg.coop_save_slot or '').lower() if ch.isalnum() or ch in '_-')[:24]}",
        f"BRAIN_TUMBLER_HIDE_TIME={max(5, min(120, int(cfg.hide_time_sec)))}",
        f"BRAIN_TUMBLER_ROUND_TIME={max(30, min(600, int(cfg.round_time_sec)))}",
        f"BRAIN_TUMBLER_CAUGHT_SEEKERS={'1' if cfg.caught_join_seekers else '0'}",
        f"BRAIN_TUMBLER_INITIAL_SEEKERS={max(1, min(3, int(cfg.initial_seekers)))}",
        f"BRAIN_TUMBLER_SEEKER_MAP={''.join(ch for ch in (cfg.seeker_start_map or 'CAMA') if ch.isalnum() or ch == '_')[:16] or 'CAMA'}",
        f"BRAIN_TUMBLER_SCORE_GOAL={max(50, min(1000, int(cfg.score_goal)))}",
        f"BRAIN_TUMBLER_PLAYER_COLLISION={'1' if cfg.player_collision else '0'}",
        f"BRAIN_TUMBLER_FRIENDLY_FIRE={'1' if cfg.friendly_fire else '0'}",
        f"BRAIN_TUMBLER_ENEMY_DAMAGE_PCT={max(0, min(400, int(cfg.enemy_damage_pct)))}",
        f"BRAIN_TUMBLER_ENEMY_HEALTH_PCT={max(50, min(500, int(cfg.enemy_health_pct)))}",
        f"BRAIN_TUMBLER_ENEMY_SPEED_PCT={max(50, min(250, int(cfg.enemy_speed_pct)))}",
        f"BRAIN_TUMBLER_GRAVITY_PCT={max(25, min(200, int(cfg.gravity_pct)))}",
        f"BRAIN_TUMBLER_PLAYER_SPEED_PCT={max(50, min(250, int(cfg.player_speed_pct)))}",
        f"BRAIN_TUMBLER_PLAYER_SCALE_PCT={max(50, min(175, int(cfg.player_scale_pct)))}",
        f"BRAIN_TUMBLER_ONE_HIT_KO={'1' if cfg.one_hit_ko else '0'}",
        f"BRAIN_TUMBLER_REGENERATE_HEALTH={'1' if cfg.regenerate_health else '0'}",
        f"BRAIN_TUMBLER_UNLIMITED_LIVES={'1' if cfg.unlimited_lives else '0'}",
        f"BRAIN_TUMBLER_UNLIMITED_AMMO={'1' if cfg.unlimited_ammo else '0'}",
        f"BRAIN_TUMBLER_FIX_KNOWN_BUGS={'1' if cfg.fix_known_bugs else '0'}",
        *(f"BRAIN_TUMBLER_{key.upper()}={'1' if on else '0'}" for key, on in changed_world_rules(cfg)),
        f"BRAIN_TUMBLER_COOP_REVIVE={'1' if cfg.coop_revive else '0'}",
        f"BRAIN_TUMBLER_SHARED_HEALING={'1' if cfg.shared_healing else '0'}",
        f"BRAIN_TUMBLER_SHOW_RADAR={'1' if cfg.show_radar else '0'}",
        f"BRAIN_TUMBLER_COMPACT_HUD={'1' if cfg.compact_hud else '0'}",
        f"BRAIN_TUMBLER_DEDICATED_HOST={'1' if cfg.dedicated_host else '0'}",
        f"BRAIN_TUMBLER_DEDICATED_SERVER={'1' if cfg.dedicated_server else '0'}",
        f"BRAIN_TUMBLER_SERVER_CONSOLE={sanitize_ini_value(cfg.server_console, 512)}",
    ]
    if is_steam_install:
        launch_settings.extend([f"SteamAppId={STEAM_APP_ID}", f"SteamGameId={STEAM_APP_ID}"])
    if staged_so:
        preload_parts = [str(staged_so)]
        if pl_settings.found and pl_settings.graphics_env and pl_settings.graphics_lib_path:
            preload_parts.append(str(pl_settings.graphics_lib_path))
        existing = os.environ.get("LD_PRELOAD", "")
        if existing:
            preload_parts.append(existing)
        launch_settings.append(f"LD_PRELOAD={':'.join(preload_parts)}")

    extra_cli = parse_safe_extra_args(pl_settings.extra_args) if pl_settings.found else []
    raw_cmd = ["./Psychonauts", *extra_cli]
    child_env = os.environ.copy()
    child_env.update(item.split("=", 1) for item in launch_settings)
    if want_gamescope:
        game_w, game_h, is_fullscreen = _read_display_settings(game_dir)
        gs_cmd = [
            "gamescope",
            "-w",
            str(game_w),
            "-h",
            str(game_h),
            "--force-grab-cursor",
        ]
        if is_fullscreen:
            gs_cmd.append("-f")
        else:
            gs_cmd.extend(["-W", str(game_w), "-H", str(game_h)])
        gs_cmd.append("--")
        # Keep the game's loader and graphics overrides off Gamescope itself.
        game_arguments = [value for value in launch_settings if not value.startswith("BRAIN_TUMBLER_")]
        raw_cmd = [*gs_cmd, "env", *game_arguments, *raw_cmd]
        child_env = os.environ.copy()
        child_env.update(item.split("=", 1) for item in launch_settings if item.startswith("BRAIN_TUMBLER_"))

    log_dir = Path.home() / ".local" / "share" / "brain-tumbler-multiplayer"
    log_dir.mkdir(parents=True, exist_ok=True)
    log_role = cfg.mode if cfg.mode in ("host", "client") else "standby"
    with open(log_dir / f"game-{log_role}.log", "w", encoding="utf-8", errors="replace") as game_log:
        return subprocess.Popen(raw_cmd, cwd=str(game_dir), stdout=game_log,
                                stderr=subprocess.STDOUT, env=child_env)
