#pragma once

// Applies a CoopConfig and starts the session it describes. Every platform starts sessions here: at
// launch for Host and Join from the launcher, and later for the ones picked in the brain menu.
// `Runtime` is the platform's own state struct. They all share these member names.

#include "core/config.h"
#include "core/coop_save_store.h"
#include "mods/character_registry.h"
#include "mods/gamemode_manager.h"
#include "net/discord_presence.h"
#include "net/lan_discovery.h"

#include <cstddef>
#include <filesystem>
#include <string>

namespace psycoop {

inline bool is_session_mode(const CoopConfig& cfg) { return cfg.mode == "host" || cfg.mode == "client"; }
inline bool is_menu_mode(const CoopConfig& cfg) { return cfg.mode == "menu"; }
inline bool uses_relay(const CoopConfig& cfg) { return !cfg.relay_host.empty() && !cfg.room_code.empty(); }

template <typename Runtime>
void apply_session_config(Runtime& s, const CoopConfig& cfg) {
    s.adapter.set_cutscenes_enabled(cfg.keep_cutscenes);
    s.adapter.set_hub_portal_enabled(cfg.hub_warp_portal);
    s.net.configure_world_entry(cfg.skip_intro, cfg.keep_cutscenes, cfg.start_level, cfg.unlock_all_powers, cfg.unlock_all_items);
    s.net.configure_interaction_rules(cfg.player_collision, cfg.friendly_fire);
    s.net.configure_difficulty(cfg.enemy_damage_pct, cfg.enemy_health_pct, cfg.enemy_speed_pct);
    s.net.configure_physics_modifiers(cfg.gravity_pct, cfg.player_speed_pct);
    s.net.configure_player_scale(cfg.player_scale_pct);
    s.net.configure_one_hit_ko(cfg.one_hit_ko);
    s.net.configure_enemies_attack(cfg.enemies_attack);
    s.net.configure_shared_options(shared_option_values(cfg));
    s.net.configure_wildlife_rules(cfg.attack_passive_animals, cfg.peaceful_aggressive_animals);
    s.net.configure_cutscene_character(cfg.cutscene_character);
    s.net.configure_hud_prefs(cfg.show_radar, cfg.compact_hud);
    s.net.configure_coop_support(cfg.coop_revive, cfg.shared_healing);
    s.net.configure_host_migration(cfg.host_migration);
    s.net.configure_rules_popup(cfg.rules_popup);
    s.net.configure_hub_portal(cfg.hub_warp_portal);
    s.net.configure_story_wait(cfg.wait_for_players);
    // With no slot picked, a hosted story goes on from the latest one. "none" is what doesn't save.
    const bool hosts_story = cfg.mode == "host" && parse_gamemode_name(cfg.gamemode) == GameMode::Coop;
    s.net.configure_coop_options(cfg.show_story_intro, cfg.free_roam_override,
                                 cfg.coop_save_slot.empty() && hosts_story
                                     ? CoopSaveStore::latest_slot(CoopSaveStore::stories(CoopSaveStore::default_saves_dir()))
                                     : cfg.coop_save_slot);

    GameModeRules rules{};
    rules.hide_time_sec = static_cast<float>(cfg.hide_time_sec);
    rules.round_time_sec = static_cast<float>(cfg.round_time_sec);
    rules.caught_join_seekers = cfg.caught_join_seekers;
    rules.initial_seekers = cfg.initial_seekers;
    rules.seeker_start_map = cfg.seeker_start_map;
    rules.score_goal = cfg.score_goal;
    rules.auto_start_players = cfg.auto_start_players;
    rules.round_break_sec = cfg.round_break_sec;
    s.gamemode.configure_rules(rules);

    s.net.configure_lobby_options(cfg.server_name, cfg.lobby_password, cfg.public_listing);
    s.net.set_invite_password(cfg.mode == "host" ? cfg.lobby_password : std::string(), cfg.invite_password);
    s.net.set_dedicated_server(cfg.dedicated_server);
    if (cfg.dedicated_server) s.console.configure(cfg.server_console);

    DiscordPresenceSettings ds;
    ds.app_id = cfg.discord_app_id.empty() ? std::string(kDefaultDiscordAppId) : cfg.discord_app_id;
    ds.presence = cfg.discord_presence;
    ds.invites = cfg.discord_invites;
    ds.relay_host = cfg.relay_host;
    ds.relay_port = cfg.relay_port;
    ds.public_listing = cfg.public_listing;
    s.discord.configure(ds);

    s.net.set_gamemode(cfg.gamemode);
    if (auto cdef = CharacterRegistry::find_by_short_name(cfg.character)) {
        s.net.set_local_character(cdef->id, nullptr);
    }
}

// Passes a Join the player pressed in Discord to the menu, which leaves the current game if it has to.
// Call every frame.
template <typename Runtime, typename Log>
void take_discord_join(Runtime& s, Log&& log) {
    s.overlay.set_discord(&s.discord);
    s.brain_menu.set_discord(&s.discord);
    if (const auto link = s.discord.take_link_change()) {
        log(std::string("[multiplayer] Discord: ") + (*link == DiscordLink::Connected ? "connected"
                                                    : *link == DiscordLink::Waiting ? "looking for the Discord app" : "off"));
    }
    const auto invite = s.discord.take_join_invite();
    if (!invite) return;
    if (s.brain_menu.enabled()) s.brain_menu.request_join(*invite);
    else s.adapter.show_hud_message("[multiplayer] To join from Discord, start the game with Brain Tumbler.");
}

// `log` writes a line to the log
template <typename Runtime, typename Log>
void load_session_mods(Runtime& s, const std::filesystem::path& mods_dir, Log&& log) {
    s.mods.set_gamemode_manager(&s.gamemode);
    s.mods.initialize();
    const std::size_t loaded = s.mods.load_mods_from_directory(mods_dir, &s.net, &s.adapter);
    if (loaded > 0) {
        log("[multiplayer] Loaded " + std::to_string(loaded) + " Lua 5.4 mod(s) from '" + mods_dir.string() + "'");
    }
    s.brain_menu.set_mod_modes(s.gamemode.custom_mode_infos());
}

// Starts hosting or joining. `tell` logs a line and also shows it on screen. False when it couldn't
// start, such as when another program has the port.
template <typename Runtime, typename Log, typename Tell>
bool start_session(Runtime& s, const CoopConfig& cfg, Log&& log, Tell&& tell) {
    if (cfg.mode == "host") {
        if (!cfg.hosting_error.empty()) {
            // Starting anyway could open a room without the password the file sets
            tell("[multiplayer] Not hosting: " + cfg.hosting_error);
            return false;
        }
        if (!cfg.hosting_note.empty()) tell("[multiplayer] " + cfg.hosting_note);
        // Without a room this turns the relay off again
        s.net.configure_relay(uses_relay(cfg) ? cfg.relay_host : std::string(), cfg.relay_port, cfg.room_code);
        if (!s.net.start_host(cfg.port, cfg.player_name)) {
            log("[multiplayer] ERROR: Failed to host on UDP port " + std::to_string(cfg.port));
            return false;
        }
        if (!s.gamemode.set_mode_by_id(s.net, cfg.gamemode)) s.gamemode.set_mode(s.net, parse_gamemode_name(cfg.gamemode));
        const GameMode initial_mode = s.gamemode.current_mode(s.net);
        if (const auto saves = CoopSaveStore::default_saves_dir(); !saves.empty()) {
            s.gamemode.set_boss_times_file((saves / "boss-rush-times.txt").string());
            s.gamemode.set_arena_spots_file((saves / "arena-spots.txt").string());
        }
        for (int i = 0; i < GameModeManager::kSettingCount; ++i) {
            const auto& def = GameModeManager::mode_settings()[static_cast<std::size_t>(i)];
            const auto set = cfg.mode_settings.find(def.key);
            s.gamemode.set_setting(s.net, static_cast<GameModeManager::SettingId>(i),
                                   set != cfg.mode_settings.end() ? set->second : def.standard);
        }
        // Preserve explicit Host Rules / INI overrides for combat & wildlife when launching directly
        if (s.net.enemies_attack() != cfg.enemies_attack) {
            s.net.set_enemies_attack(cfg.enemies_attack);
        }
        if (s.net.attack_passive_animals() != cfg.attack_passive_animals) {
            s.net.set_attack_passive_animals(cfg.attack_passive_animals);
        }
        if (s.net.peaceful_aggressive_animals() != cfg.peaceful_aggressive_animals) {
            s.net.set_peaceful_aggressive_animals(cfg.peaceful_aggressive_animals);
        }
        log(std::string("[multiplayer] Host settings: skip_intro=") + (cfg.skip_intro ? "1" : "0") +
            ", keep_cutscenes=" + (cfg.keep_cutscenes ? "1" : "0") + ", start_level=" + cfg.start_level);
        if (uses_relay(cfg)) {
            log("[multiplayer] Online, through PsyNet at " + cfg.relay_host + ":" + std::to_string(cfg.relay_port) +
                (cfg.public_listing ? " (in the public list)" : " (invite only)"));
        } else {
            std::string targets;
            for (const auto& ip : LanDiscovery::get_interface_broadcast_addresses()) targets += " " + ip;
            log("[multiplayer] Local network only, announced to" + targets);
        }
        tell("[multiplayer] Hosting lobby on UDP " + std::to_string(cfg.port) + " as " + cfg.player_name);
        if (cfg.dedicated_host) {
            if (initial_mode != GameMode::Coop && initial_mode != GameMode::FreeRoam) {
                s.gamemode.set_party_playlist(s.net, &s.adapter, true, false);
            }
            tell(cfg.dedicated_server
                     ? "[multiplayer] Dedicated server active: the host is not a player (auto-rotating modes + /vote enabled)"
                     : "[multiplayer] Always-On Dedicated Host active (auto-rotating modes + /vote enabled)");
        }
        return true;
    }
    if (cfg.mode == "client") {
        s.net.set_relay_host_pin(cfg.host_fingerprint);
        const bool relay = uses_relay(cfg);
        const bool started = relay
            ? s.net.start_client_via_relay(cfg.relay_host, cfg.relay_port, cfg.room_code, cfg.player_name)
            : s.net.start_client(cfg.host_ip, cfg.port, cfg.player_name);
        if (!started) {
            log("[multiplayer] ERROR: Failed to start joining (address not found, or no UDP socket)");
            return false;
        }
        tell(relay ? "[multiplayer] Joining PsyNet room " + cfg.room_code + " via " + cfg.relay_host + ":" + std::to_string(cfg.relay_port)
                   : "[multiplayer] Connecting to " + cfg.host_ip + ":" + std::to_string(cfg.port) + " as " + cfg.player_name);
        return true;
    }
    return false;
}

} // namespace psycoop
