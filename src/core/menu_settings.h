#pragma once

// What the in-game menu remembers between launches: the player's name and character, the last
// Host choices and the Options. Kept in a small file of its own in the player's settings folder, so it works when
// the game folder can't be written and doesn't touch the launcher's brain-tumbler.ini.
// See "Saved Choices" in docs/in-game-menu.md.

#include "core/config.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace psycoop {

// The choices the menu saves. Everything else still comes from brain-tumbler.ini or the launcher.
struct MenuChoices {
    std::string player_name;
    std::string character;
    std::string gamemode;
    std::string start_level;
    std::string server_name;
    bool keep_cutscenes = true;
    bool play_online = false;
    bool public_listing = true;
    // Options
    std::string psynet_server;  // host:port of the PsyNet directory. Empty uses the launcher's or the default.
    bool relay_only = false;    // keep the player's IP private: connect through PsyNet only
    int menu_players = 2;       // others on the brain: 0 off, 1 see them without being seen, 2 on
    // Newest first. A room is "CODE@server:port Name", and a character is its short name.
    std::vector<std::string> recent_rooms;
    std::vector<std::string> favorite_rooms;
    std::vector<std::string> recent_servers;
    std::vector<std::string> recent_characters;
    // Host rules, as brain-tumbler.ini keys and values. BrainMenu checks each one when reading.
    std::vector<std::pair<std::string, std::string>> rules;
};

// The PsyNet directory the launchers use when nothing else is set
inline constexpr const char* kDefaultPsyNetDirectory = "2.31.227.157:27779";

inline std::string menu_settings_dir() {
    namespace fs = std::filesystem;
    fs::path dir;
#if defined(_WIN32)
    if (const char* appdata = std::getenv("APPDATA")) dir = fs::path(appdata) / "BrainTumblerMultiplayer";
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME")) dir = fs::path(home) / "Library" / "Application Support" / "BrainTumblerMultiplayer";
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) dir = fs::path(xdg) / "brain-tumbler-multiplayer";
    else if (const char* home = std::getenv("HOME")) dir = fs::path(home) / ".config" / "brain-tumbler-multiplayer";
#endif
    return dir.empty() ? std::string() : dir.string();
}

inline std::string menu_settings_path() {
    const std::string dir = menu_settings_dir();
    return dir.empty() ? std::string() : (std::filesystem::path(dir) / "in-game-menu.ini").string();
}

// The last hosting setup, which the launcher's Hosting tab reads and writes too (ui/hosting_file.h)
inline std::string hosting_path() {
    const std::string dir = menu_settings_dir();
    return dir.empty() ? std::string() : (std::filesystem::path(dir) / "hosting.json").string();
}

// A second start with an invite leaves it here for the game that's already running, which takes the
// file and deletes it. The starter sees it go and doesn't start another copy.
inline std::string join_request_path() {
    const std::string dir = menu_settings_dir();
    return dir.empty() ? std::string() : (std::filesystem::path(dir) / "join-request.txt").string();
}

// The invite in the file, which is deleted. Empty when there's none, when it's more than a minute old
// (no starter waits that long), or when it couldn't be moved (it would be joined again and again).
inline std::string take_join_request(const std::string& path) {
    if (path.empty()) return {};
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return {};
    // Moved aside first, so an invite that arrives meanwhile isn't deleted unread
    const std::string taken = path + ".taken";
    std::filesystem::remove(taken, ec);
    std::filesystem::rename(path, taken, ec);
    if (ec) return {};
    const auto written = std::filesystem::last_write_time(taken, ec);
    const bool old = ec || std::filesystem::file_time_type::clock::now() - written > std::chrono::seconds(60);
    std::string invite;
    if (!old) {
        std::ifstream in(taken, std::ios::binary);
        char buf[512] = {};
        in.read(buf, sizeof(buf));
        invite.assign(buf, static_cast<std::size_t>(in.gcount()));
    }
    std::filesystem::remove(taken, ec);
    return trim_copy(invite.substr(0, invite.find_first_of("\r\n")));
}

// Keeps only printable text, without the characters the settings file uses, and at most `max` bytes
inline std::string clean_menu_text(const std::string& raw, std::size_t max) {
    std::string out;
    for (unsigned char c : raw) {
        if (c < 0x20 || c == 0x7f || c == '=' || c == '#' || c == ';' || c == '[' || c == ']') continue;
        if (out.size() >= max) break;
        out.push_back(static_cast<char>(c));
    }
    return trim_copy(out);
}

inline constexpr std::size_t kMaxRecentRooms = 8;
inline constexpr std::size_t kMaxFavoriteRooms = 24;
inline constexpr std::size_t kMaxRecentServers = 5;
inline constexpr std::size_t kMaxRecentCharacters = 5;

inline void add_menu_line(std::vector<std::string>& list, const std::string& raw, std::size_t max) {
    const std::string line = clean_menu_text(raw, 160);
    if (!line.empty() && list.size() < max) list.push_back(line);
}

// Fills `out` from the file. False when there is no file, which leaves `out` as it was.
inline bool load_menu_choices(const std::string& path, MenuChoices& out) {
    if (path.empty()) return false;
    std::ifstream in(path);
    if (!in.is_open()) return false;
    std::string line;
    while (std::getline(in, line)) {
        line = trim_copy(line);
        const std::size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        const std::string key = trim_copy(line.substr(0, eq));
        const std::string val = trim_copy(line.substr(eq + 1));
        if (key == "name") out.player_name = clean_menu_text(val, 32);
        else if (key == "character") out.character = clean_menu_text(val, 48);
        else if (key == "gamemode") out.gamemode = clean_menu_text(val, 48);
        else if (key == "start_level") out.start_level = clean_menu_text(val, 16);
        else if (key == "server_name") out.server_name = clean_menu_text(val, 48);
        else if (key == "keep_cutscenes") out.keep_cutscenes = parse_bool_str(val, out.keep_cutscenes);
        else if (key == "play_online") out.play_online = parse_bool_str(val, out.play_online);
        else if (key == "public_listing") out.public_listing = parse_bool_str(val, out.public_listing);
        else if (key == "psynet_server") out.psynet_server = clean_menu_text(val, 80);
        else if (key == "relay_only") out.relay_only = parse_bool_str(val, out.relay_only);
        else if (key == "menu_players" && val.size() == 1 && val[0] >= '0' && val[0] <= '2') out.menu_players = val[0] - '0';
        else if (key == "recent_room") add_menu_line(out.recent_rooms, val, kMaxRecentRooms);
        else if (key == "favorite_room") add_menu_line(out.favorite_rooms, val, kMaxFavoriteRooms);
        else if (key == "recent_server") add_menu_line(out.recent_servers, val, kMaxRecentServers);
        else if (key == "recent_character") add_menu_line(out.recent_characters, val, kMaxRecentCharacters);
        else if (out.rules.size() < 256) out.rules.emplace_back(clean_menu_text(key, 48), clean_menu_text(val, 48));
    }
    return true;
}

inline bool save_menu_choices(const std::string& path, const MenuChoices& c) {
    if (path.empty()) return false;
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out.is_open()) return false;
        out << "# Written by the multiplayer in-game menu\n"
            << "name = " << clean_menu_text(c.player_name, 32) << "\n"
            << "character = " << clean_menu_text(c.character, 48) << "\n"
            << "gamemode = " << clean_menu_text(c.gamemode, 48) << "\n"
            << "start_level = " << clean_menu_text(c.start_level, 16) << "\n"
            << "keep_cutscenes = " << (c.keep_cutscenes ? "1" : "0") << "\n"
            << "server_name = " << clean_menu_text(c.server_name, 48) << "\n"
            << "play_online = " << (c.play_online ? "1" : "0") << "\n"
            << "public_listing = " << (c.public_listing ? "1" : "0") << "\n"
            << "psynet_server = " << clean_menu_text(c.psynet_server, 80) << "\n"
            << "relay_only = " << (c.relay_only ? "1" : "0") << "\n"
            << "menu_players = " << c.menu_players << "\n";
        const auto list = [&](const char* key, const std::vector<std::string>& lines) {
            for (const auto& line : lines) out << key << " = " << clean_menu_text(line, 160) << "\n";
        };
        list("recent_room", c.recent_rooms);
        list("favorite_room", c.favorite_rooms);
        list("recent_server", c.recent_servers);
        list("recent_character", c.recent_characters);
        for (const auto& [key, val] : c.rules) out << clean_menu_text(key, 48) << " = " << clean_menu_text(val, 48) << "\n";
        if (!out.good()) return false;
    }
    std::filesystem::rename(tmp, p, ec);
    if (ec) {
        // Some Windows runtimes won't rename over an existing file
        std::error_code ignored;
        std::filesystem::remove(p, ignored);
        ec.clear();
        std::filesystem::rename(tmp, p, ec);
    }
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

// Splits "host:port", using `fallback_port` when there's no port. False for anything else.
inline bool parse_menu_host_port(const std::string& text, std::string& host, std::uint16_t& port,
                                 std::uint16_t fallback_port) {
    const std::string t = trim_copy(text);
    const std::size_t colon = t.rfind(':');
    std::string h = colon == std::string::npos ? t : t.substr(0, colon);
    int p = fallback_port;
    if (colon != std::string::npos) {
        const std::string digits = t.substr(colon + 1);
        if (digits.empty() || digits.size() > 5) return false;
        for (char c : digits) {
            if (c < '0' || c > '9') return false;
        }
        p = std::stoi(digits);
    }
    if (h.empty() || h.size() > 253 || p < 1 || p > 65535) return false;
    for (char c : h) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
        if (!ok) return false;
    }
    host = h;
    port = static_cast<std::uint16_t>(p);
    return true;
}

// PsyNet reads this when it connects, so setting it here covers sessions started from the menu
inline void set_relay_only(bool on) {
#if defined(_WIN32)
    _putenv_s("BRAIN_TUMBLER_RELAY_ONLY", on ? "1" : "0");
#else
    setenv("BRAIN_TUMBLER_RELAY_ONLY", on ? "1" : "0", 1);
#endif
}

} // namespace psycoop
