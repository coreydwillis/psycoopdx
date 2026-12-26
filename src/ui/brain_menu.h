#pragma once

// The multiplayer main menu, inside the game's own brain menu (level STMU). The Lua side
// (kSharedLuaHelperChunkMenu) relabels the doors and reports the one the player picks. This side
// shows that door's panel, then starts the session. Raz only jumps through the door once hosting or
// connecting has worked, so going back never has to undo anything. See docs/in-game-menu.md.

#include "core/config.h"
#include "core/menu_settings.h"
#include "core/session_start.h"
#include "mods/character_registry.h"
#include "mods/gamemode_manager.h"
#include "mods/world_registry.h"
#include "net/invite_password.h"
#include "net/lan_discovery.h"
#include "net/network_manager.h"
#include "net/online_lobbies.h"
#include "ui/menu_crowd.h"
#include "net/discord_presence.h"
#include "ui/clipboard.h"
#include "ui/help_pages.h"
#include "ui/hosting_file.h"
#include "ui/ingame_overlay_controller.h"
#include "ui/menu_rules.h"
#include "ui/screen_keyboard.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <future>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace psycoop {

struct JoinTarget {
    std::string host;
    std::uint16_t port = 27777;
    std::string room_code;    // empty for a direct address
    std::string fingerprint;  // empty when the invite has none
    std::string password;     // only when the host put it in the invite
};

inline std::optional<std::uint16_t> parse_menu_port(const std::string& text) {
    if (text.empty() || text.size() > 5 ||
        !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
        return std::nullopt;
    }
    const int port = std::stoi(text);
    if (port < 1 || port > 65535) return std::nullopt;
    return static_cast<std::uint16_t>(port);
}

// Reads what a player can type to join: a room code (CAMP-482), an invite (CODE@server:port, with an
// optional #FINGERPRINT), a direct invite (PSY-XXXX-XXXX-XXXX) or an address (IP or name, with an
// optional port).
inline std::optional<JoinTarget> parse_join_target(const std::string& typed, const std::string& relay_host,
                                                   std::uint16_t relay_port) {
    std::string text = trim_copy(typed);
    JoinTarget out;
    const auto upper = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return s;
    };
    const auto valid_host = [](const std::string& h) {
        return !h.empty() && h.size() <= 253 && std::all_of(h.begin(), h.end(), [](unsigned char c) {
            return std::isalnum(c) != 0 || c == '.' || c == '-';
        });
    };
    const auto digits = [](const std::string& s) {
        return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    };
    const auto valid_room = [&](const std::string& r) {
        return r.size() >= 2 && r.size() <= 32 && !digits(r) && std::all_of(r.begin(), r.end(), [](unsigned char c) {
            return std::isalnum(c) != 0 || c == '-' || c == '_';
        });
    };
    const auto split_port = [&](const std::string& s, std::uint16_t fallback) {
        const std::size_t colon = s.rfind(':');
        out.host = trim_copy(s.substr(0, colon));
        out.port = fallback;
        if (colon != std::string::npos) {
            const auto port = parse_menu_port(trim_copy(s.substr(colon + 1)));
            if (!port) return false;
            out.port = *port;
        }
        return valid_host(out.host);
    };

    if (const std::size_t hash = text.rfind('#'); hash != std::string::npos) {
        std::string last = text.substr(hash + 1);
        const std::size_t dot = last.find('.');
        if (dot != std::string::npos) {
            const auto password = decode_invite_password(last.substr(dot + 1));
            if (!password) return std::nullopt;
            out.password = *password;
            last.resize(dot);
        }
        for (char c : upper(last)) {
            if (std::isalnum(static_cast<unsigned char>(c)) != 0) out.fingerprint.push_back(c);
        }
        // A broken fingerprint can't check the host, so don't join as if it did
        if (out.fingerprint.size() != 16 && !(dot != std::string::npos && last.empty())) return std::nullopt;
        text = trim_copy(text.substr(0, hash));
    }
    if (text.empty()) return std::nullopt;

    // A shared invite: "Join my Brain Tumbler room. Paste this in Join Game: braintumbler://host:port/CODE"
    static constexpr const char* kSharePrefix = "Join my Brain Tumbler room. Paste this in Join Game: ";
    if (text.rfind(kSharePrefix, 0) == 0) text = trim_copy(text.substr(std::char_traits<char>::length(kSharePrefix)));
    if (upper(text).rfind("BRAINTUMBLER://", 0) == 0) {
        std::string rest = text.substr(15);
        while (!rest.empty() && rest.back() == '/') rest.pop_back();
        const std::size_t slash = rest.find('/');
        if (slash == std::string::npos) return std::nullopt;
        out.room_code = trim_copy(rest.substr(slash + 1));
        if (!valid_room(out.room_code) || !split_port(rest.substr(0, slash), 27779)) return std::nullopt;
        return out;
    }

    if (const std::size_t at = text.find('@'); at != std::string::npos) {
        out.room_code = trim_copy(text.substr(0, at));
        if (!valid_room(out.room_code) || !split_port(text.substr(at + 1), 27779)) return std::nullopt;
        return out;
    }
    if (upper(text).rfind("PSY-", 0) == 0) {
        std::string hex;
        for (char c : text.substr(4)) {
            if (c == '-' || c == ' ') continue;
            if (std::isxdigit(static_cast<unsigned char>(c)) == 0) return std::nullopt;
            hex.push_back(c);
        }
        if (hex.size() != 12) return std::nullopt;
        const auto byte = [&](std::size_t i) { return std::stoi(hex.substr(i * 2, 2), nullptr, 16); };
        out.host = std::to_string(byte(0)) + "." + std::to_string(byte(1)) + "." + std::to_string(byte(2)) + "." +
                   std::to_string(byte(3));
        out.port = static_cast<std::uint16_t>(byte(4) * 256 + byte(5));
        if (out.port == 0) return std::nullopt;
        return out;
    }
    if (text.find('.') != std::string::npos || text.find(':') != std::string::npos || upper(text) == "LOCALHOST") {
        if (!split_port(text, 27777)) return std::nullopt;
        return out;
    }
    if (!valid_room(text) || relay_host.empty()) return std::nullopt;
    // Servers match room codes exactly. The ones we make are capitals, so "camp-482" means CAMP-482.
    const std::size_t dash = text.find('-');
    const bool made_by_us = dash != std::string::npos && dash > 0 && text.size() - dash == 4 &&
                            digits(text.substr(dash + 1)) &&
                            std::all_of(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(dash),
                                        [](unsigned char c) { return std::isalpha(c) != 0; });
    out.room_code = made_by_us ? upper(text) : text;
    out.host = relay_host;
    out.port = relay_port;
    return out;
}

inline std::string random_room_code() {
    static constexpr const char* kWords[] = {"CAMP", "BRAIN", "GOGGLE", "RAZ", "MIND", "FORD", "LILI", "SASHA", "MILLA"};
    std::random_device rd;
    return std::string(kWords[rd() % std::size(kWords)]) + "-" + std::to_string(100 + rd() % 900);
}

// A room code a host can pick: 4 to 32 letters, digits, - and _, that also reads back as a room code
// when a friend types it. Letters become capitals, so nobody has to match them.
inline std::optional<std::string> clean_room_code(const std::string& typed) {
    std::string code = trim_copy(typed);
    for (char& c : code) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (code.size() < 4 || code == "LOCALHOST") return std::nullopt;
    const auto target = parse_join_target(code, "server", 27779);
    if (!target || target->host != "server" || target->room_code != code) return std::nullopt;
    return code;
}

// A room the menu remembers, saved as "CODE@server:port Name"
struct SavedRoom {
    std::string code;
    std::string host;
    std::uint16_t port = 27779;
    std::string name;

    bool same(const SavedRoom& o) const { return code == o.code && host == o.host && port == o.port; }
    std::string line() const { return code + "@" + host + ":" + std::to_string(port) + " " + name; }
    static std::optional<SavedRoom> read(const std::string& line) {
        const std::size_t space = line.find(' ');
        const auto target = parse_join_target(line.substr(0, space), "", 27779);
        if (!target || target->room_code.empty()) return std::nullopt;
        const std::string name = space == std::string::npos ? std::string() : trim_copy(line.substr(space + 1));
        return SavedRoom{target->room_code, target->host, target->port, name.empty() ? target->room_code : name};
    }
};

class BrainMenu {
public:
    using StartFn = std::function<bool(const CoopConfig&)>;

    static constexpr float kPollSec = 0.1f;
    static constexpr float kRequestPollSec = 1.0f;
    static constexpr float kJoinAgainSec = 30.0f;
    static constexpr float kEchoSec = 40.0f; // a starter waits up to 15 seconds for Discord, then 20 for the game
    static constexpr float kJumpTimeoutSec = 10.0f;  // the jump takes about 5 seconds
    static constexpr float kLanGameSec = 6.0f;       // forget a LAN game this long after its last beacon
    static constexpr float kOnlineRefreshSec = 5.0f;
    static constexpr std::size_t kMaxTyped = 96;
    static constexpr float kPreviewSettleSec = 0.25f; // scrolling past a character doesn't load it
    static constexpr float kPreviewRetrySec = 0.5f;
    static constexpr float kFadeOutSec = 0.15f;
    static constexpr float kFadeInSec = 0.25f;
    static constexpr float kTurnDegPerSec = 40.0f;

    // Where the menu keeps the player's choices between launches. Empty keeps nothing. Call before
    // configure().
    void set_settings_file(std::string path) { settings_file_ = std::move(path); }
    // Where the last hosting setup is kept, for the launcher's Hosting tab too. Empty keeps none.
    void set_hosting_file(std::string path) { hosting_file_ = std::move(path); }
    // Shows in Options whether Discord is connected
    void set_discord(const DiscordPresence* discord) { discord_ = discord; }
    // Reads the clipboard for Join by Code. Tests pass their own.
    void set_clipboard_reader(std::function<std::string()> fn) { read_clipboard_ = std::move(fn); }
    // Where a second start leaves an invite for this game. Empty never looks.
    void set_join_request_file(std::string path) { join_request_file_ = std::move(path); }
    // The PsyNet server to use when brain-tumbler.ini and the launcher name none, as host:port
    void set_default_directory(std::string spec) { default_directory_ = std::move(spec); }
    // Called when quitting to the main menu leaves a session, before the network stops, so the game
    // modes can drop that session's rounds, votes and scores
    void set_on_leave_session(std::function<void()> fn) { on_leave_session_ = std::move(fn); }

    void configure(const CoopConfig& cfg, StartFn start) {
        enabled_ = is_menu_mode(cfg);
        cfg_ = cfg;
        start_ = std::move(start);
        // Play Online starts as the starter says (the old launcher's Online or LAN choice), once there's
        // a PsyNet server to play through. The menu's own saved choice wins after that.
        online_ = uses_relay(cfg) || (is_menu_mode(cfg) && cfg.play_online && !cfg.relay_host.empty());
        public_ = cfg.public_listing;
        if (enabled_) {
            // A dedicated server or always-on host starts from the launcher, never from the menu,
            // where the host is always a player. The launchers may still pass their saved flag.
            cfg_.dedicated_server = false;
            cfg_.dedicated_host = false;
            if (cfg_.relay_host.empty() && !default_directory_.empty()) {
                parse_menu_host_port(default_directory_, cfg_.relay_host, cfg_.relay_port, 27779);
            }
            launcher_relay_host_ = cfg_.relay_host;
            launcher_relay_port_ = cfg_.relay_port;
            load_choices();
            use_hosting_setup();
            // A braintumbler:// link or invite the game was started with: join it once the menu loads
            pending_join_.reset();
            bad_invite_ = false;
            if (!cfg.join_invite.empty()) {
                pending_join_ = parse_join_target(cfg.join_invite, cfg_.relay_host, cfg_.relay_port);
                bad_invite_ = !pending_join_;
            }
            cfg_.join_invite.clear();
            // One a second start left while this game was still loading
            if (std::string invite = take_join_request(join_request_file_); !invite.empty()) request_join(invite, true);
        }
    }

    // Joins a room from an invite that arrives while the game runs: a Join in Discord, or an invite
    // link opened during play. It leaves the current game first. A host with other players has to
    // press Join twice, because it closes their game too.
    //
    // One Join in Discord can arrive twice, straight from Discord and from a starter that Discord also
    // opened (`from_starter`), so the same invite from the other source is dropped once.
    void request_join(const std::string& invite, bool from_starter = false) {
        if (invite == "braintumbler://menu") return; // a starter asking whether a game is running
        if (invite == last_request_ && from_starter != last_from_starter_ && !echo_dropped_ && last_request_sec_ < kEchoSec) {
            echo_dropped_ = true;
            return;
        }
        echo_dropped_ = false;
        last_request_ = invite;
        last_from_starter_ = from_starter;
        last_request_sec_ = 0.0f;
        requested_ = invite;
    }

    // Modes from the host's mods, listed after the built-in ones
    void set_mod_modes(std::vector<GameModeInfo> modes) {
        modes_ = built_in_modes();
        modes_.insert(modes_.end(), modes.begin(), modes.end());
    }

    bool enabled() const { return enabled_; }
    // UI Scale in percent, for the HUD to draw with (src/ui/ui_scale.h)
    int ui_scale() const { return valid_ui_scale(cfg_.ui_scale); }

    // How an online room is shown in Join: "Name - Mode, World", then "(password)"
    static std::string room_details(const OnlineLobby& room) {
        // Friendly names where this version knows them, otherwise the room's own word for it, so a
        // mode or world from a newer version still shows and can be searched
        std::string mode = room.mode.rfind("mod_", 0) == 0 ? "Mod: " + room.mode.substr(4) : room.mode;
        if (!room.mode.empty()) {
            if (const auto m = GameModeManager::mode_from_name(room.mode)) {
                const auto i = static_cast<std::size_t>(*m);
                if (i < GameModeManager::builtin_modes().size()) mode = GameModeManager::builtin_modes()[i].name;
            }
        }
        std::string world = room.level;
        if (const auto* w = room.level.empty() ? nullptr : WorldRegistry::find_by_code(room.level)) world = w->display_name;
        std::string text = mode.empty() || world.empty() ? mode + world : mode + ", " + world;
        if (room.ping_ms > 0) text += (text.empty() ? "" : ", ") + std::to_string(room.ping_ms) + " ms";
        return text;
    }

    // The players in a room, FULL when there's no room left, or OTHER VERSION when it can't be joined
    static std::string room_badge(bool compatible, unsigned players, unsigned capacity) {
        if (!compatible) return "OTHER VERSION";
        if (capacity > 0 && players >= capacity) return "FULL";
        return std::to_string(players) + "/" + std::to_string(capacity) + " PLAYERS";
    }

    static std::string room_label(const OnlineLobby& room) {
        const std::string details = room_details(room);
        return room.name + (details.empty() ? "" : " - " + details) + (room.has_password ? "  (password)" : "");
    }
    bool is_open() const { return panel_ != Panel::None; }
    // Whether keys pressed now should be kept from the game. Our panels use Esc, Enter and the arrows,
    // and the game would act on the same keys behind them (Esc opens its own menu). Only while the
    // game window has focus, so the game's own menus keep working when they are in front.
    bool hides_game_keys() const { return focused_ && (is_open() || state_ == State::Connecting); }
    const std::string& character() const { return cfg_.character; }
    const CoopConfig& choices() const { return cfg_; }

    // Call after the overlay's own tick. While a panel is open it replaces what the overlay shows.
    void tick(const OverlayKeySnapshot& keys, float dt, CoopNetworkManager& net, EngineAdapter& adapter,
              ChatOverlayState& out_chat, QuickMenuOverlayState& out_menu) {
        if (!enabled_) return;
        hints_.update(keys);
        join_again_sec_ = std::max(0.0f, join_again_sec_ - dt);
        request_poll_sec_ += dt;
        if (request_poll_sec_ >= kRequestPollSec) {
            request_poll_sec_ = 0.0f;
            if (std::string invite = take_join_request(join_request_file_); !invite.empty()) request_join(invite, true);
        }
        last_request_sec_ += dt;
        if (requested_) handle_join_request(net, adapter);
        bool offline = net.role() == NetworkRole::Disconnected;
        const std::string level = adapter.is_lua_ready() ? adapter.get_current_level_code() : std::string();
        if (level != "STMU") {
            if (!offline && !level.empty()) was_in_world_ = true;
            close_panel();
            state_ = State::Idle;
            release_keys_ = false;
            shown_.reset(); // the level's own Raz comes back on the next visit
            fade_ = 1.0f;
            sent_fade_ = 100;
            turning_ = false;
            menu_players_.leave();
            crowd_.clear(adapter, false);
            // Keep the hold through a load that hasn't named its level yet
            if (offline) net.hold_world_entry(true);
            else if (!level.empty()) net.hold_world_entry(false);
            prev_ = keys;
            return;
        }

        // Back on the brain after playing: the player quit to the main menu, so leave the session here
        // instead of loading back into it. Join, Character and Host work again straight away.
        if (was_in_world_) {
            was_in_world_ = false;
            if (!offline) {
                if (on_leave_session_) on_leave_session_();
                net.leave_at_main_menu(adapter);
                offline = net.role() == NetworkRole::Disconnected;
                pending_join_.reset();
            }
        }

        if (!told_start_ && adapter.is_lua_ready()) {
            told_start_ = true;
            if (bad_invite_) adapter.show_hud_message("[multiplayer] Couldn't read the invite Brain Tumbler was opened with.");
            if (!setup_note_.empty()) adapter.show_hud_message("[multiplayer] " + setup_note_);
        }

        // Leaving a session puts Raz back on the brain, so show the player's character again
        if (offline && !was_offline_) shown_.reset();
        was_offline_ = offline;

        const bool password = offline && net.needs_password_prompt();
        if (offline) {
            net.hold_world_entry(true);
            state_ = State::Idle; // it failed or was left. The network manager says why.
        } else if (state_ == State::Idle) {
            close_panel();
            state_ = State::Connecting; // trying again with a password
        }

        if (pending_join_ && offline && (!password || replaces_password_) && state_ == State::Idle && !is_open() && adapter.is_lua_ready()) {
            const JoinTarget target = *pending_join_;
            pending_join_.reset();
            replaces_password_ = false;
            join(target, target.room_code.empty() ? target.host : target.room_code, adapter);
        }

        // Started with a hosting setup: open the room without a stop at the menu
        if (host_now_ && offline && !password && state_ == State::Idle && !is_open() && adapter.is_lua_ready()) {
            host_now_ = false;
            host(cfg_, adapter);
            if (state_ == State::Idle) { // it couldn't, so show why where it can be changed
                panel_ = host_panel_ = Panel::Host;
                read_stories();
                selected_ = 0;
            }
        }

        // While the host watches the opening movie or picks a save, wait here, where Esc still works
        if (state_ == State::Connecting && net.is_connected() && !net.waiting_for_host_level()) {
            if (joining_room_) {
                remember_room(*joining_room_);
                joining_room_.reset();
            }
            close_panel();
            adapter.execute_game_lua("if __psycoop_brain_menu_jump then __psycoop_brain_menu_jump() end");
            state_ = State::Jumping;
            jump_sec_ = 0.0f;
        }
        if (state_ == State::Jumping) {
            jump_sec_ += dt;
            if (adapter.read_script_number("__psycoop_menu_jump") == 2 || jump_sec_ >= kJumpTimeoutSec) {
                net.hold_world_entry(false); // the network manager now loads the level
                state_ = State::Entering;
            }
        }

        const bool ready = !release_keys_;
        if (release_keys_ && !any_action_key(keys)) release_keys_ = false;
        // The key that closes a panel is still down for a moment. Raz stays put until it's up, or the
        // game would take it as picking the door again.
        const bool hold_raz = is_open() || state_ == State::Connecting || password || !ready;
        poll_sec_ += dt;
        if (poll_sec_ >= kPollSec) {
            poll_sec_ = 0.0f;
            const bool leave_alone = state_ == State::Jumping || state_ == State::Entering;
            adapter.execute_game_lua("if __psycoop_brain_menu_tick then __psycoop_brain_menu_tick(" +
                                     std::string(leave_alone ? "-1" : (hold_raz ? "1" : "0")) + ") end");
            const int door = adapter.read_script_number("__psycoop_menu_door");
            if (door > 0) {
                adapter.execute_game_lua("__psycoop_menu_door = 0");
                if (offline && !password && !is_open()) open_door(door, adapter);
            }
        }

        if (state_ == State::Connecting) {
            if (ready && (pressed(keys.back(), prev_.back()) || keys.mouse.cancelled)) {
                net.stop();
                state_ = State::Idle;
                release_keys_ = true;
                adapter.play_sound_cue("MenuCancel");
            } else {
                out_menu = QuickMenuOverlayState{};
                out_menu.open = true;
                out_menu.show_row_numbers = false;
                out_menu.title = "JOINING";
                out_menu.subtitle = net.waiting_for_host_level() ? "Waiting for the host to start playing"
                                                                 : "Connecting to " + joining_;
                out_menu.footer_hint = "ESC CANCEL";
                out_menu.items = {"Please wait..."};
                out_menu.shortcuts = {""};
            }
        } else if (is_open()) {
            if (ready) handle_keys(keys, dt, adapter);
            if (panel_ == Panel::JoinOnline || panel_ == Panel::Rooms) update_online(dt);
            if (panel_ == Panel::Servers) update_servers();
            if (panel_ == Panel::JoinLocal) update_lan(dt);
            if (is_open()) draw(out_chat, out_menu);
        }
        update_menu_players(offline && level == "STMU", dt, adapter);
        out_chat.hint_line = hints_.text(std::move(out_chat.hint_line));
        out_menu.footer_hint = hints_.text(std::move(out_menu.footer_hint));
        update_preview(dt, adapter);
        prev_ = keys;
        focused_ = keys.focused;
    }

private:
    enum class State { Idle, Connecting, Jumping, Entering };
    enum class Panel { None, HostStart, Stories, HostMode, Host, Modes, Worlds, Rules, JoinOnline, JoinLocal, Rooms, Typing, Profile, Characters, Options, Servers, Help, HelpPage };
    // What the Typing panel is for
    enum class Field { Code, Name, RoomName, Password, Port, Server, Search, RoomCode };
    enum class Action {
        QuickCoop, PickStory, OpenStories, OpenModes, OpenAdvanced, StartQuick, StartHost, CycleMode, CycleWorld, PickMode, PickWorld, ToggleStory, CycleWho, EditRoomName,
        EditPassword, ToggleInvitePassword, OpenRules, StepRule, OpenCharacters, OpenOptions, ToggleCutsceneCharacter, ToggleOption, StepMenuPlayers, StepUiScale, EditPort, EditServer,
        OpenServers, PickServer, EditRoomCode, OpenRooms, JoinSaved,
        OpenHelp, OpenHelpPage, SwitchServerList, TypeCode, Search, CycleShow, CycleSort, JoinOnline,
        JoinLan, EditName, PickCharacter, Back
    };
    static constexpr int kFirstGameRow = 1; // both Join lists: right after Switch to Local or Online Games
    int game_rows() const { return static_cast<int>(panel_ == Panel::JoinOnline ? visible_online().size() : lan_games_.size()); }
    static constexpr const char* kShowLabels[] = {"All Games", "Has Room", "Has Room, No Password"};
    static constexpr const char* kSortLabels[] = {"Most Players", "Name", "Ping"};
    struct Row {
        std::string label;
        std::string badge;
        Action action = Action::Back;
        std::size_t index = 0;
    };
    struct LanGame {
        DiscoveredLobby lobby;
        float age_sec = 0.0f;
    };

    static bool pressed(bool now, bool before) { return now && !before; }
    static bool any_action_key(const OverlayKeySnapshot& k) {
        return k.pick() || k.back() || k.letters['e' - 'a'] || k.mouse.held || k.nav();
    }

    void open_door(int door, EngineAdapter& adapter) {
        // Doors count from New Game, left to right: 1 Join, 2 Player, 3 Host. Door 4 stays the game's
        // own Options.
        if (door > 3) return;
        host_panel_ = Panel::HostStart;
        panel_ = door == 1 ? Panel::JoinOnline : (door == 2 ? Panel::Profile : Panel::HostStart);
        selected_ = 0;
        error_.clear();
        release_keys_ = true;
        if (panel_ == Panel::JoinOnline) reset_online_list();
        if (panel_ == Panel::HostStart) read_stories();
        adapter.play_sound_cue("MenuPopup");
    }

    void close_panel() {
        lan_.close();
        panel_ = Panel::None;
    }

    // The built-in modes in the order lists show them
    static std::vector<GameModeInfo> built_in_modes() {
        std::vector<GameModeInfo> out;
        const auto& all = GameModeManager::builtin_modes();
        for (std::size_t row = 0; row < all.size(); ++row) out.push_back(all[GameModeManager::mode_at_row(row)]);
        return out;
    }
    // A mode's place in modes_, or modes_.size() for one this copy doesn't have
    std::size_t find_mode(const std::string& name) const {
        const auto mode = GameModeManager::mode_from_name(name);
        const auto& all = GameModeManager::builtin_modes();
        const std::string id = mode && static_cast<std::size_t>(*mode) < all.size() ? all[static_cast<std::size_t>(*mode)].id : name;
        std::size_t i = 0;
        while (i < modes_.size() && modes_[i].id != id) ++i;
        return i;
    }
    std::size_t mode_row() const {
        const std::size_t i = find_mode(cfg_.gamemode);
        return i < modes_.size() ? i : find_mode("coop");
    }
    const GameModeInfo& picked_mode() const { return modes_[mode_row()]; }
    static std::size_t world_index(const std::string& code) {
        const auto& worlds = WorldRegistry::builtins();
        for (std::size_t i = 0; i < worlds.size(); ++i) {
            if (worlds[i].code == code) return i;
        }
        return 0;
    }
    // Who can join a hosted room, one choice made of the online and public settings
    static constexpr const char* kWhoLabels[] = {"Anyone Online", "Friends I Invite", "My Network Only"};
    static constexpr const char* kWhoHelp[] = {
        "Your room is in the public list. Set a password to limit who can join.",
        "Online, but not in the public list. Friends join with your invite or room code.",
        "Local only. People on the same network find it in Join a Game, Local."};
    int who() const { return !online_ ? 2 : (public_ ? 0 : 1); }
    bool story_mode() const { return picked_mode().id == "coop"; }
    // Like the launchers: the story starts at camp unless all areas are unlocked, and Boss Rush picks its own
    bool picks_world() const {
        if (story_mode()) return cfg_.free_roam_override;
        return picked_mode().id != "boss_rush";
    }
    std::string room_name() const {
        return cfg_.server_name.empty() ? cfg_.player_name + "'s Lobby" : cfg_.server_name;
    }

    // The save slots. Read when a Host panel opens, not on every frame.
    void read_stories() { stories_ = CoopSaveStore::stories(CoopSaveStore::default_saves_dir()); }
    static std::string story_text(const CoopStory& story) {
        if (story.state == CoopStory::State::Empty) return "Empty";
        if (story.state == CoopStory::State::Unreadable) return "Can't Be Read";
        return WorldRegistry::friendly_name(story.last_level) + ", Rank " + std::to_string(story.psi_rank);
    }
    // The slot Advanced uses, with what's in it
    std::string save_slot_text() const {
        if (cfg_.coop_save_slot == "none") return "Don't Save";
        const bool latest = cfg_.coop_save_slot.empty();
        const std::string slot = latest ? CoopSaveStore::latest_slot(stories_) : cfg_.coop_save_slot;
        std::string text = CoopSaveStore::slot_name(slot);
        for (const CoopStory& story : stories_) {
            if (story.slot == slot) text += ", " + story_text(story);
        }
        if (slot.empty()) return "No Slot Is Free"; // none of them can be read
        return latest ? "Latest (" + text + ")" : text;
    }
    static const MenuRule& save_slot_rule() {
        static const MenuRule& rule = *std::find_if(menu_rules().begin(), menu_rules().end(), [](const MenuRule& r) {
            return r.text == &CoopConfig::coop_save_slot;
        });
        return rule;
    }

    std::vector<Row> rows() const {
        std::vector<Row> out;
        if (panel_ == Panel::HostStart) {
            out.push_back({"Play Co-op", "", Action::QuickCoop});
            out.push_back({"Other Game Modes", "", Action::OpenModes});
            out.push_back({"Advanced", "", Action::OpenAdvanced});
            if (!cfg_.relay_host.empty()) {
                out.push_back({std::string("Who Can Join: ") + kWhoLabels[who()], "< >", Action::CycleWho});
            }
            out.push_back({"Password", cfg_.lobby_password.empty() ? "NONE" : "SET", Action::EditPassword});
            out.push_back({"Help", "", Action::OpenHelp});
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Stories) {
            for (std::size_t i = 0; i < stories_.size(); ++i) {
                const CoopStory& story = stories_[i];
                std::string badge = story.state == CoopStory::State::Empty ? "NEW STORY"
                                                                           : upper_copy(CoopSaveStore::ago(story.saved_at, CoopSaveStore::now_epoch()));
                out.push_back({CoopSaveStore::slot_name(story.slot) + ": " + story_text(story), badge, Action::PickStory, i});
            }
            out.push_back({"Play Without Saving", "", Action::PickStory, stories_.size()});
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::HostMode) {
            out.push_back({"Start Hosting", "", Action::StartQuick});
            if (picks_world()) {
                out.push_back({"Start In: " + WorldRegistry::builtins()[world_index(cfg_.start_level)].display_name, "< >",
                               Action::CycleWorld});
            }
            const auto& all = menu_rules();
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (all[i].number == &CoopConfig::round_time_sec && rule_applies(all[i], picked_mode().id)) {
                    out.push_back({all[i].label, rule_shown(all[i], cfg_), Action::StepRule, i});
                }
            }
            if (!cfg_.relay_host.empty()) {
                out.push_back({std::string("Who Can Join: ") + kWhoLabels[who()], "< >", Action::CycleWho});
            }
            out.push_back({"Password", cfg_.lobby_password.empty() ? "NONE" : "SET", Action::EditPassword});
            out.push_back({"All Settings", "", Action::OpenAdvanced});
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Host) {
            const auto& mode = picked_mode();
            out.push_back({"Start Hosting", "", Action::StartHost});
            out.push_back({"Game Mode: " + mode.name, "< >", Action::CycleMode});
            if (picks_world()) {
                out.push_back({"Start In: " + WorldRegistry::builtins()[world_index(cfg_.start_level)].display_name, "< >",
                               Action::CycleWorld});
            }
            if (story_mode()) out.push_back({"Save Slot: " + save_slot_text(), "< >", Action::OpenStories});
            if (story_mode()) out.push_back({"Story Cutscenes", cfg_.keep_cutscenes ? "ON" : "OFF", Action::ToggleStory});
            out.push_back({"Rules", "", Action::OpenRules});
            if (!cfg_.relay_host.empty()) {
                out.push_back({std::string("Who Can Join: ") + kWhoLabels[who()], "< >", Action::CycleWho});
            }
            out.push_back({"Room Name: " + room_name(), "", Action::EditRoomName});
            out.push_back({"Password", cfg_.lobby_password.empty() ? "NONE" : "SET", Action::EditPassword});
            if (!cfg_.lobby_password.empty() && online_) {
                out.push_back({"Invites Include Password", cfg_.invite_password ? "ON" : "OFF", Action::ToggleInvitePassword});
            }
            if (online_) {
                out.push_back({"Room Code: " + (cfg_.room_code.empty() ? std::string("New Each Time") : cfg_.room_code), "",
                               Action::EditRoomCode});
            }
            out.push_back({"Help", "", Action::OpenHelp});
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Modes) {
            const std::size_t cur = mode_row();
            for (std::size_t i = 0; i < modes_.size(); ++i) {
                if (host_panel_ != Panel::Host && modes_[i].id == "coop") continue; // it has its own row
                const bool from_mod = modes_[i].id.rfind("mod_", 0) == 0;
                out.push_back({modes_[i].name, i == cur ? "PICKED" : from_mod ? "MOD" : "", Action::PickMode, i});
            }
        } else if (panel_ == Panel::Worlds) {
            const auto& worlds = WorldRegistry::builtins();
            const std::size_t cur = world_index(cfg_.start_level);
            for (std::size_t i = 0; i < worlds.size(); ++i) {
                out.push_back({worlds[i].display_name, i == cur ? "PICKED" : worlds[i].code, Action::PickWorld, i});
            }
        } else if (panel_ == Panel::Rules) {
            const std::string& mode = picked_mode().id;
            const auto& all = menu_rules();
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (&all[i] == &save_slot_rule()) continue; // it's in Advanced itself
                if (rule_applies(all[i], mode)) out.push_back({all[i].label, rule_shown(all[i], cfg_), Action::StepRule, i});
            }
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Options) {
            for (std::size_t i = 0; i < kOptionCount; ++i) {
                if (i == 2) out.push_back({"UI Scale", ui_scale_text(cfg_.ui_scale), Action::StepUiScale});
                out.push_back({kOptionLabels[i], option(i) ? "ON" : "OFF", Action::ToggleOption, i});
            }
            out.push_back({"Other Players in This Menu", kMenuPlayersLabels[show_menu_players_], Action::StepMenuPlayers});
            out.push_back({"Game Port: " + std::to_string(cfg_.port), "", Action::EditPort});
            out.push_back({"PsyNet Server: " + server_text(), "", Action::OpenServers});
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Help) {
            for (std::size_t i = 0; i < help_pages().size(); ++i) {
                out.push_back({help_pages()[i].title, "", Action::OpenHelpPage, i});
            }
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::HelpPage) {
            for (const auto& line : help_pages()[help_page_].lines) out.push_back({line.text, line.badge, Action::Back});
        } else if (panel_ == Panel::Servers) {
            out.push_back({"Type a Server", "", Action::EditServer});
            const std::vector<std::string> servers = server_choices();
            for (std::size_t i = 0; i < servers.size(); ++i) {
                out.push_back({(i == 0 ? "Usual Server: " : "") + servers[i] + (i == server_in_use() ? "  (in use)" : ""),
                               ping_badge(servers[i]), Action::PickServer, i});
            }
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Rooms) {
            const std::vector<SavedRoom> rooms = saved_rooms();
            for (std::size_t i = 0; i < rooms.size(); ++i) {
                out.push_back({(is_favorite(rooms[i]) ? "* " : "") + rooms[i].name +
                                   (rooms[i].name == rooms[i].code ? "" : "  (" + rooms[i].code + ")"),
                               saved_room_badge(rooms[i]), Action::JoinSaved, i});
            }
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::JoinOnline || panel_ == Panel::JoinLocal) {
            const bool online = panel_ == Panel::JoinOnline;
            out.push_back({online ? "Switch to Local Games" : "Switch to Online Games", "", Action::SwitchServerList});
            // The games come first, so joining one doesn't take a trip past everything else
            if (online) {
                for (const std::size_t i : visible_online()) {
                    const auto& room = online_games_.rooms[i];
                    out.push_back({(is_favorite(listed_room(room)) ? "* " : "") + room_label(room), room_badge(room.compatible(), room.players, room.capacity),
                                   Action::JoinOnline, i});
                }
            } else {
                for (std::size_t i = 0; i < lan_games_.size(); ++i) {
                    const auto& lobby = lan_games_[i].lobby;
                    const std::string name = lobby.server_name.empty() ? lobby.host_name + "'s Lobby" : lobby.server_name;
                    out.push_back({name + (lobby.has_password ? "  (password)" : ""),
                                   room_badge(lobby.version == kProtocolVersion, lobby.player_count, lobby.max_players), Action::JoinLan, i});
                }
            }
            out.push_back({"Join by Code", "", Action::TypeCode});
            if (online) {
                out.push_back({"Search: " + (online_search_.empty() ? std::string("Everything") : online_search_), "",
                               Action::Search});
                if (!favorites_.empty() || !recent_rooms_.empty()) out.push_back({"Favorite and Recent Rooms", "", Action::OpenRooms});
                out.push_back({std::string("Show: ") + kShowLabels[online_show_], "< >", Action::CycleShow});
                out.push_back({std::string("Sort: ") + kSortLabels[online_sort_], "< >", Action::CycleSort});
            }
            out.push_back({"Help", "", Action::OpenHelp});
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Profile) {
            const auto def = CharacterRegistry::find_by_short_name(cfg_.character);
            out.push_back({"Choose a Character", def ? def->display_name : std::string("Raz"), Action::OpenCharacters});
            out.push_back({"Your Name: " + cfg_.player_name, "", Action::EditName});
            out.push_back({"Options", "", Action::OpenOptions});
            out.push_back({"My Character in Cutscenes", cfg_.cutscene_character ? "ON" : "OFF", Action::ToggleCutsceneCharacter});
            out.push_back({"Help", "", Action::OpenHelp});
            out.push_back({"Back", "", Action::Back});
        } else if (panel_ == Panel::Characters) {
            const auto& all = CharacterRegistry::builtins();
            for (const std::size_t i : character_rows()) {
                out.push_back({all[i].display_name, all[i].short_name == cfg_.character ? "PICKED" : "",
                               Action::PickCharacter, i});
            }
        }
        return out;
    }

    void handle_keys(const OverlayKeySnapshot& keys, float dt, EngineAdapter& adapter) {
        // Enter and A confirm typed text. In lists, Space and a left click pick too.
        const bool list_pick = panel_ != Panel::Typing && (pressed(keys.space, prev_.space) || keys.mouse.clicked);
        ScreenKeyboard::Result pad_typed;
        const bool pad_types = panel_ == Panel::Typing && hints_.pad();
        if (pad_types) pad_typed = keyboard_.tick(keys.pad, prev_.pad, dt);
        const bool pad_pick = pad_types ? pad_typed.done : (keys.pad & ~prev_.pad & kPadA) != 0;
        const bool confirm = pressed(keys.enter, prev_.enter) || pad_pick || list_pick;
        const bool back = pressed(keys.back(), prev_.back()) || keys.mouse.cancelled;
        if (panel_ == Panel::Typing) {
            if (back) {
                if (field_ == Field::Code) code_text_ = typed_;
                panel_ = typing_back_;
                error_.clear();
                adapter.play_sound_cue("MenuCancel");
            } else if (confirm) {
                finish_typing(adapter);
            } else {
                if (pad_typed.erase && !typed_.empty()) typed_.pop_back();
                if (pad_typed.typed && typed_.size() < kMaxTyped) typed_.push_back(pad_typed.typed);
                if (pad_typed.erase || pad_typed.typed) error_.clear();
                type(keys, dt);
            }
            return;
        }

        const std::vector<Row> list = rows();
        const int total = static_cast<int>(list.size());
        selected_ = std::clamp(selected_, 0, total - 1);
        const bool up = repeat(keys.nav_up(), prev_.nav_up(), dt, up_sec_) || keys.mouse.scroll < 0;
        const bool down = repeat(keys.nav_down(), prev_.nav_down(), dt, down_sec_) || keys.mouse.scroll > 0;
        const bool left = pressed(keys.nav_left(), prev_.nav_left());
        const bool right = pressed(keys.nav_right(), prev_.nav_right());
        const bool favorite = pressed(keys.letters['f' - 'a'], prev_.letters['f' - 'a']) || (keys.pad & ~prev_.pad & kPadY) != 0;
        const Row& row = list[static_cast<std::size_t>(selected_)];
        const bool erase = pressed(keys.letters['x' - 'a'], prev_.letters['x' - 'a']) || (keys.pad & ~prev_.pad & kPadX) != 0;
        if ((back || (confirm && row.action == Action::Back)) && panel_ == Panel::Stories) {
            back_to_host(adapter, host_panel_ == Panel::Host ? Action::OpenStories : Action::QuickCoop);
        } else if (erase && row.action == Action::PickStory) {
            erase_story(row.index, adapter);
        } else if ((back || (confirm && row.action == Action::Back)) &&
            (panel_ == Panel::Rules || panel_ == Panel::Modes || panel_ == Panel::Worlds)) {
            const Action target = panel_ == Panel::Modes ? (host_panel_ == Panel::HostStart ? Action::OpenModes : Action::CycleMode)
                                : (panel_ == Panel::Worlds ? Action::CycleWorld : Action::OpenRules);
            back_to_host(adapter, target);
        } else if ((back || (confirm && row.action == Action::Back)) && panel_ == Panel::HostMode) {
            host_panel_ = Panel::HostStart;
            open_modes();
            adapter.play_sound_cue("MenuCancel");
        } else if ((back || (confirm && row.action == Action::Back)) && panel_ == Panel::Host) {
            host_panel_ = Panel::HostStart;
            back_to_host(adapter, Action::OpenAdvanced);
        } else if ((back || (confirm && row.action == Action::Back)) &&
                   (panel_ == Panel::Characters || panel_ == Panel::Options || panel_ == Panel::Help || panel_ == Panel::HelpPage ||
                    panel_ == Panel::Servers || panel_ == Panel::Rooms)) {
            back_from_sub_panel(adapter);
        } else if (back) {
            leave_panel(adapter);
        } else if (up || down) {
            selected_ = (selected_ + (down ? 1 : total - 1)) % total;
            erase_asked_ = false;
            error_.clear();
            adapter.play_sound_cue("MenuLetterToggle");
        } else if (favorite && row.action == Action::JoinOnline) {
            toggle_favorite(listed_room(online_games_.rooms[row.index]), adapter);
        } else if (favorite && row.action == Action::JoinSaved) {
            toggle_favorite(saved_rooms()[row.index], adapter);
        } else if (panel_ == Panel::Characters && (left || right)) {
            step_character_group(right ? 1 : -1);
            adapter.play_sound_cue("MenuLetterToggle");
        } else if (panel_ == Panel::Worlds && (left || right)) {
            selected_ = std::clamp(selected_ + (right ? 10 : -10), 0, total - 1);
            adapter.play_sound_cue("MenuLetterToggle");
        } else if (is_host_panel() && (left || right) && changes_with_arrows(row.action)) {
            change(row.action, right ? 1 : -1, adapter);
        } else if (panel_ == Panel::JoinOnline && (left || right) &&
                   (row.action == Action::CycleShow || row.action == Action::CycleSort)) {
            step_online_view(row.action, right ? 1 : -1, adapter);
        } else if (panel_ == Panel::JoinOnline && (left || right) && row.action == Action::JoinOnline) {
            selected_ = std::clamp(selected_ + (right ? 10 : -10), kFirstGameRow, kFirstGameRow + game_rows() - 1); // pages, stops at the last room
            adapter.play_sound_cue("MenuLetterToggle");
        } else if ((left || right) && row.action == Action::StepRule) {
            step(row.index, right ? 1 : -1, adapter);
        } else if (panel_ == Panel::Options && (left || right) && row.action == Action::StepUiScale) {
            step_ui_scale(right ? 1 : -1, adapter);
        } else if (panel_ == Panel::Options && (left || right) && row.action == Action::StepMenuPlayers) {
            step_menu_players(right ? 1 : -1, adapter);
        } else if (confirm) {
            run(row, adapter);
        }
    }

    static bool changes_with_arrows(Action a) {
        return a == Action::CycleMode || a == Action::CycleWorld || a == Action::OpenStories || a == Action::ToggleStory ||
               a == Action::CycleWho || a == Action::ToggleInvitePassword;
    }

    bool is_host_panel() const { return panel_ == Panel::HostStart || panel_ == Panel::HostMode || panel_ == Panel::Host; }

    void open_modes() {
        panel_ = Panel::Modes;
        selected_ = 0;
        const std::vector<Row> list = rows();
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (list[i].index == mode_row()) selected_ = static_cast<int>(i);
        }
        error_.clear();
    }

    static bool is_hangout_mode(const std::string& name) {
        return GameModeManager::mode_from_name(name) == GameMode::FreeRoam;
    }

    using WorldRules = std::array<bool, 3>;
    WorldRules world_rules() const {
        return {cfg_.enemies_attack, cfg_.attack_passive_animals, cfg_.peaceful_aggressive_animals};
    }
    void set_world_rules(const WorldRules& r) {
        cfg_.enemies_attack = r[0];
        cfg_.attack_passive_animals = r[1];
        cfg_.peaceful_aggressive_animals = r[2];
    }
    void make_peaceful() {
        if (!cfg_.enemies_attack_set) cfg_.enemies_attack = false;
        if (!cfg_.attack_passive_animals_set) cfg_.attack_passive_animals = false;
        if (!cfg_.peaceful_aggressive_animals_set) cfg_.peaceful_aggressive_animals = true;
    }

    void make_normal() {
        if (!cfg_.enemies_attack_set) cfg_.enemies_attack = true;
        if (!cfg_.attack_passive_animals_set) cfg_.attack_passive_animals = true;
        if (!cfg_.peaceful_aggressive_animals_set) cfg_.peaceful_aggressive_animals = false;
    }

    // Free-Roam Hangout is peaceful: no enemy or animal attacks. Leaving it puts back the rules from
    // before, unless the host changed them while in it. Stepping past it changes nothing.
    void apply_mode_defaults(const std::string& prev_mode, const std::string& next_mode) {
        const bool was_hangout = is_hangout_mode(prev_mode);
        const bool now_hangout = is_hangout_mode(next_mode);
        if (now_hangout && !was_hangout) {
            before_hangout_ = world_rules();
            make_peaceful();
            hangout_rules_ = world_rules();
        } else if (was_hangout && !now_hangout) {
            if (world_rules() == hangout_rules_) set_world_rules(before_hangout_);
        }
    }

    // Steps a Host setting forward or back
    void change(Action action, int step, EngineAdapter& adapter) {
        if (action == Action::CycleMode) {
            const std::size_t n = modes_.size();
            const std::string prev_mode = cfg_.gamemode;
            cfg_.gamemode = modes_[(mode_row() + n + static_cast<std::size_t>(step + static_cast<int>(n))) % n].id;
            apply_mode_defaults(prev_mode, cfg_.gamemode);
        } else if (action == Action::CycleWorld) {
            const auto& worlds = WorldRegistry::builtins();
            const std::size_t n = worlds.size();
            cfg_.start_level = worlds[(world_index(cfg_.start_level) + n + static_cast<std::size_t>(step + static_cast<int>(n))) % n].code;
        } else if (action == Action::OpenStories) {
            step_rule(save_slot_rule(), cfg_, step);
        } else if (action == Action::ToggleStory) {
            cfg_.keep_cutscenes = !cfg_.keep_cutscenes;
        } else if (action == Action::ToggleInvitePassword) {
            cfg_.invite_password = !cfg_.invite_password;
        } else if (action == Action::CycleWho) {
            const int next = (who() + step + 3) % 3;
            online_ = next != 2;
            if (online_) public_ = next == 0;
        }
        error_.clear();
        save_choices();
        adapter.play_sound_cue("MenuLetterToggle");
    }

    static constexpr const char* kMenuPlayersLabels[] = {"OFF", "HIDE ME", "ON"};
    void step_menu_players(int step, EngineAdapter& adapter) {
        show_menu_players_ = (show_menu_players_ + step + 3) % 3;
        save_choices();
        adapter.play_sound_cue("MenuLetterToggle");
    }
    void update_menu_players(bool here, float dt, EngineAdapter& adapter) {
        if (!here || show_menu_players_ == 0 || cfg_.relay_host.empty()) {
            menu_players_.leave();
            crowd_.clear(adapter);
            return;
        }
        if (!adapter.is_lua_ready()) return;
        menu_players_.tick(dt, cfg_.relay_host, cfg_.relay_port, cfg_.player_name,
                           show_menu_players_ == 2 ? write_menu_state(cfg_.character, adapter.read_local_player_state()) : std::string());
        crowd_.show(menu_players_.people(), dt, adapter);
    }

    static constexpr std::size_t kOptionCount = 5;
    static constexpr const char* kOptionLabels[kOptionCount] = {
        "Psychic Compass Radar", "Compact HUD", "Show My Game in Discord", "Discord Invites", "Keep My IP Private"};
    bool option(std::size_t i) const {
        switch (i) {
        case 0: return cfg_.show_radar;
        case 1: return cfg_.compact_hud;
        case 2: return cfg_.discord_presence;
        case 3: return cfg_.discord_invites;
        default: return relay_only_;
        }
    }
    void set_option(std::size_t i, bool on) {
        switch (i) {
        case 0: cfg_.show_radar = on; break;
        case 1: cfg_.compact_hud = on; break;
        case 2: cfg_.discord_presence = on; break;
        case 3: cfg_.discord_invites = on; break;
        default:
            relay_only_ = on;
            set_relay_only(on);
            break;
        }
    }
    std::string server_text() const {
        if (!psynet_server_.empty()) return psynet_server_;
        return cfg_.relay_host + ":" + std::to_string(cfg_.relay_port) + " (default)";
    }
    // The player's own PsyNet server, or the launcher's or the built-in one when they have none
    void apply_psynet_server() {
        cfg_.relay_host = launcher_relay_host_;
        cfg_.relay_port = launcher_relay_port_;
        if (!psynet_server_.empty()) parse_menu_host_port(psynet_server_, cfg_.relay_host, cfg_.relay_port, 27779);
        online_ = online_ && !cfg_.relay_host.empty();
    }

    void back_from_sub_panel(EngineAdapter& adapter) {
        const Panel from = panel_;
        if (from == Panel::HelpPage) {
            panel_ = Panel::Help;
            selected_ = static_cast<int>(help_page_);
        } else if (from == Panel::Help) {
            panel_ = help_back_;
            select_row(Action::OpenHelp);
        } else if (from == Panel::Servers) {
            panel_ = Panel::Options;
            select_row(Action::OpenServers);
        } else if (from == Panel::Rooms) {
            panel_ = Panel::JoinOnline;
            select_row(favorites_.empty() && recent_rooms_.empty() ? Action::TypeCode : Action::OpenRooms);
        } else {
            panel_ = Panel::Profile;
            select_row(from == Panel::Characters ? Action::OpenCharacters : Action::OpenOptions);
        }
        error_.clear();
        adapter.play_sound_cue("MenuCancel");
    }

    // Moves UI Scale one choice. Enter goes up and wraps from the biggest back to the smallest.
    void step_ui_scale(int by, EngineAdapter& adapter) {
        const int n = static_cast<int>(kUiScaleChoiceCount);
        int at = 0;
        for (int i = 0; i < n; ++i) {
            if (kUiScaleChoices[i] == valid_ui_scale(cfg_.ui_scale)) at = i;
        }
        cfg_.ui_scale = kUiScaleChoices[((at + by) % n + n) % n];
        save_choices();
        adapter.play_sound_cue("MenuLetterToggle");
    }

    void step(std::size_t rule, int by, EngineAdapter& adapter) {
        step_rule(menu_rules()[rule], cfg_, by);
        save_choices();
        adapter.play_sound_cue("MenuLetterToggle");
    }

    void back_to_host(EngineAdapter& adapter, Action target = Action::OpenRules, const char* cue = "MenuCancel") {
        panel_ = host_panel_;
        select_row(target);
        error_.clear();
        adapter.play_sound_cue(cue);
    }

    // Puts the cursor on the first row that does this
    void select_row(Action target) {
        const std::vector<Row> list = rows();
        const auto it = std::find_if(list.begin(), list.end(), [&](const Row& r) { return r.action == target; });
        selected_ = it == list.end() ? 0 : static_cast<int>(it - list.begin());
    }

    // Moves a line to the front of a list, newest first
    static void remember(std::vector<std::string>& list, const std::string& line, std::size_t max) {
        list.erase(std::remove(list.begin(), list.end(), line), list.end());
        list.insert(list.begin(), line);
        if (list.size() > max) list.resize(max);
    }
    static void remember(std::vector<SavedRoom>& list, const SavedRoom& room, std::size_t max) {
        list.erase(std::remove_if(list.begin(), list.end(), [&](const SavedRoom& r) { return r.same(room); }), list.end());
        list.insert(list.begin(), room);
        if (list.size() > max) list.resize(max);
    }

    // Choose a Character: the last few picks, then everyone by group, as positions in builtins()
    std::vector<std::size_t> character_rows() const {
        std::vector<std::size_t> out;
        const auto& all = CharacterRegistry::builtins();
        for (const std::string& name : recent_characters_) {
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (all[i].short_name == name) out.push_back(i);
            }
        }
        const auto& groups = CharacterRegistry::by_group();
        out.insert(out.end(), groups.begin(), groups.end());
        return out;
    }
    std::size_t recent_character_rows() const { return character_rows().size() - CharacterRegistry::builtins().size(); }
    // The title above each row that starts a group. Empty for the others.
    std::vector<std::string> character_titles() const {
        const std::vector<std::size_t> list = character_rows();
        const std::size_t recent = recent_character_rows();
        std::vector<std::string> out(list.size());
        if (recent > 0) out[0] = "RECENT";
        for (std::size_t i = recent; i < list.size(); ++i) {
            const auto group = CharacterRegistry::group_of(CharacterRegistry::builtins()[list[i]].id);
            if (i == recent || group != CharacterRegistry::group_of(CharacterRegistry::builtins()[list[i - 1]].id)) {
                out[i] = CharacterRegistry::group_name(group);
            }
        }
        return out;
    }
    // Right goes to the next group, Left to the start of this one and then the one before
    void step_character_group(int by) {
        const std::vector<std::string> titles = character_titles();
        const int n = static_cast<int>(titles.size());
        for (int i = selected_ + by; i >= 0 && i < n; i += by) {
            if (titles[static_cast<std::size_t>(i)].empty()) continue;
            selected_ = i;
            return;
        }
    }

    // Rooms
    SavedRoom listed_room(const OnlineLobby& room) const {
        return SavedRoom{room.room_code, cfg_.relay_host, cfg_.relay_port, clean_menu_text(room.name, 48)};
    }
    bool is_favorite(const SavedRoom& room) const {
        return std::any_of(favorites_.begin(), favorites_.end(), [&](const SavedRoom& r) { return r.same(room); });
    }
    std::vector<SavedRoom> saved_rooms() const {
        std::vector<SavedRoom> out = favorites_;
        for (const SavedRoom& room : recent_rooms_) {
            if (!is_favorite(room)) out.push_back(room);
        }
        return out;
    }
    std::string saved_room_badge(const SavedRoom& room) const {
        if (room.host != cfg_.relay_host || room.port != cfg_.relay_port) return "OTHER SERVER";
        for (const auto& r : online_games_.rooms) {
            if (r.room_code == room.code) return room_badge(r.compatible(), r.players, r.capacity);
        }
        return online_loaded_ && online_games_.reachable ? "NOT LISTED" : "";
    }
    void toggle_favorite(const SavedRoom& room, EngineAdapter& adapter) {
        const bool had = is_favorite(room);
        // Adding or removing one can move the room
        if (had) {
            favorites_.erase(std::remove_if(favorites_.begin(), favorites_.end(), [&](const SavedRoom& r) { return r.same(room); }),
                             favorites_.end());
            if (panel_ == Panel::Rooms) remember(recent_rooms_, room, kMaxRecentRooms); // still there to undo
        } else {
            remember(favorites_, room, kMaxFavoriteRooms);
        }
        const std::vector<Row> list = rows();
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (list[i].action == Action::JoinOnline && online_games_.rooms[list[i].index].room_code == room.code) selected_ = static_cast<int>(i);
            if (list[i].action == Action::JoinSaved && saved_rooms()[list[i].index].same(room)) selected_ = static_cast<int>(i);
        }
        save_choices();
        adapter.play_sound_cue(had ? "MenuCancel" : "MenuSelect");
    }

    // Joining by code only knows the code, so a name from before is kept
    void remember_room(SavedRoom room) {
        for (const SavedRoom& known : saved_rooms()) {
            if (known.same(room) && room.name == room.code) room.name = known.name;
        }
        for (SavedRoom& known : favorites_) {
            if (known.same(room)) known.name = room.name;
        }
        remember(recent_rooms_, room, kMaxRecentRooms);
        save_choices();
    }

    // PsyNet servers: the usual one, then the player's own
    std::vector<std::string> server_choices() const {
        std::vector<std::string> out{launcher_relay_host_.empty() ? "none" : launcher_relay_host_ + ":" + std::to_string(launcher_relay_port_)};
        if (!psynet_server_.empty() &&
            std::find(recent_servers_.begin(), recent_servers_.end(), psynet_server_) == recent_servers_.end()) {
            out.push_back(psynet_server_);
        }
        out.insert(out.end(), recent_servers_.begin(), recent_servers_.end());
        return out;
    }
    std::size_t server_in_use() const {
        if (psynet_server_.empty()) return 0;
        const std::vector<std::string> all = server_choices();
        return static_cast<std::size_t>(std::find(all.begin() + 1, all.end(), psynet_server_) - all.begin());
    }
    std::string ping_badge(const std::string& server) const {
        const auto it = server_pings_.find(server);
        if (it == server_pings_.end()) return "...";
        return it->second == 0 ? "NO ANSWER" : std::to_string(it->second) + " MS";
    }
    // Asks each server in the list once, one at a time
    void update_servers() {
        if (server_query_.valid()) {
            if (server_query_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            const OnlineLobbyList answer = server_query_.get();
            server_pings_[server_asked_] = answer.reachable ? answer.ping_ms : 0;
        }
        for (const std::string& server : server_choices()) {
            if (server_pings_.count(server) != 0) continue;
            std::string host;
            std::uint16_t port = 27779;
            server_asked_ = server;
            if (parse_menu_host_port(server, host, port, 27779) && server != "none") {
                try {
                    server_query_ = std::async(std::launch::async, query_online_lobbies, host, port);
                    return;
                } catch (const std::system_error&) {
                }
            }
            server_pings_[server] = 0;
        }
    }
    void use_server(const std::string& server) {
        psynet_server_ = server;
        if (!server.empty()) remember(recent_servers_, server, kMaxRecentServers);
        apply_psynet_server();
        online_games_ = {}; // another server's rooms
        online_loaded_ = false;
    }

    void run(const Row& row, EngineAdapter& adapter) {
        switch (row.action) {
        case Action::StartHost:
            host(cfg_, adapter);
            return;
        case Action::QuickCoop:
        case Action::OpenStories:
            open_stories();
            break;
        case Action::PickStory:
            pick_story(row.index, adapter);
            return;
        case Action::StartQuick:
            host(quick_setup(picked_mode().id), adapter);
            return;
        case Action::OpenAdvanced:
            panel_ = host_panel_ = Panel::Host;
            read_stories();
            selected_ = 0;
            error_.clear();
            break;
        case Action::OpenModes:
        case Action::CycleMode:
            open_modes();
            break;
        case Action::CycleWorld:
            panel_ = Panel::Worlds;
            selected_ = static_cast<int>(world_index(cfg_.start_level));
            error_.clear();
            break;
        case Action::PickMode: {
            const std::string prev_mode = cfg_.gamemode;
            cfg_.gamemode = modes_[row.index].id;
            apply_mode_defaults(prev_mode, cfg_.gamemode);
            save_choices();
            if (host_panel_ != Panel::Host) host_panel_ = Panel::HostMode;
            back_to_host(adapter, host_panel_ == Panel::Host ? Action::CycleMode : Action::StartQuick, "MenuSelect");
            return;
        }
        case Action::PickWorld:
            cfg_.start_level = WorldRegistry::builtins()[row.index].code;
            save_choices();
            back_to_host(adapter, Action::CycleWorld, "MenuSelect");
            return;
        case Action::ToggleStory:
        case Action::CycleWho:
        case Action::ToggleInvitePassword:
            change(row.action, 1, adapter);
            return;
        case Action::OpenRules:
            panel_ = Panel::Rules;
            selected_ = 0;
            error_.clear();
            break;
        case Action::StepRule:
            step(row.index, 1, adapter);
            return;
        case Action::OpenCharacters: {
            panel_ = Panel::Characters;
            const std::vector<std::size_t> list = character_rows();
            selected_ = 0;
            for (std::size_t i = list.size(); i-- > 0;) {
                if (CharacterRegistry::builtins()[list[i]].short_name == cfg_.character) selected_ = static_cast<int>(i);
            }
            turn_deg_ = 0.0f;
            preview_wait_sec_ = 0.0f;
            error_.clear();
            break;
        }
        case Action::ToggleCutsceneCharacter:
            cfg_.cutscene_character = !cfg_.cutscene_character;
            save_choices();
            break;
        case Action::OpenOptions:
            panel_ = Panel::Options;
            selected_ = 0;
            error_.clear();
            break;
        case Action::OpenHelp:
            help_back_ = panel_;
            panel_ = Panel::Help;
            selected_ = 0;
            error_.clear();
            break;
        case Action::OpenHelpPage:
            panel_ = Panel::HelpPage;
            help_page_ = row.index;
            selected_ = 0;
            break;
        case Action::ToggleOption:
            set_option(row.index, !option(row.index));
            save_choices();
            break;
        case Action::StepMenuPlayers:
            step_menu_players(1, adapter);
            break;
        case Action::StepUiScale:
            step_ui_scale(1, adapter);
            break;
        case Action::EditPort:
            start_typing(Field::Port, std::to_string(cfg_.port));
            break;
        case Action::EditServer:
            start_typing(Field::Server, psynet_server_);
            break;
        case Action::OpenServers:
            panel_ = Panel::Servers;
            selected_ = 1 + static_cast<int>(server_in_use());
            server_pings_.clear();
            error_.clear();
            break;
        case Action::PickServer:
            use_server(row.index == 0 ? std::string() : server_choices()[row.index]);
            save_choices();
            panel_ = Panel::Options;
            select_row(Action::OpenServers);
            break;
        case Action::EditRoomCode:
            start_typing(Field::RoomCode, cfg_.room_code);
            break;
        case Action::OpenRooms:
            panel_ = Panel::Rooms;
            selected_ = 0;
            error_.clear();
            break;
        case Action::JoinSaved: {
            const SavedRoom room = saved_rooms()[row.index];
            join({room.host, room.port, room.code, "", ""}, room.name, adapter);
            return;
        }
        case Action::EditRoomName:
            start_typing(Field::RoomName, cfg_.server_name);
            break;
        case Action::EditPassword:
            start_typing(Field::Password, cfg_.lobby_password);
            break;
        case Action::EditName:
            start_typing(Field::Name, cfg_.player_name);
            break;
        case Action::JoinOnline: {
            const auto& room = online_games_.rooms[row.index];
            if (!room.compatible()) {
                error_ = version_mismatch(kProtocolVersion, room.version);
                adapter.play_sound_cue("AlertDefault");
                return;
            }
            join({cfg_.relay_host, cfg_.relay_port, room.room_code, "", ""}, room.name, adapter);
            return;
        }
        case Action::JoinLan: {
            if (lan_games_[row.index].lobby.version != kProtocolVersion) {
                error_ = version_mismatch(kProtocolVersion, lan_games_[row.index].lobby.version);
                adapter.play_sound_cue("AlertDefault");
                return;
            }
            JoinTarget target;
            target.host = lan_games_[row.index].lobby.host_ip;
            target.port = lan_games_[row.index].lobby.game_port;
            join(target, row.label, adapter);
            return;
        }
        case Action::PickCharacter:
            cfg_.character = CharacterRegistry::builtins()[row.index].short_name;
            remember(recent_characters_, cfg_.character, kMaxRecentCharacters);
            save_choices();
            panel_ = Panel::Profile;
            selected_ = 0;
            error_.clear();
            adapter.play_sound_cue("MenuSelect");
            return;
        case Action::Back:
            leave_panel(adapter);
            return;
        case Action::SwitchServerList:
            if (panel_ == Panel::JoinOnline) {
                panel_ = Panel::JoinLocal;
                lan_games_.clear();
                lan_listening_ = lan_.open_listener();
            } else {
                panel_ = Panel::JoinOnline;
                lan_.close();
                reset_online_list();
            }
            error_.clear();
            break;
        case Action::TypeCode:
            if (const std::string copied = copied_invite(); !copied.empty()) code_text_ = copied;
            start_typing(Field::Code, code_text_);
            break;
        case Action::Search:
            start_typing(Field::Search, online_search_);
            break;
        case Action::CycleShow:
        case Action::CycleSort:
            step_online_view(row.action, 1, adapter);
            return;
        }
        adapter.play_sound_cue("MenuLetterToggle");
    }

    // An invite on the clipboard, so a friend's message doesn't have to be typed. Only something that is
    // clearly an invite, never other text.
    std::string copied_invite() const {
        std::string text = trim_copy(read_clipboard_ ? read_clipboard_() : std::string());
        if (text.empty() || text.size() > 400) return {}; // the same limit as the starters
        const bool invite = text.find("braintumbler://") != std::string::npos || text.find('@') != std::string::npos ||
                            text.rfind("PSY-", 0) == 0;
        const auto target = invite ? parse_join_target(text, cfg_.relay_host, cfg_.relay_port) : std::nullopt;
        if (!target || (text.find('@') != std::string::npos && text.find(':') == std::string::npos)) return {}; // an email address
        const std::size_t link = text.find("braintumbler://");
        return link == std::string::npos ? text : text.substr(link);
    }

    void start_typing(Field field, const std::string& text) {
        typing_back_ = panel_;
        field_ = field;
        typed_ = text;
        panel_ = Panel::Typing;
        keyboard_.reset();
        error_.clear();
    }

    void finish_typing(EngineAdapter& adapter) {
        if (field_ == Field::Code) {
            code_text_ = typed_;
            if (const auto target = parse_join_target(typed_, cfg_.relay_host, cfg_.relay_port)) {
                join(*target, target->room_code.empty() ? target->host : target->room_code, adapter);
            } else {
                error_ = "That isn't a room code, invite or address.";
                adapter.play_sound_cue("AlertDefault");
            }
            return;
        }
        if (field_ == Field::Name) {
            const std::string name = clean_menu_text(typed_, 32);
            if (name.empty()) {
                error_ = "Your name can't be empty.";
                adapter.play_sound_cue("AlertDefault");
                return;
            }
            cfg_.player_name = name;
        } else if (field_ == Field::Port) {
            const auto port = parse_menu_port(trim_copy(typed_));
            if (!port || *port < 1024) {
                error_ = "Use a port from 1024 to 65535.";
                adapter.play_sound_cue("AlertDefault");
                return;
            }
            cfg_.port = *port;
        } else if (field_ == Field::Server) {
            const std::string text = clean_menu_text(typed_, 80);
            std::string host;
            std::uint16_t port = 27779;
            if (!text.empty() && !parse_menu_host_port(text, host, port, 27779)) {
                error_ = "Use a name or address, with an optional port, such as psynet.example.com:27779.";
                adapter.play_sound_cue("AlertDefault");
                return;
            }
            const bool usual = !text.empty() && host == launcher_relay_host_ && port == launcher_relay_port_;
            use_server(usual ? std::string() : text);
        } else if (field_ == Field::RoomName) {
            cfg_.server_name = clean_menu_text(typed_, 48);
        } else if (field_ == Field::RoomCode) {
            const auto code = clean_room_code(typed_);
            if (!trim_copy(typed_).empty() && !code) {
                error_ = "Use 4 to 32 letters, digits and dashes, with at least one letter.";
                adapter.play_sound_cue("AlertDefault");
                return;
            }
            cfg_.room_code = code.value_or("");
        } else if (field_ == Field::Search) {
            online_search_ = clean_menu_text(typed_, 32);
        } else {
            cfg_.lobby_password = typed_.substr(0, 64); // not saved to disk
        }
        save_choices();
        panel_ = typing_back_;
        if (field_ == Field::Search) select_row(Action::Search);
        if (field_ == Field::Server) selected_ = 1 + static_cast<int>(server_in_use());
        error_.clear();
        adapter.play_sound_cue("MenuLetterToggle");
    }

    void leave_panel(EngineAdapter& adapter) {
        close_panel();
        release_keys_ = true;
        adapter.play_sound_cue("MenuCancel");
    }

    // The simple ways to host use the normal rules and keep what's set in Advanced for later. The room,
    // the save slot, the round length and how rounds start are still the host's own.
    CoopConfig quick_setup(const std::string& mode_id) const {
        CoopConfig cfg = cfg_;
        cfg.gamemode = mode_id;
        reset_rules(cfg, mode_id);
        if (mode_id == "coop") cfg.keep_cutscenes = true;
        cfg.coop_save_slot = cfg_.coop_save_slot;
        cfg.round_time_sec = cfg_.round_time_sec;
        cfg.auto_start_players = cfg_.auto_start_players;
        cfg.round_break_sec = cfg_.round_break_sec;
        cfg.host_migration = cfg_.host_migration;
        cfg.rules_popup = cfg_.rules_popup;
        return cfg;
    }

    void open_stories() {
        read_stories();
        panel_ = Panel::Stories;
        const std::string slot = host_panel_ == Panel::Host && !cfg_.coop_save_slot.empty()
                                     ? cfg_.coop_save_slot
                                     : CoopSaveStore::latest_slot(stories_);
        selected_ = slot == "none" ? static_cast<int>(stories_.size()) : 0;
        for (std::size_t i = 0; i < stories_.size(); ++i) {
            if (stories_[i].slot == slot) selected_ = static_cast<int>(i);
        }
        erase_asked_ = false;
        error_.clear();
    }

    // From Play Co-op this starts the game. From Advanced it only sets the slot. The one after the slots is no slot.
    void pick_story(std::size_t i, EngineAdapter& adapter) {
        if (i < stories_.size() && stories_[i].state == CoopStory::State::Unreadable) {
            error_ = "This version can't read that story. Pick another slot, or press X to erase it.";
            adapter.play_sound_cue("AlertDefault");
            return;
        }
        const std::string slot = i < stories_.size() ? stories_[i].slot : "none";
        if (host_panel_ == Panel::Host) {
            cfg_.coop_save_slot = slot;
            save_choices();
            back_to_host(adapter, Action::OpenStories, "MenuSelect");
            return;
        }
        CoopConfig cfg = quick_setup("coop");
        cfg.coop_save_slot = slot;
        host(cfg, adapter);
    }

    // Asks once first
    void erase_story(std::size_t i, EngineAdapter& adapter) {
        if (i >= stories_.size() || stories_[i].state == CoopStory::State::Empty) return;
        const std::string name = CoopSaveStore::slot_name(stories_[i].slot);
        if (!erase_asked_) {
            erase_asked_ = true;
            error_ = "Erase the story in " + name + "? Press X again to erase it.";
            adapter.play_sound_cue("AlertDefault");
            return;
        }
        erase_asked_ = false;
        const bool erased = CoopSaveStore::erase(CoopSaveStore::default_saves_dir(), stories_[i].slot);
        read_stories();
        error_ = erased ? name + " is empty now." : "Couldn't erase " + name + ".";
        adapter.play_sound_cue(erased ? "MenuCancel" : "AlertDefault");
    }

    std::string story_help() const {
        const std::vector<Row> list = rows();
        const Row& row = list[static_cast<std::size_t>(std::clamp(selected_, 0, static_cast<int>(list.size()) - 1))];
        if (row.action != Action::PickStory) return "Where the story is saved, on this computer.";
        if (row.index >= stories_.size()) return "A new story that isn't kept. You can still save it from the quick menu.";
        const CoopStory& story = stories_[row.index];
        if (story.state == CoopStory::State::Empty) return "Starts a new story here. It saves by itself as you play.";
        if (story.state == CoopStory::State::Unreadable) return "This version of Brain Tumbler can't read the story in this slot.";
        return "Continues this story, from the start of " + WorldRegistry::friendly_name(story.last_level) + ".";
    }

    void host(CoopConfig cfg, EngineAdapter& adapter) {
        cfg.mode = "host";
        // As in the launchers: Boss Rush starts at its first boss, and the story where the game does unless every area is open
        if (GameModeManager::mode_from_name(cfg.gamemode) == GameMode::BossRush) cfg.start_level = "LLLL";
        else if (GameModeManager::mode_from_name(cfg.gamemode) == GameMode::Coop && !cfg.free_roam_override) cfg.start_level = kStoryStartLevel;
        cfg.skip_intro = true; // the doors replace New Game, so hosting has to load the level itself
        cfg.public_listing = online_ && public_;
        if (!online_) {
            cfg.room_code.clear();
        } else if (cfg.room_code.empty()) {
            cfg.room_code = random_room_code();
        }
        begin(cfg, room_name(),
              "Couldn't host. Is another game already using UDP port " + std::to_string(cfg.port) + "?", adapter);
    }

    void join(const JoinTarget& target, const std::string& shown, EngineAdapter& adapter) {
        // The host's rules apply, so start from the defaults and keep only what belongs to the player
        CoopConfig cfg;
        cfg.mode = "client";
        cfg.player_name = cfg_.player_name;
        cfg.character = cfg_.character;
        cfg.show_radar = cfg_.show_radar;
        cfg.compact_hud = cfg_.compact_hud;
        cfg.cutscene_character = cfg_.cutscene_character;
        cfg.discord_presence = cfg_.discord_presence;
        cfg.discord_invites = cfg_.discord_invites;
        cfg.discord_app_id = cfg_.discord_app_id;
        cfg.start_level.clear();
        cfg.host_ip = target.host;
        cfg.lobby_password = target.password;
        cfg.port = target.port;
        if (!target.room_code.empty()) {
            cfg.relay_host = target.host;
            cfg.relay_port = target.port;
            cfg.room_code = target.room_code;
            cfg.host_fingerprint = target.fingerprint;
        }
        begin(cfg, shown, "Couldn't find " + target.host + ".", adapter);
    }

    void handle_join_request(CoopNetworkManager& net, EngineAdapter& adapter) {
        const std::string level = adapter.is_lua_ready() ? adapter.get_current_level_code() : std::string();
        // Wait for a level that's loading, or the jump into one, to finish
        if (level.empty() || (level == "STMU" && (state_ == State::Jumping || state_ == State::Entering))) return;
        const auto target = parse_join_target(*requested_, cfg_.relay_host, cfg_.relay_port);
        requested_.reset();
        if (!target) {
            adapter.show_hud_message("[multiplayer] Couldn't read that invite.");
            return;
        }
        const bool offline = net.role() == NetworkRole::Disconnected;
        if (!offline && !target->room_code.empty() && target->room_code == session_room_ && target->host == session_host_) {
            adapter.show_hud_message(net.role() == NetworkRole::Host ? "[multiplayer] That invite is for your own room."
                                                                     : "[multiplayer] You're already in that room.");
            return;
        }
        if (net.role() == NetworkRole::Host) {
            int players = 0;
            for (std::size_t i = 0; i < kMaxPlayers; ++i) players += net.is_mode_player(i) ? 1 : 0;
            const std::string room = target->host + "/" + target->room_code;
            if (players > 1 && (join_again_sec_ <= 0.0f || join_again_room_ != room)) {
                join_again_sec_ = kJoinAgainSec;
                join_again_room_ = room;
                adapter.show_hud_message("[multiplayer] Joining closes your game for everyone in it. Press Join again to do it.");
                return;
            }
        }
        join_again_sec_ = 0.0f;
        close_panel();
        error_.clear();
        state_ = State::Idle;
        if (!offline && on_leave_session_) on_leave_session_();
        if (level == "STMU") {
            if (!offline && was_in_world_) net.leave_at_main_menu(adapter);
            else if (!offline) net.stop();
            was_in_world_ = false;
        } else {
            if (offline) adapter.warp_to_level("STMU");
            else net.leave_multiplayer(adapter); // loads the main menu
            adapter.show_hud_message("[multiplayer] Going to the main menu to join your friend's room.");
        }
        pending_join_ = target; // joined from the brain
        replaces_password_ = true;
    }

    void begin(const CoopConfig& cfg, const std::string& shown, const std::string& failure, EngineAdapter& adapter) {
        joining_ = shown.size() > 40 ? shown.substr(0, 40) + "..." : shown;
        if (start_ && start_(cfg)) {
            close_panel();
            error_.clear();
            session_host_ = uses_relay(cfg) ? cfg.relay_host : std::string();
            session_room_ = uses_relay(cfg) ? cfg.room_code : std::string();
            joining_room_.reset();
            if (!session_room_.empty() && cfg.mode == "client") {
                joining_room_ = SavedRoom{session_room_, cfg.relay_host, cfg.relay_port, clean_menu_text(shown, 48)};
            }
            state_ = State::Connecting;
            adapter.play_sound_cue("MenuPopup");
        } else {
            error_ = failure;
            adapter.play_sound_cue("AlertDefault");
        }
    }

    // The character standing on the brain: the one being looked at in Choose a Character, otherwise
    // the player's own (including when jumping through a door into a session).
    CharacterId wanted_character() const {
        const auto& all = CharacterRegistry::builtins();
        if (panel_ == Panel::Characters && selected_ >= 0) {
            const std::vector<std::size_t> list = character_rows();
            const auto i = static_cast<std::size_t>(selected_);
            if (i < list.size()) return all[list[i]].id;
        }
        const auto def = CharacterRegistry::find_by_short_name(cfg_.character);
        return def ? def->id : CharacterId::Raz;
    }

    // The character's own line and its first emote, once, when it comes up in Choose a Character
    static void introduce(CharacterId id, EngineAdapter& adapter) {
        const auto& def = CharacterRegistry::find_by_id(id);
        adapter.execute_game_lua("if __psycoop_preload_voice_banks then __psycoop_preload_voice_banks('bbvoice', 1) end");
        adapter.play_random_sound_cue(def.joined_spawn_cues());
        const std::string anim = CharacterRegistry::select_emote_anim(def, 0);
        if (anim.empty() || anim.find_first_of("'\\") != std::string::npos) return;
        adapter.execute_game_lua("if __psycoop_local_emote_fx then __psycoop_local_emote_fx('" + anim + "') end");
    }

    void update_preview(float dt, EngineAdapter& adapter) {
        const CharacterId want = wanted_character();
        if (want != preview_target_) {
            preview_target_ = want;
            // Wait for scrolling to stop in the list. Anywhere else, show it at once.
            preview_wait_sec_ = panel_ == Panel::Characters ? kPreviewSettleSec : 0.0f;
        }
        preview_wait_sec_ -= dt;
        // The old character fades out, then the new one fades in. The first one on the brain just appears.
        const bool changing = shown_ && *shown_ != want;
        if (changing && (preview_wait_sec_ <= 0.0f || fade_ < 1.0f)) fade_ = std::max(0.0f, fade_ - dt / kFadeOutSec);
        else if (!changing) fade_ = std::min(1.0f, fade_ + dt / kFadeInSec);
        if ((!shown_ || (changing && fade_ <= 0.0f)) && preview_wait_sec_ <= 0.0f) {
            if (adapter.set_local_character(want)) {
                if (!shown_) fade_ = 1.0f;
                if (panel_ == Panel::Characters) introduce(want, adapter);
                shown_ = want;
                sent_fade_ = -1; // the new model starts solid
            } else {
                shown_.reset(); // the old model may be gone
                preview_wait_sec_ = kPreviewRetrySec; // no Raz yet, such as on the title screen
            }
        }
        if (const int solid = static_cast<int>(fade_ * 100.0f + 0.5f); solid != sent_fade_) {
            adapter.execute_game_lua("if __psycoop_brain_menu_fade then __psycoop_brain_menu_fade(" + std::to_string(solid) + ") end");
            sent_fade_ = solid;
        }

        const bool turn = panel_ == Panel::Characters;
        if (turn) {
            turn_deg_ = std::fmod(turn_deg_ + kTurnDegPerSec * dt, 360.0f);
            const int deg = static_cast<int>(turn_deg_);
            if (!turning_ || deg != sent_turn_deg_) {
                adapter.execute_game_lua("if __psycoop_brain_menu_turn then __psycoop_brain_menu_turn(" +
                                         std::to_string(deg) + ") end");
                sent_turn_deg_ = deg;
            }
        } else if (turning_) {
            adapter.execute_game_lua("if __psycoop_brain_menu_turn then __psycoop_brain_menu_turn(-1) end");
        }
        turning_ = turn;
    }

    void load_choices() {
        load_saved_menu();
        std::error_code ec;
        if (!hosting_file_.empty() && std::filesystem::exists(hosting_file_, ec)) take_setup(hosting_file_);
    }

    // Puts a hosting setup in the Host menu. Returns why it couldn't.
    HostingResult take_setup(const std::filesystem::path& file) {
        CoopConfig next = cfg_;
        next.play_online = online_;
        next.public_listing = public_;
        const HostingResult result = read_hosting_file(file, next);
        if (!result.error.empty()) return result;
        if (find_mode(next.gamemode) >= modes_.size()) next.gamemode = cfg_.gamemode; // from a mod that isn't here
        next.room_code = clean_room_code(next.room_code).value_or("");
        online_ = next.play_online && !next.relay_host.empty();
        public_ = next.public_listing;
        cfg_ = next;
        return result;
    }

    // The setup the launcher or --host started the game with. The menu then hosts by itself.
    void use_hosting_setup() {
        host_now_ = false;
        setup_note_.clear();
        if (cfg_.hosting_file.empty()) return;
        const std::filesystem::path file = cfg_.hosting_file;
        cfg_.hosting_file.clear();
        const HostingResult result = take_setup(file);
        if (!result.error.empty()) {
            setup_note_ = result.error;
            return;
        }
        // The launcher passes the password on its own, so it's never in a file
        if (const char* password = std::getenv("BRAIN_TUMBLER_HOST_PASSWORD"); password && *password) {
            cfg_.lobby_password = std::string(password).substr(0, 64);
        }
        setup_note_ = result.note();
        host_now_ = true;
    }

    void load_saved_menu() {
        // The launcher's choice, until the menu has saved one
        const char* private_ip = std::getenv("BRAIN_TUMBLER_RELAY_ONLY");
        relay_only_ = private_ip && std::string(private_ip) == "1";
        MenuChoices c;
        c.relay_only = relay_only_;
        c.menu_players = show_menu_players_;
        c.player_name = cfg_.player_name;
        c.character = cfg_.character;
        c.gamemode = cfg_.gamemode;
        c.start_level = cfg_.start_level;
        c.server_name = cfg_.server_name;
        c.keep_cutscenes = cfg_.keep_cutscenes;
        c.play_online = online_;
        c.public_listing = public_;
        const bool default_online = online_;
        if (!load_menu_choices(settings_file_, c)) return;
        // A file from another version can name things this one doesn't have. Keep what's known.
        if (!c.player_name.empty()) cfg_.player_name = c.player_name;
        if (CharacterRegistry::find_by_short_name(c.character)) cfg_.character = c.character;
        if (find_mode(c.gamemode) < modes_.size()) {
            // The Hangout's peaceful rules belong to the launch settings' mode, not to the saved one
            if (is_hangout_mode(cfg_.gamemode) && !is_hangout_mode(c.gamemode)) make_normal();
            cfg_.gamemode = c.gamemode;
        }
        if (WorldRegistry::builtins()[world_index(c.start_level)].code == c.start_level) cfg_.start_level = c.start_level;
        cfg_.server_name = c.server_name;
        cfg_.keep_cutscenes = c.keep_cutscenes;
        public_ = c.public_listing;
        psynet_server_ = c.psynet_server;
        apply_psynet_server();
        online_ = c.play_online && !cfg_.relay_host.empty();
        relay_only_ = c.relay_only;
        show_menu_players_ = c.menu_players;
        set_relay_only(relay_only_);
        recent_rooms_.clear();
        favorites_.clear();
        for (const auto& line : c.recent_rooms) {
            if (const auto room = SavedRoom::read(line)) recent_rooms_.push_back(*room);
        }
        for (const auto& line : c.favorite_rooms) {
            if (const auto room = SavedRoom::read(line)) favorites_.push_back(*room);
        }
        recent_servers_.clear();
        for (const auto& server : c.recent_servers) {
            std::string host;
            std::uint16_t port = 27779;
            if (parse_menu_host_port(server, host, port, 27779)) recent_servers_.push_back(server);
        }
        recent_characters_.clear();
        for (const auto& name : c.recent_characters) {
            const bool twice = std::find(recent_characters_.begin(), recent_characters_.end(), name) != recent_characters_.end();
            if (const auto def = CharacterRegistry::find_by_short_name(name); def && def->short_name == name && !twice) {
                recent_characters_.push_back(name);
            }
        }
        bool peaceful_known = false;
        bool online_known = false;
        for (const auto& [key, value] : c.rules) {
            if (key == "peaceful_hangout") peaceful_known = true;
            if (key == "online_chosen") online_known = true;
            for (const auto& rule : menu_rules()) {
                if (key == rule.key) set_rule(rule, cfg_, value);
            }
            for (const auto& rule : menu_option_rules()) {
                if (key == rule.key) set_rule(rule, cfg_, value);
            }
            if (key == "port") {
                if (const auto port = parse_menu_port(value); port && *port >= 1024) cfg_.port = *port;
            }
            if (key == "room_code") cfg_.room_code = clean_room_code(value).value_or("");
            if (key == "online_show" && (value == "0" || value == "1" || value == "2")) online_show_ = value[0] - '0';
            if (key == "online_sort" && (value == "0" || value == "1" || value == "2")) online_sort_ = value[0] - '0';
        }
        // Earlier versions could save the old launcher's LAN choice as if the player had picked it here
        if (!online_known && default_online) online_ = true;
        // Saved before Free-Roam had peaceful defaults, so its rules are the normal ones, not a choice
        if (!peaceful_known && is_hangout_mode(cfg_.gamemode)) make_peaceful();
    }

    void save_choices() const {
        if (settings_file_.empty() && hosting_file_.empty()) return;
        MenuChoices c;
        c.player_name = cfg_.player_name;
        c.character = cfg_.character;
        c.gamemode = cfg_.gamemode;
        c.start_level = cfg_.start_level;
        c.server_name = cfg_.server_name;
        c.keep_cutscenes = cfg_.keep_cutscenes;
        c.play_online = online_;
        c.public_listing = public_;
        c.psynet_server = psynet_server_;
        c.relay_only = relay_only_;
        c.menu_players = show_menu_players_;
        for (const auto& room : recent_rooms_) c.recent_rooms.push_back(room.line());
        for (const auto& room : favorites_) c.favorite_rooms.push_back(room.line());
        c.recent_servers = recent_servers_;
        c.recent_characters = recent_characters_;
        for (const auto& rule : menu_rules()) c.rules.emplace_back(rule.key, rule_value(rule, cfg_));
        for (const auto& rule : menu_option_rules()) c.rules.emplace_back(rule.key, rule_value(rule, cfg_));
        c.rules.emplace_back("port", std::to_string(cfg_.port));
        c.rules.emplace_back("room_code", cfg_.room_code);
        c.rules.emplace_back("online_show", std::to_string(online_show_));
        c.rules.emplace_back("online_sort", std::to_string(online_sort_));
        c.rules.emplace_back("online_chosen", "1");    // play_online is what this menu showed, not an old launcher's
        c.rules.emplace_back("peaceful_hangout", "1"); // the rules above were picked with Free-Roam's own defaults
        save_menu_choices(settings_file_, c);
        CoopConfig setup = cfg_;
        setup.play_online = online_;
        setup.public_listing = public_;
        write_hosting_file(hosting_file_, setup);
    }
    void reset_online_list() {
        online_search_.clear(); // each visit to the online list starts with every game
        online_games_ = {};
        online_loaded_ = false;
        online_refresh_sec_ = 0.0f;
    }

    void update_online(float dt) {
        if (cfg_.relay_host.empty()) return;
        online_refresh_sec_ -= dt;
        if (!online_query_.valid() && online_refresh_sec_ <= 0.0f) {
            online_refresh_sec_ = kOnlineRefreshSec;
            online_asked_ = cfg_.relay_host + ":" + std::to_string(cfg_.relay_port);
            try {
                online_query_ = std::async(std::launch::async, query_online_lobbies, cfg_.relay_host, cfg_.relay_port);
            } catch (const std::system_error&) {
                online_loaded_ = true;
            }
        }
        if (!online_query_.valid() || online_query_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;

        OnlineLobbyList updated = online_query_.get();
        if (online_asked_ != cfg_.relay_host + ":" + std::to_string(cfg_.relay_port)) {
            online_refresh_sec_ = 0.0f;   // the server changed while its list was loading, so ask the new one
            return;
        }
        // Keep the cursor on the same room, or on the same row below them, as the list changes.
        const std::vector<std::size_t> before = visible_online();
        const int index = selected_ - kFirstGameRow;
        std::string code;
        const bool on_room = index >= 0 && static_cast<std::size_t>(index) < before.size();
        if (on_room) code = online_games_.rooms[before[static_cast<std::size_t>(index)]].room_code;
        online_games_ = std::move(updated);
        online_loaded_ = true;
        if (index < 0 || panel_ != Panel::JoinOnline) return;
        const std::vector<std::size_t> after = visible_online();
        if (!on_room) {
            selected_ += static_cast<int>(after.size()) - static_cast<int>(before.size()); // a row below the games
            return;
        }
        const auto it = std::find_if(after.begin(), after.end(), [&](std::size_t i) {
            return online_games_.rooms[i].room_code == code;
        });
        selected_ = it == after.end() ? 0 : kFirstGameRow + static_cast<int>(it - after.begin());
    }

    // The rooms the online list shows, as indexes into online_games_.rooms, filtered and sorted.
    std::vector<std::size_t> visible_online() const {
        std::vector<std::size_t> out;
        const std::string want = lower_copy(online_search_);
        for (std::size_t i = 0; i < online_games_.rooms.size(); ++i) {
            const auto& room = online_games_.rooms[i];
            if (online_show_ >= 1 && room.players >= room.capacity) continue;
            if (online_show_ >= 2 && room.has_password) continue;
            if (!want.empty()) {
                const std::string text =
                    lower_copy(room.name + " " + room.host + " " + room.room_code + " " + room_details(room));
                if (text.find(want) == std::string::npos) continue;
            }
            out.push_back(i);
        }
        std::stable_sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) {
            const auto& x = online_games_.rooms[a];
            const auto& y = online_games_.rooms[b];
            if (x.compatible() != y.compatible()) return x.compatible(); // rooms you can join first
            if (const bool fx = is_favorite(listed_room(x)); fx != is_favorite(listed_room(y))) return fx;
            if (online_sort_ == 0 && x.players != y.players) return x.players > y.players;
            if (online_sort_ == 2 && x.ping_ms != y.ping_ms) return x.ping_ms - 1 < y.ping_ms - 1; // unknown ones last
            return lower_copy(x.name) < lower_copy(y.name);
        });
        return out;
    }

    static std::string lower_copy(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    static std::string upper_copy(std::string s) {
        for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return s;
    }

    // "Hide and Seek, Milkman Conspiracy" for a room's mode and world, as far as the room says them
    void step_online_view(Action action, int by, EngineAdapter& adapter) {
        if (action == Action::CycleShow) online_show_ = (online_show_ + 3 + by) % 3;
        else online_sort_ = (online_sort_ + 3 + by) % 3;
        select_row(action); // Show can change how many games are above it
        save_choices();
        adapter.play_sound_cue("MenuLetterToggle");
    }

    void update_lan(float dt) {
        for (auto& g : lan_games_) g.age_sec += dt;
        DiscoveredLobby found;
        while (lan_.poll_lobby(found)) {
            const auto it = std::find_if(lan_games_.begin(), lan_games_.end(), [&](const LanGame& g) {
                return g.lobby.host_ip == found.host_ip && g.lobby.game_port == found.game_port;
            });
            if (it != lan_games_.end()) *it = LanGame{found, 0.0f};
            else if (lan_games_.size() < 12) add_lan_game(found);
        }
        for (std::size_t i = 0; i < lan_games_.size();) {
            if (lan_games_[i].age_sec < kLanGameSec) {
                ++i;
                continue;
            }
            // Keep the cursor on the same lobby, or on the same row below them, as entries expire.
            const int row = kFirstGameRow + static_cast<int>(i);
            if (selected_ == row) selected_ = 0;
            else if (selected_ > row) --selected_;
            lan_games_.erase(lan_games_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    void add_lan_game(const DiscoveredLobby& lobby) {
        const bool after_games = selected_ >= kFirstGameRow + static_cast<int>(lan_games_.size());
        lan_games_.push_back(LanGame{lobby, 0.0f});
        if (after_games) ++selected_;
    }

    void type(const OverlayKeySnapshot& keys, float dt) {
        if (keys.alt) return;
        if (repeat(keys.backspace, prev_.backspace, dt, backspace_sec_) && !typed_.empty()) typed_.pop_back();
        for (char c : typed_characters(keys, prev_)) {
            if (typed_.size() < kMaxTyped) typed_.push_back(c);
            error_.clear();
        }
    }

    // True on the press, then every 0.08 s once held for 0.4 s
    static bool repeat(bool now, bool before, float dt, float& held) {
        if (!now || !before) {
            held = 0.0f;
            return now;
        }
        held += dt;
        if (held < 0.4f) return false;
        held -= 0.08f;
        return true;
    }

    // One line about the highlighted Host row
    std::string host_help() const {
        const std::vector<Row> list = rows();
        const auto& mode = picked_mode();
        switch (list[static_cast<std::size_t>(std::clamp(selected_, 0, static_cast<int>(list.size()) - 1))].action) {
        case Action::QuickCoop: return "Start or continue the story together. Everyone follows the host between areas.";
        case Action::OpenStories: return "Where the story is saved. Enter shows what's in each slot.";
        case Action::OpenModes: return "Hide & Seek, races, Hangout and more. Pick one and start.";
        case Action::OpenAdvanced: return "Every setting: the mode, the room, the password and all the rules.";
        case Action::StepRule: return rule_help(menu_rules()[list[static_cast<std::size_t>(selected_)].index]);
        case Action::StartQuick:
        case Action::StartHost:
            return online_ ? "Opens your room and starts the game. Invite friends from the menu once you're in."
                           : "Opens a local room and starts the game.";
        case Action::CycleMode: return mode.blurb;
        case Action::CycleWorld: return "The world everyone starts in. Enter shows them all.";
        case Action::ToggleStory: return "Whether story scenes play for the group.";
        case Action::OpenRules: return "Everything else about " + mode.name + ": players, enemies and more.";
        case Action::CycleWho: return kWhoHelp[who()];
        case Action::EditRoomName: return "The name people see when they look for a game.";
        case Action::EditRoomCode:
            return "Friends can keep using your own code. Add a password if it's easy to guess.";
        case Action::OpenHelp: return "How to play, hotkeys, and what each mode is.";
        case Action::ToggleInvitePassword:
            return cfg_.invite_password ? "Invited friends skip typing it. Anyone who gets the invite can join."
                                        : "Friends type the password, even with an invite.";
        case Action::EditPassword: return "Players need it to join, so it limits who can. It isn't saved.";
        default: return "Back to the brain. Your choices are kept.";
        }
    }

    // Titles for the groups in Rules and Options
    std::vector<std::string> group_titles(const std::vector<Row>& list) const {
        std::vector<std::string> out(list.size());
        std::string last;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const Row& r = list[i];
            std::string group = "-";
            if (r.action == Action::StepRule) group = rule_group(menu_rules()[r.index]);
            else if (r.action == Action::StepUiScale || (r.action == Action::ToggleOption && r.index < 2)) group = "SCREEN";
            else if (r.action == Action::ToggleOption && r.index < 4) group = discord_title();
            else if (r.action == Action::ToggleOption || r.action == Action::StepMenuPlayers || r.action == Action::EditPort || r.action == Action::OpenServers) group = "NETWORK";
            if (group != last) out[i] = group;
            last = group;
        }
        return out;
    }
    std::string discord_title() const {
        if (!discord_ || discord_->link() == DiscordLink::Off) return "DISCORD";
        return discord_->link() == DiscordLink::Connected ? "DISCORD: CONNECTED" : "DISCORD: NOT RUNNING";
    }

    void draw(ChatOverlayState& out_chat, QuickMenuOverlayState& out_menu) const {
        out_menu = QuickMenuOverlayState{};
        if (panel_ == Panel::Typing) {
            static constexpr const char* kTitles[] = {"JOIN BY CODE", "YOUR NAME", "ROOM NAME", "ROOM PASSWORD", "GAME PORT",
                                                      "PSYNET SERVER", "SEARCH GAMES", "ROOM CODE"};
            static constexpr const char* kHelp[] = {
                "Room code, invite or address, such as CAMP-482",
                "The name other players see, up to 32 letters",
                "The name in the server list. Leave it empty to use your own name.",
                "Players need this to join. Leave it empty for an open room.",
                "The UDP port for local and direct games. The usual one is 27777.",
                "A PsyNet server as name:port. Leave it empty for the usual one.",
                "Part of a room, host, mode or world name. Leave it empty to see every game.",
                "Your own code, such as CAMP-RAZ. Leave it empty for a new one each time."};
            const auto f = static_cast<std::size_t>(field_);
            out_chat = ChatOverlayState{};
            out_chat.open = true;
            out_chat.prompt_title = kTitles[f];
            out_chat.mask_input = field_ == Field::Password;
            out_chat.input_text = typed_;
            out_chat.recent_lines.push_back(error_.empty() ? kHelp[f] : error_);
            out_chat.hint_line = field_ == Field::Code ? "TYPE | ENTER JOIN | ESC BACK" : "TYPE | ENTER SAVE | ESC CANCEL";
            if (hints_.pad()) {
                for (auto& line : keyboard_.lines()) out_chat.recent_lines.push_back(std::move(line));
                out_chat.hint_line = ScreenKeyboard::kHint;
            }
            return;
        }
        out_menu.open = true;
        out_menu.show_row_numbers = false;
        out_menu.footer_hint = "UP/DOWN SELECT | ENTER PICK | ESC BACK";
        const auto def = CharacterRegistry::find_by_short_name(cfg_.character);
        const std::string playing = cfg_.player_name + " as " + (def ? def->display_name : std::string("Raz"));
        if (is_host_panel()) {
            out_menu.title = panel_ == Panel::HostStart  ? "HOST A GAME"
                             : panel_ == Panel::HostMode ? "HOST A GAME / " + upper_copy(picked_mode().name)
                                                         : "HOST A GAME / ADVANCED";
            out_menu.subtitle = host_help();
            out_menu.steady = true;
            out_menu.footer_hint = "UP/DOWN SELECT | LEFT/RIGHT CHANGE | ENTER PICK | ESC BACK";
        } else if (panel_ == Panel::Stories) {
            out_menu.title = "CHOOSE A SAVE SLOT";
            out_menu.subtitle = story_help();
            out_menu.steady = true;
            out_menu.footer_hint = "UP/DOWN SELECT | ENTER PICK | X ERASE | ESC BACK";
        } else if (panel_ == Panel::Modes) {
            out_menu.title = "CHOOSE A GAME MODE";
            const std::vector<Row> shown = rows();
            const int i = std::clamp(selected_, 0, static_cast<int>(shown.size()) - 1);
            out_menu.subtitle = modes_[shown[static_cast<std::size_t>(i)].index].blurb;
            out_menu.footer_hint = "UP/DOWN SELECT | ENTER PICK | ESC BACK";
        } else if (panel_ == Panel::Worlds) {
            out_menu.title = "CHOOSE A WORLD";
            out_menu.subtitle = "Starting world for " + picked_mode().name;
            out_menu.footer_hint = "UP/DOWN SELECT | LEFT/RIGHT PAGE | ENTER PICK | ESC BACK";
        } else if (panel_ == Panel::Options) {
            out_menu.title = "OPTIONS";
            out_menu.footer_hint = "UP/DOWN SELECT | LEFT/RIGHT CHANGE | ENTER PICK | ESC BACK";
            out_menu.subtitle = "Brain Tumbler v" BRAIN_TUMBLER_VERSION " | Multiplayer v" MULTIPLAYER_VERSION;
        } else if (panel_ == Panel::Help || panel_ == Panel::HelpPage) {
            out_menu.title = panel_ == Panel::Help ? "HELP" : "HELP / " + help_pages()[help_page_].title;
            out_menu.subtitle = "How to play, hotkeys, chat commands and modes";
            if (panel_ == Panel::HelpPage) {
                const auto& lines = help_pages()[help_page_].lines;
                const auto i = static_cast<std::size_t>(std::clamp(selected_, 0, static_cast<int>(lines.size()) - 1));
                if (!lines[i].about.empty()) out_menu.subtitle = lines[i].about;
            }
            out_menu.footer_hint = "UP/DOWN SCROLL | ESC BACK";
        } else if (panel_ == Panel::Rules) {
            out_menu.title = "HOST A GAME / RULES";
            out_menu.subtitle = "Rules for " + picked_mode().name;
            const std::vector<Row> shown = rows();
            const Row& row = shown[static_cast<std::size_t>(std::clamp(selected_, 0, static_cast<int>(shown.size()) - 1))];
            if (row.action == Action::StepRule) {
                if (const std::string help = rule_help(menu_rules()[row.index]); !help.empty()) out_menu.subtitle = help;
            }
            out_menu.footer_hint = "UP/DOWN SELECT | LEFT/RIGHT CHANGE | ESC BACK";
        } else if (panel_ == Panel::Servers) {
            out_menu.title = "OPTIONS / PSYNET SERVER";
            out_menu.subtitle = "Where online rooms are listed. The time is how long each one takes to answer.";
            out_menu.footer_hint = "UP/DOWN SELECT | ENTER PICK | ESC BACK";
        } else if (panel_ == Panel::Rooms) {
            out_menu.title = "JOIN A GAME / FAVORITE AND RECENT";
            out_menu.subtitle = "Rooms you marked, then ones you joined. A private room can be open without being listed.";
            out_menu.footer_hint = "UP/DOWN SELECT | ENTER JOIN | F FAVORITE | ESC BACK";
        } else if (panel_ == Panel::JoinOnline) {
            out_menu.title = "JOIN A GAME / ONLINE";
            out_menu.footer_hint = selected_ >= kFirstGameRow && selected_ < kFirstGameRow + game_rows()
                                       ? "UP/DOWN SELECT | LEFT/RIGHT PAGE | ENTER JOIN | F FAVORITE | ESC BACK"
                                       : "UP/DOWN SELECT | LEFT/RIGHT CHANGE OR PAGE | ENTER PICK | ESC BACK";
            if (cfg_.relay_host.empty()) out_menu.subtitle = "No PsyNet directory is configured.";
            else if (!online_loaded_) out_menu.subtitle = "Looking for public games...";
            else if (!online_games_.reachable) out_menu.subtitle = "Couldn't reach PsyNet at " + cfg_.relay_host + ":" +
                                                                         std::to_string(cfg_.relay_port) + ". Retrying...";
            else if (online_games_.rooms.empty()) out_menu.subtitle = "No public games right now.";
            else if (const auto shown = visible_online().size(); shown == online_games_.rooms.size())
                out_menu.subtitle = "Public games on PsyNet";
            else if (shown == 0)
                out_menu.subtitle = "No games match. Change Search or Show to see all " +
                                    std::to_string(online_games_.rooms.size()) + ".";
            else
                out_menu.subtitle = "Showing " + std::to_string(shown) + " of " +
                                    std::to_string(online_games_.rooms.size()) + " public games";
            if (online_games_.reachable && online_games_.ping_ms > 0) {
                out_menu.subtitle += "  |  Server ping " + std::to_string(online_games_.ping_ms) + " ms";
            }
        } else if (panel_ == Panel::JoinLocal) {
            out_menu.title = "JOIN A GAME / LOCAL";
            if (!lan_listening_) out_menu.subtitle = "Couldn't start local discovery.";
            else out_menu.subtitle = lan_games_.empty() ? "Looking for games on your network..." : "Games on your network";
        } else if (panel_ == Panel::Profile) {
            out_menu.title = "PROFILE";
            out_menu.subtitle = "Playing " + playing;
            out_menu.footer_hint = "UP/DOWN SELECT | ENTER PICK | ESC BACK";
        } else {
            out_menu.title = "CHOOSE A CHARACTER";
            out_menu.steady = true;
            out_menu.dock_left = true; // the turning 3D character stays in view to the right
            const auto& all = CharacterRegistry::builtins();
            const std::vector<std::size_t> list = character_rows();
            const int i = selected_;
            if (i >= 0 && static_cast<std::size_t>(i) < list.size()) {
                out_menu.subtitle = CharacterRegistry::about(all[list[static_cast<std::size_t>(i)]].id);
            } else {
                out_menu.subtitle = "Playing " + playing;
            }
            out_menu.footer_hint = "UP/DOWN SELECT | LEFT/RIGHT GROUP | ENTER PICK | ESC BACK";
        }
        const std::vector<Row> list = rows();
        if (selected_ >= 0 && static_cast<std::size_t>(selected_) < list.size() &&
            list[selected_].action == Action::ToggleCutsceneCharacter) {
            out_menu.subtitle = "Use your character in live scenes. Movies stay unchanged.";
        }
        if (!error_.empty()) out_menu.subtitle = error_;
        for (const Row& r : list) {
            out_menu.items.push_back(r.label);
            out_menu.shortcuts.push_back(r.badge);
        }
        // Section dividers so menus read as clear groups rather than flat walls of rows
        if (panel_ == Panel::JoinOnline || panel_ == Panel::JoinLocal) {
            out_menu.section_breaks.assign(list.size(), "");
            if (const int games = game_rows(); games > 0) {
                out_menu.section_breaks[kFirstGameRow] = "GAMES";
                out_menu.section_breaks[static_cast<std::size_t>(kFirstGameRow + games)] = "-";
            }
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (list[i].action == Action::OpenHelp) out_menu.section_breaks[i] = "-";
            }
        } else if (panel_ == Panel::Characters) {
            out_menu.section_breaks = character_titles();
        } else if (panel_ == Panel::Rooms || panel_ == Panel::Servers) {
            out_menu.section_breaks.assign(list.size(), "");
            if (list.size() > 1) out_menu.section_breaks.back() = "-";
        } else if (panel_ == Panel::Stories) {
            out_menu.section_breaks.assign(list.size(), "");
            out_menu.section_breaks[stories_.size()] = "-";
        } else if (panel_ == Panel::HostStart || panel_ == Panel::HostMode) {
            out_menu.section_breaks.assign(list.size(), "");
            for (std::size_t i = 0; i < list.size(); ++i) {
                const Action a = list[i].action;
                if ((a == Action::CycleWho && panel_ == Panel::HostStart) || a == Action::OpenHelp ||
                    (a == Action::OpenAdvanced && panel_ == Panel::HostMode)) {
                    out_menu.section_breaks[i] = "-";
                }
            }
        } else if (panel_ == Panel::Host) {
            out_menu.section_breaks.assign(list.size(), "");
            bool room_marked = false;
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (list[i].action == Action::CycleMode) {
                    out_menu.section_breaks[i] = "MATCH";
                } else if (!room_marked && (list[i].action == Action::CycleWho || list[i].action == Action::EditRoomName)) {
                    out_menu.section_breaks[i] = "ROOM";
                    room_marked = true;
                } else if (list[i].action == Action::OpenHelp) {
                    out_menu.section_breaks[i] = "-";
                }
            }
        } else if (panel_ == Panel::Worlds) {
            const auto& worlds = WorldRegistry::builtins();
            out_menu.section_breaks.assign(list.size(), "");
            for (std::size_t i = 0; i < worlds.size() && i < list.size(); ++i) {
                if (i == 0 || worlds[i].category != worlds[i - 1].category) {
                    out_menu.section_breaks[i] = WorldRegistry::category_label(worlds[i].category);
                }
            }
        } else if (panel_ == Panel::Profile) {
            out_menu.section_breaks.assign(list.size(), "");
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (list[i].action == Action::OpenOptions || (list[i].action == Action::Back && i > 0)) {
                    out_menu.section_breaks[i] = "-";
                }
            }
        } else if (panel_ == Panel::Rules || panel_ == Panel::Options) {
            out_menu.section_breaks = group_titles(list);
        } else if (panel_ == Panel::Help) {
            out_menu.section_breaks.assign(list.size(), "");
            if (list.size() > 1 && list.back().action == Action::Back) out_menu.section_breaks.back() = "-";
        }
        out_menu.selected_index = std::clamp(selected_, 0, static_cast<int>(out_menu.items.size()) - 1);
    }

    bool enabled_ = false;
    std::string settings_file_;
    std::string hosting_file_;
    bool host_now_ = false;     // started with a hosting setup, so host as soon as the menu is up
    std::string setup_note_;    // what to tell the player about that setup
    std::string default_directory_;
    bool told_start_ = false;   // said what the game was started with
    std::string psynet_server_;
    std::string launcher_relay_host_;
    std::uint16_t launcher_relay_port_ = 27779;
    bool relay_only_ = false;
    int show_menu_players_ = 2;    // index into kMenuPlayersLabels
    MenuPlayers menu_players_;
    MenuCrowd crowd_;
    // The enemy and animal rules to go back to after Free-Roam, and the ones it started with
    std::array<bool, 3> before_hangout_{true, true, false};
    std::array<bool, 3> hangout_rules_{false, false, true};
    std::size_t help_page_ = 0;
    Panel help_back_ = Panel::Profile; // where Help was opened from
    std::vector<SavedRoom> recent_rooms_;
    std::vector<SavedRoom> favorites_;
    std::optional<SavedRoom> joining_room_; // remembered once it lets the player in
    std::vector<std::string> recent_servers_;
    std::vector<std::string> recent_characters_;
    std::map<std::string, unsigned> server_pings_; // milliseconds by server. 0 when it didn't answer.
    std::future<OnlineLobbyList> server_query_;
    std::string server_asked_;
    ScreenKeyboard keyboard_;
    CoopConfig cfg_;
    std::vector<CoopStory> stories_;
    bool erase_asked_ = false; // X was pressed once on the story picked now
    std::vector<GameModeInfo> modes_ = built_in_modes();
    StartFn start_;
    State state_ = State::Idle;
    Panel panel_ = Panel::None;
    Panel host_panel_ = Panel::HostStart; // the Host panel that Modes, Worlds and Rules go back to
    Panel typing_back_ = Panel::JoinOnline;
    Field field_ = Field::Code;
    int selected_ = 0;
    bool online_ = false;
    bool was_in_world_ = false; // in a session's level since the brain was last shown
    std::function<void()> on_leave_session_;
    bool public_ = true;
    bool release_keys_ = false;
    float poll_sec_ = kPollSec;
    float jump_sec_ = 0.0f;
    float up_sec_ = 0.0f;
    float down_sec_ = 0.0f;
    float backspace_sec_ = 0.0f;
    std::string typed_;
    std::string code_text_; // kept between visits to Join by Code
    std::string error_;
    std::string joining_;
    LanDiscovery lan_;
    bool lan_listening_ = false;
    std::vector<LanGame> lan_games_;
    std::optional<JoinTarget> pending_join_; // from the invite the game was started with
    bool bad_invite_ = false;
    std::string join_request_file_;
    std::optional<std::string> requested_; // an invite that arrived while the game runs
    std::string last_request_;             // to notice the same Join arriving twice
    bool last_from_starter_ = false;
    bool echo_dropped_ = false;
    float last_request_sec_ = 0.0f;
    float request_poll_sec_ = 0.0f;
    float join_again_sec_ = 0.0f;          // a host can press Join again this long to close the game
    std::string join_again_room_;
    bool replaces_password_ = false;       // the pending join drops the password question on screen
    std::string session_host_;             // the PsyNet room this session is in, if any
    std::string session_room_;
    std::future<OnlineLobbyList> online_query_;
    std::string online_asked_;   // the server it asked
    OnlineLobbyList online_games_;
    std::string online_search_; // not saved: a new session starts with every game
    int online_show_ = 0;       // index into kShowLabels
    int online_sort_ = 0;       // index into kSortLabels
    bool online_loaded_ = false;
    float online_refresh_sec_ = 0.0f;
    const DiscordPresence* discord_ = nullptr;
    std::function<std::string()> read_clipboard_ = read_clipboard;
    float fade_ = 1.0f;       // how solid the character on the brain is
    int sent_fade_ = 100;
    std::optional<CharacterId> shown_;     // what set_local_character last put on the brain
    CharacterId preview_target_ = CharacterId::Raz;
    float preview_wait_sec_ = 0.0f;
    bool turning_ = false;
    bool was_offline_ = true;
    float turn_deg_ = 0.0f;
    int sent_turn_deg_ = -1;
    HintDevice hints_;
    OverlayKeySnapshot prev_{};
    bool focused_ = false; // whether the last tick had keys from the game window
};

} // namespace psycoop
