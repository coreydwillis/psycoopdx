#pragma once

#include "sync/sync_types.h"
#include "ui/ui_scale.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <sstream>
#include <string>

namespace psycoop {

struct CoopConfig {
    std::string mode = "standby"; // "host", "client", "menu" (pick in the brain menu), or "standby"
    std::string host_ip = "127.0.0.1";
    std::uint16_t port = 27777;
    std::string player_name = "Raz";
    std::string character = "raz";
    std::string gamemode = "freeroam"; // people gather in the Hangout, then switch to what they want to play
    bool skip_intro = true;        // Skip opening logos/menus and warp directly into start_level
    bool keep_cutscenes = true;    // Story scenes play unless the host opts out.
    std::string start_level = "CAMA"; // Default starting world (Whispering Rock Campground)
    std::string relay_host;           // Optional PsyNet open-source online relay hostname/IP
    std::uint16_t relay_port = 27779; // Default RelayServer UDP port
    std::string room_code;            // Online room code registered with/joined via PsyNet relay
    std::string host_fingerprint;     // Host key fingerprint from an invite (CODE@relay#FINGERPRINT)
    std::string join_invite;          // menu mode only: an invite to join once the menu loads (a braintumbler:// link, CODE@relay, ...)
    std::string server_name;          // Optional public lobby display name in Online Server Browser
    bool invite_password = false;     // Host: invites carry the password, so invited friends skip typing it
    std::string lobby_password;       // Optional password (hashed via SHA-256 before UDP handshake)
    bool public_listing = true;       // Show room in PsyNet public server browser when using relay
    bool play_online = false;         // menu mode: Host starts online (through PsyNet). The starters pass the old launcher's choice
    bool unlock_all_powers = false;   // Server-wide option: unlock all 8 PSI abilities for everyone
    bool unlock_all_items = false;    // Server-wide option: unlock all key Psychonauts inventory tools & CU doors
    bool hub_warp_portal = true;      // Spawn a direct-warp Psychic Portal in Whispering Rock Main Grounds
    bool show_story_intro = true;     // Co-op option: a new story starts with Psychonauts' opening movie (INTRO.bik)
    bool wait_for_players = true;     // Co-op option: a new story waits in a room until everyone is ready, then starts for all
    bool free_roam_override = false;  // Co-op option: override gated progression & unlock all 48 levels + Hub Portal
    std::string coop_save_slot;       // Optional Co-op multiplayer save slot ("slot1", "slot2", "slot3")
    int hide_time_sec = 20;           // Customizable Hide & Seek countdown seconds
    int round_time_sec = 180;         // Customizable competitive round length in seconds
    int auto_start_players = 0;       // Rounds start by themselves with this many players (0 = the host starts them)
    int round_break_sec = 30;         // Seconds between rounds (0 = the host starts each round)
    bool caught_join_seekers = true;  // Hide & Seek: caught Hiders become Seekers over time
    int initial_seekers = 1;          // Starting Seekers / Alpha Censors / IT count (1..3)
    std::string seeker_start_map = "CAMA"; // Seeker starting/holding map (defaults to Main Hub CAMA)
    int score_goal = 200;             // Target score for Figment Hunt / King of the Mind
    std::map<std::string, float> mode_settings; // The /modeset numbers by name, from modeset_<name>. Missing ones are normal
    bool player_collision = false;    // Solid player-to-player body collision / blocking
    bool friendly_fire = false;       // Allow players to damage and knock back each other with melee & PSI powers
    int enemy_damage_pct = 100;       // Damage players take from anything but other players (0..400, 0 = none)
    int enemy_health_pct = 100;       // Enemy & boss health multiplier percentage (50..500, 100 = 1.0x)
    int enemy_speed_pct = 100;        // Enemy & boss speed multiplier percentage (50..250, 100 = 1.0x)
    int gravity_pct = 100;            // Server-wide gravity scale percentage (25..200, 50 = Moon Gravity, 100 = Normal)
    int player_speed_pct = 100;       // Server-wide player movement speed percentage (50..250, 150 = Turbo, 100 = Normal)
    int player_scale_pct = 100;       // Server-wide character scale percentage (50..175, 55 = Tiny, 100 = Normal, 165 = Giant)
    bool one_hit_ko = false;          // Server-wide One-Hit KO challenge modifier (any hit triggers KO / Downed stasis)
    bool enemies_attack = true;       // Whether enemies & bosses attack players (OFF = Peaceful Mode, ideal for Free-Roam Hangout)
    bool attack_passive_animals = true; // Whether non-aggressive animals (squirrels, birds, bunnies, fish) can be attacked (OFF = safe/unattackable)
    bool peaceful_aggressive_animals = false; // Whether aggressive animals (bears, cougars, rats, etc.) are peaceful & unattackable
    bool regenerate_health = false;   // These four are the ones in core/shared_options.h
    bool unlimited_lives = false;
    bool unlimited_ammo = false;
    bool fix_known_bugs = true;
    // The ini file or environment sets these three, so Free-Roam's peaceful defaults leave them alone
    bool enemies_attack_set = false;
    bool attack_passive_animals_set = false;
    bool peaceful_aggressive_animals_set = false;
    bool coop_revive = true;          // Co-op Psychic Revive: downed stasis & teammate rescue instead of instant KO
    bool host_migration = true;       // When the host leaves, another player becomes the host
    bool rules_popup = true;          // Players see a short pop-up with the rules when they join, or when the mode or rules change
    bool shared_healing = true;       // Shared Co-op Healing: health pickups share +1 HP with teammates in the same map
    bool show_radar = true;           // Show circular Psychic Compass Radar HUD overlay (#67)
    bool cutscene_character = false;  // Personal choice for real-time scenes using the player actor
    bool compact_hud = false;         // Compact HUD layout: hides bottom hotkey strip & trims status bar (#67)
    int ui_scale = 100;               // UI Scale in percent, on top of the automatic size for the screen (src/ui/ui_scale.h)
    bool dedicated_host = false;      // Always-On Dedicated Host mode (auto-rotates party modes + /vote enabled)
    bool dedicated_server = false;    // Dedicated server: host is the authority but not a player (implies dedicated_host)
    std::filesystem::path hosting_file; // A hosting setup to use (ui/hosting_file.h). In menu mode the menu hosts with it by itself
    std::string hosting_error;        // Why hosting_file couldn't be used. Hosting doesn't start then
    std::string hosting_note;         // What was left out of hosting_file
    std::string server_console;       // Folder brain-tumbler-server uses for console commands and status.json
    bool discord_presence = true;     // Show "Playing Brain Tumbler" in Discord (needs the Discord desktop app)
    bool discord_invites = true;      // Add Discord's Join / Invite to Join buttons for online rooms
    std::string discord_app_id;       // Overrides the built-in Discord application (digits only)
};

// The smallest and largest value each number can have, wherever it was set
struct NumberLimit {
    int CoopConfig::*field;
    int min;
    int max;
};

inline const std::array<NumberLimit, 12>& number_limits() {
    static constexpr std::array<NumberLimit, 12> kLimits = {{
        {&CoopConfig::enemy_damage_pct, 0, 400},
        {&CoopConfig::enemy_health_pct, 50, 500},
        {&CoopConfig::enemy_speed_pct, 50, 250},
        {&CoopConfig::gravity_pct, 25, 200},
        {&CoopConfig::player_speed_pct, 50, 250},
        {&CoopConfig::player_scale_pct, 50, 175},
        {&CoopConfig::hide_time_sec, 5, 120},
        {&CoopConfig::round_time_sec, 30, 1800},
        {&CoopConfig::auto_start_players, 0, 16},
        {&CoopConfig::round_break_sec, 0, 120},
        {&CoopConfig::initial_seekers, 1, 3},
        {&CoopConfig::score_goal, 10, 5000},
    }};
    return kLimits;
}

inline bool parse_bool_str(const std::string& val, bool fallback) {
    std::string low;
    low.reserve(val.size());
    for (unsigned char c : val) {
        if (c >= 'A' && c <= 'Z') low.push_back(static_cast<char>(c - 'A' + 'a'));
        else low.push_back(static_cast<char>(c));
    }
    if (low == "1" || low == "true" || low == "yes" || low == "on") return true;
    if (low == "0" || low == "false" || low == "no" || low == "off") return false;
    return fallback;
}

inline std::uint16_t parse_port_str(const std::string& val, std::uint16_t fallback) {
    const int p = std::atoi(val.c_str());
    if (p >= 1 && p <= 65535) return static_cast<std::uint16_t>(p);
    return fallback;
}

inline std::string trim_copy(const std::string& s) {
    const std::size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    const std::size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

// One "key = value" line of brain-tumbler.ini
inline void apply_config_setting(CoopConfig& cfg, const std::string& key, const std::string& val) {
    if (key == "mode") cfg.mode = val;
    else if (key == "host") cfg.host_ip = val;
    else if (key == "port") cfg.port = parse_port_str(val, cfg.port);
    else if (key == "name" || key == "player_name") cfg.player_name = val;
    else if (key == "character") cfg.character = val;
    else if (key == "gamemode") cfg.gamemode = val;
    else if (key == "skip_intro") cfg.skip_intro = parse_bool_str(val, cfg.skip_intro);
    else if (key == "keep_cutscenes") cfg.keep_cutscenes = parse_bool_str(val, cfg.keep_cutscenes);
    else if (key == "start_level") cfg.start_level = val;
    else if (key == "relay_host") cfg.relay_host = val;
    else if (key == "relay_port") cfg.relay_port = parse_port_str(val, cfg.relay_port);
    else if (key == "room_code") cfg.room_code = val;
    else if (key == "host_fingerprint") cfg.host_fingerprint = val;
    else if (key == "join") cfg.join_invite = val;
    else if (key == "server_name") cfg.server_name = val;
    else if (key == "password" || key == "lobby_password") cfg.lobby_password = val;
    else if (key == "invite_password") cfg.invite_password = parse_bool_str(val, cfg.invite_password);
    else if (key == "public_listing" || key == "public") cfg.public_listing = parse_bool_str(val, cfg.public_listing);
    else if (key == "play_online") cfg.play_online = parse_bool_str(val, cfg.play_online);
    else if (key == "unlock_all_powers" || key == "all_powers") cfg.unlock_all_powers = parse_bool_str(val, cfg.unlock_all_powers);
    else if (key == "unlock_all_items" || key == "all_items") cfg.unlock_all_items = parse_bool_str(val, cfg.unlock_all_items);
    else if (key == "hub_warp_portal" || key == "warp_portal") cfg.hub_warp_portal = parse_bool_str(val, cfg.hub_warp_portal);
    else if (key == "show_story_intro" || key == "story_intro") cfg.show_story_intro = parse_bool_str(val, cfg.show_story_intro);
    else if (key == "free_roam_override" || key == "free_roam") cfg.free_roam_override = parse_bool_str(val, cfg.free_roam_override);
    else if (key == "coop_save_slot" || key == "save_slot") cfg.coop_save_slot = val;
    else if (key == "hide_time" || key == "hide_time_sec") cfg.hide_time_sec = std::atoi(val.c_str());
    else if (key == "round_time" || key == "round_time_sec") cfg.round_time_sec = std::atoi(val.c_str());
    else if (key == "auto_start_players") cfg.auto_start_players = std::atoi(val.c_str());
    else if (key == "round_break_sec") cfg.round_break_sec = std::atoi(val.c_str());
    else if (key == "caught_join_seekers") cfg.caught_join_seekers = parse_bool_str(val, cfg.caught_join_seekers);
    else if (key == "initial_seekers") cfg.initial_seekers = std::atoi(val.c_str());
    else if (key == "seeker_start_map" || key == "seeker_map") cfg.seeker_start_map = val;
    else if (key == "score_goal") cfg.score_goal = std::atoi(val.c_str());
    else if (key.rfind("modeset_", 0) == 0) {
        char* end = nullptr;
        const float number = std::strtof(val.c_str(), &end);
        if (end != val.c_str() && *end == '\0') cfg.mode_settings[key.substr(8)] = number;
    }
    else if (key == "player_collision" || key == "collision") cfg.player_collision = parse_bool_str(val, cfg.player_collision);
    else if (key == "friendly_fire" || key == "pvp") cfg.friendly_fire = parse_bool_str(val, cfg.friendly_fire);
    else if (key == "enemy_damage_pct" || key == "enemy_damage") cfg.enemy_damage_pct = std::atoi(val.c_str());
    else if (key == "enemy_health_pct" || key == "enemy_health") cfg.enemy_health_pct = std::atoi(val.c_str());
    else if (key == "enemy_speed_pct" || key == "enemy_speed") cfg.enemy_speed_pct = std::atoi(val.c_str());
    else if (key == "gravity_pct" || key == "gravity") cfg.gravity_pct = std::atoi(val.c_str());
    else if (key == "player_speed_pct" || key == "player_speed" || key == "speed_pct") cfg.player_speed_pct = std::atoi(val.c_str());
    else if (key == "player_scale_pct" || key == "player_scale" || key == "scale_pct") cfg.player_scale_pct = std::atoi(val.c_str());
    else if (key == "one_hit_ko" || key == "hardcore") cfg.one_hit_ko = parse_bool_str(val, cfg.one_hit_ko);
    else if (key == "enemies_attack") { cfg.enemies_attack = parse_bool_str(val, cfg.enemies_attack); cfg.enemies_attack_set = true; }
    else if (key == "peaceful") { cfg.enemies_attack = !parse_bool_str(val, !cfg.enemies_attack); cfg.enemies_attack_set = true; }
    else if (key == "attack_passive_animals") { cfg.attack_passive_animals = parse_bool_str(val, cfg.attack_passive_animals); cfg.attack_passive_animals_set = true; }
    else if (key == "protect_passive_animals") { cfg.attack_passive_animals = !parse_bool_str(val, !cfg.attack_passive_animals); cfg.attack_passive_animals_set = true; }
    else if (key == "peaceful_aggressive_animals" || key == "peaceful_animals") { cfg.peaceful_aggressive_animals = parse_bool_str(val, cfg.peaceful_aggressive_animals); cfg.peaceful_aggressive_animals_set = true; }
    else if (key == "regenerate_health") cfg.regenerate_health = parse_bool_str(val, cfg.regenerate_health);
    else if (key == "unlimited_lives") cfg.unlimited_lives = parse_bool_str(val, cfg.unlimited_lives);
    else if (key == "unlimited_ammo") cfg.unlimited_ammo = parse_bool_str(val, cfg.unlimited_ammo);
    else if (key == "fix_known_bugs") cfg.fix_known_bugs = parse_bool_str(val, cfg.fix_known_bugs);
    else if (key == "wait_for_players") cfg.wait_for_players = parse_bool_str(val, cfg.wait_for_players);
    else if (key == "host_migration") cfg.host_migration = parse_bool_str(val, cfg.host_migration);
    else if (key == "rules_popup") cfg.rules_popup = parse_bool_str(val, cfg.rules_popup);
    else if (key == "coop_revive" || key == "revive") cfg.coop_revive = parse_bool_str(val, cfg.coop_revive);
    else if (key == "shared_healing" || key == "shared_heal") cfg.shared_healing = parse_bool_str(val, cfg.shared_healing);
    else if (key == "show_radar" || key == "radar") cfg.show_radar = parse_bool_str(val, cfg.show_radar);
    else if (key == "cutscene_character") cfg.cutscene_character = parse_bool_str(val, cfg.cutscene_character);
    else if (key == "compact_hud" || key == "compact") cfg.compact_hud = parse_bool_str(val, cfg.compact_hud);
    else if (key == "ui_scale") cfg.ui_scale = valid_ui_scale(std::atoi(val.c_str()));
    else if (key == "dedicated_host" || key == "always_on_host") cfg.dedicated_host = parse_bool_str(val, cfg.dedicated_host);
    else if (key == "dedicated_server") cfg.dedicated_server = parse_bool_str(val, cfg.dedicated_server);
    else if (key == "server_console") cfg.server_console = val;
    else if (key == "discord_presence" || key == "discord") cfg.discord_presence = parse_bool_str(val, cfg.discord_presence);
    else if (key == "discord_invites") cfg.discord_invites = parse_bool_str(val, cfg.discord_invites);
    else if (key == "discord_app_id") cfg.discord_app_id = val;
}

inline std::string lower_copy(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// server.ini, for a dedicated server on Windows and macOS (docs/dedicated-server.md). On Linux
// brain-tumbler-server reads the same file itself and passes the game a finished brain-tumbler.ini.
inline constexpr const char* kNewServerFile =
    "; Settings for a dedicated server. Restart the server after a change.\n"
    "; What each one does: https://github.com/coreydwillis/brain-tumbler/blob/main/docs/dedicated-server.md\n"
    "\n[server]\n"
    "; The room's name in the online list, and the server's name among the players\n"
    "name = Brain Tumbler Dedicated Server\n"
    "host_name = Server\n"
    "password =\n"
    "gamemode = freeroam\n"
    "start_level = CAMA\n"
    "; Show the room in the public online list\n"
    "public = yes\n"
    "; The PsyNet server. Empty means LAN and direct IP only.\n"
    "directory = 2.31.227.157:27779\n"
    "; Empty makes a hard-to-guess code once and keeps it in server-room-code.txt\n"
    "room_code =\n"
    "port = 27777\n"
    "; A hosting setup exported from Brain Tumbler, in this folder. What it says wins over this file.\n"
    "; hosting = my-setup.json\n"
    "; Start the game again if it crashes\n"
    "restart = yes\n"
    "\n[rules]\n"
    "; Any host setting by its brain-tumbler.ini name, such as:\n"
    "; friendly_fire = true\n"
    "; round_time_sec = 240\n";

inline std::string server_room_code(const std::string& text) {
    std::string out;
    for (unsigned char c : text) {
        if (out.size() < 32 && c < 0x80 && (std::isalnum(c) || c == '-' || c == '_')) out.push_back(static_cast<char>(c));
    }
    return out;
}

// The code a server without its own room_code keeps, so its invite stays the same after a restart
inline std::string kept_server_room_code(const std::filesystem::path& file) {
    std::string code;
    if (std::ifstream in(file); in) std::getline(in, code);
    code = server_room_code(code);
    if (!code.empty()) return code;
    static constexpr char kLetters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::random_device random;
    std::uniform_int_distribution<std::size_t> pick(0, sizeof(kLetters) - 2);
    code = "PSY-";
    for (int i = 0; i < 8; ++i) code.push_back(kLetters[pick(random)]);
    std::ofstream(file, std::ios::trunc) << code << '\n';
    return code;
}

// Makes this a dedicated server with the settings in `path`, which is written first if it's missing
inline void apply_server_file(CoopConfig& cfg, const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream(path, std::ios::trunc) << kNewServerFile;
    }
    cfg.mode = "host";
    cfg.dedicated_server = true;
    cfg.dedicated_host = true;
    cfg.server_name = "Brain Tumbler Dedicated Server";
    cfg.player_name = "Server";
    cfg.gamemode = "freeroam";
    std::string directory = "2.31.227.157:27779";
    std::string room_code;
    std::string section;
    std::string line;
    std::ifstream in(path);
    while (std::getline(in, line)) {
        if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3); // Notepad may add this
        line = trim_copy(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line[0] == '[') {
            section = lower_copy(line);
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = lower_copy(trim_copy(line.substr(0, eq)));
        const std::string val = trim_copy(line.substr(eq + 1));
        if (section == "[server]") {
            if (key == "name") cfg.server_name = val;
            else if (key == "host_name") cfg.player_name = val.empty() ? "Server" : val;
            else if (key == "directory") directory = val;
            else if (key == "hosting") cfg.hosting_file = val.empty() ? std::filesystem::path() : path.parent_path() / std::filesystem::u8path(val);
            else if (key == "room_code") room_code = server_room_code(val);
            else if (key == "password" || key == "gamemode" || key == "public" || key == "port" || key == "start_level") {
                if (!val.empty() || key == "password") apply_config_setting(cfg, key, val);
            }
        } else if (section == "[rules]") {
            // The ones [server] or the server itself sets
            static constexpr const char* kServerOwns[] = {"mode", "host", "port", "name", "player_name", "server_name", "gamemode", "start_level",
                "password", "lobby_password", "public", "public_listing", "join", "relay_host", "relay_port", "room_code",
                "dedicated_host", "always_on_host", "dedicated_server", "server_console", "skip_intro"};
            if (std::none_of(std::begin(kServerOwns), std::end(kServerOwns), [&](const char* k) { return key == k; })) {
                apply_config_setting(cfg, key, val);
            }
        }
    }
    cfg.skip_intro = true;
    cfg.join_invite.clear();
    cfg.relay_host.clear();
    cfg.room_code.clear();
    if (directory.empty()) return;
    const std::size_t colon = directory.rfind(':');
    cfg.relay_host = directory.substr(0, colon);
    cfg.relay_port = colon == std::string::npos ? std::uint16_t{27779} : parse_port_str(directory.substr(colon + 1), 27779);
    cfg.room_code = room_code.empty() ? kept_server_room_code(path.parent_path() / "server-room-code.txt") : room_code;
}

// Loads brain-tumbler.ini if present, then overlays BRAIN_TUMBLER_* environment variables
inline CoopConfig load_coop_config(const std::string& ini_path = "brain-tumbler.ini") {
    CoopConfig cfg;

    std::ifstream in(ini_path);
    if (in.is_open()) {
        std::string line;
        while (std::getline(in, line)) {
            line = trim_copy(line);
            if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') {
                continue;
            }
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = trim_copy(line.substr(0, eq));
            const std::string val = trim_copy(line.substr(eq + 1));

            apply_config_setting(cfg, key, val);
        }
    }

    if (const char* v = std::getenv("BRAIN_TUMBLER_MODE")) cfg.mode = v;
    if (cfg.mode == "join") cfg.mode = "client";
    if (const char* v = std::getenv("BRAIN_TUMBLER_HOST")) cfg.host_ip = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_PORT")) cfg.port = parse_port_str(v, cfg.port);
    if (const char* v = std::getenv("BRAIN_TUMBLER_NAME")) cfg.player_name = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_CHAR")) cfg.character = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_CHARACTER")) cfg.character = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_GAMEMODE")) cfg.gamemode = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_SKIP_INTRO")) cfg.skip_intro = parse_bool_str(v, cfg.skip_intro);
    if (const char* v = std::getenv("BRAIN_TUMBLER_KEEP_CUTSCENES")) cfg.keep_cutscenes = parse_bool_str(v, cfg.keep_cutscenes);
    if (const char* v = std::getenv("BRAIN_TUMBLER_START_LEVEL")) cfg.start_level = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_RELAY_HOST")) cfg.relay_host = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_RELAY_PORT")) cfg.relay_port = parse_port_str(v, cfg.relay_port);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ROOM_CODE")) cfg.room_code = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_HOST_FINGERPRINT")) cfg.host_fingerprint = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_JOIN")) cfg.join_invite = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_SERVER_NAME")) cfg.server_name = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_PASSWORD")) cfg.lobby_password = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_SHOW_RADAR")) cfg.show_radar = parse_bool_str(v, cfg.show_radar);
    if (const char* v = std::getenv("BRAIN_TUMBLER_COMPACT_HUD")) cfg.compact_hud = parse_bool_str(v, cfg.compact_hud);
    if (const char* v = std::getenv("BRAIN_TUMBLER_UI_SCALE")) cfg.ui_scale = valid_ui_scale(std::atoi(v));
    if (const char* v = std::getenv("BRAIN_TUMBLER_DEDICATED_HOST")) cfg.dedicated_host = parse_bool_str(v, cfg.dedicated_host);
    if (const char* v = std::getenv("BRAIN_TUMBLER_DEDICATED_SERVER")) cfg.dedicated_server = parse_bool_str(v, cfg.dedicated_server);
    if (const char* v = std::getenv("BRAIN_TUMBLER_SERVER_CONSOLE")) cfg.server_console = v;
    if (cfg.mode != "host") cfg.dedicated_server = false;
    if (cfg.dedicated_server) cfg.dedicated_host = true;
    if (const char* v = std::getenv("BRAIN_TUMBLER_DISCORD_PRESENCE")) cfg.discord_presence = parse_bool_str(v, cfg.discord_presence);
    if (const char* v = std::getenv("BRAIN_TUMBLER_DISCORD_INVITES")) cfg.discord_invites = parse_bool_str(v, cfg.discord_invites);
    if (const char* v = std::getenv("BRAIN_TUMBLER_DISCORD_APP_ID")) cfg.discord_app_id = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_PUBLIC")) cfg.public_listing = parse_bool_str(v, cfg.public_listing);
    if (const char* v = std::getenv("BRAIN_TUMBLER_PLAY_ONLINE")) cfg.play_online = parse_bool_str(v, cfg.play_online);
    if (const char* v = std::getenv("BRAIN_TUMBLER_UNLOCK_ALL_POWERS")) cfg.unlock_all_powers = parse_bool_str(v, cfg.unlock_all_powers);
    if (const char* v = std::getenv("BRAIN_TUMBLER_UNLOCK_ALL_ITEMS")) cfg.unlock_all_items = parse_bool_str(v, cfg.unlock_all_items);
    if (const char* v = std::getenv("BRAIN_TUMBLER_HUB_PORTAL")) cfg.hub_warp_portal = parse_bool_str(v, cfg.hub_warp_portal);
    if (const char* v = std::getenv("BRAIN_TUMBLER_SHOW_STORY_INTRO")) cfg.show_story_intro = parse_bool_str(v, cfg.show_story_intro);
    if (const char* v = std::getenv("BRAIN_TUMBLER_FREE_ROAM")) cfg.free_roam_override = parse_bool_str(v, cfg.free_roam_override);
    if (const char* v = std::getenv("BRAIN_TUMBLER_SAVE_SLOT")) cfg.coop_save_slot = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_HIDE_TIME")) cfg.hide_time_sec = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ROUND_TIME")) cfg.round_time_sec = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_AUTO_START_PLAYERS")) cfg.auto_start_players = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ROUND_BREAK")) cfg.round_break_sec = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_CAUGHT_SEEKERS")) cfg.caught_join_seekers = parse_bool_str(v, cfg.caught_join_seekers);
    if (const char* v = std::getenv("BRAIN_TUMBLER_INITIAL_SEEKERS")) cfg.initial_seekers = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_SEEKER_MAP")) cfg.seeker_start_map = v;
    if (const char* v = std::getenv("BRAIN_TUMBLER_SCORE_GOAL")) cfg.score_goal = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_PLAYER_COLLISION")) cfg.player_collision = parse_bool_str(v, cfg.player_collision);
    if (const char* v = std::getenv("BRAIN_TUMBLER_FRIENDLY_FIRE")) cfg.friendly_fire = parse_bool_str(v, cfg.friendly_fire);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ENEMY_DAMAGE_PCT")) cfg.enemy_damage_pct = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ENEMY_HEALTH_PCT")) cfg.enemy_health_pct = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ENEMY_SPEED_PCT")) cfg.enemy_speed_pct = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_GRAVITY_PCT")) cfg.gravity_pct = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_PLAYER_SPEED_PCT")) cfg.player_speed_pct = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_PLAYER_SCALE_PCT")) cfg.player_scale_pct = std::atoi(v);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ONE_HIT_KO")) cfg.one_hit_ko = parse_bool_str(v, cfg.one_hit_ko);
    if (const char* v = std::getenv("BRAIN_TUMBLER_ENEMIES_ATTACK")) { cfg.enemies_attack = parse_bool_str(v, cfg.enemies_attack); cfg.enemies_attack_set = true; }
    if (const char* v = std::getenv("BRAIN_TUMBLER_ATTACK_PASSIVE_ANIMALS")) { cfg.attack_passive_animals = parse_bool_str(v, cfg.attack_passive_animals); cfg.attack_passive_animals_set = true; }
    if (const char* v = std::getenv("BRAIN_TUMBLER_PEACEFUL_AGGRESSIVE_ANIMALS")) { cfg.peaceful_aggressive_animals = parse_bool_str(v, cfg.peaceful_aggressive_animals); cfg.peaceful_aggressive_animals_set = true; }
    if (const char* v = std::getenv("BRAIN_TUMBLER_REGENERATE_HEALTH")) cfg.regenerate_health = parse_bool_str(v, cfg.regenerate_health);
    if (const char* v = std::getenv("BRAIN_TUMBLER_UNLIMITED_LIVES")) cfg.unlimited_lives = parse_bool_str(v, cfg.unlimited_lives);
    if (const char* v = std::getenv("BRAIN_TUMBLER_UNLIMITED_AMMO")) cfg.unlimited_ammo = parse_bool_str(v, cfg.unlimited_ammo);
    if (const char* v = std::getenv("BRAIN_TUMBLER_FIX_KNOWN_BUGS")) cfg.fix_known_bugs = parse_bool_str(v, cfg.fix_known_bugs);
    if (const char* v = std::getenv("BRAIN_TUMBLER_WAIT_FOR_PLAYERS")) cfg.wait_for_players = parse_bool_str(v, cfg.wait_for_players);
    if (const char* v = std::getenv("BRAIN_TUMBLER_HOST_MIGRATION")) cfg.host_migration = parse_bool_str(v, cfg.host_migration);
    if (const char* v = std::getenv("BRAIN_TUMBLER_RULES_POPUP")) cfg.rules_popup = parse_bool_str(v, cfg.rules_popup);
    if (const char* v = std::getenv("BRAIN_TUMBLER_COOP_REVIVE")) cfg.coop_revive = parse_bool_str(v, cfg.coop_revive);
    if (const char* v = std::getenv("BRAIN_TUMBLER_SHARED_HEALING")) cfg.shared_healing = parse_bool_str(v, cfg.shared_healing);

    // After everything else, so what's in it wins
#ifdef _WIN32
    const wchar_t* hosting_file = _wgetenv(L"BRAIN_TUMBLER_HOST_FILE");
    const wchar_t* server_file = _wgetenv(L"BRAIN_TUMBLER_SERVER_FILE"); // the folder can have any letters in it
#else
    const char* hosting_file = std::getenv("BRAIN_TUMBLER_HOST_FILE");
    const char* server_file = std::getenv("BRAIN_TUMBLER_SERVER_FILE");
#endif
    if (hosting_file && *hosting_file) cfg.hosting_file = std::filesystem::path(hosting_file);
    if (server_file && *server_file) apply_server_file(cfg, std::filesystem::path(server_file));
    if (cfg.gamemode == "freeroam" || cfg.gamemode == "free_roam" || cfg.gamemode == "hangout" || cfg.gamemode == "chill") {
        if (!cfg.enemies_attack_set) cfg.enemies_attack = false;
        if (!cfg.attack_passive_animals_set) cfg.attack_passive_animals = false;
        if (!cfg.peaceful_aggressive_animals_set) cfg.peaceful_aggressive_animals = true;
    }

    for (const auto& l : number_limits()) cfg.*l.field = std::clamp(cfg.*l.field, l.min, l.max);

    return cfg;
}

} // namespace psycoop
