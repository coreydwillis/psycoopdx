#include "net/network_manager.h"
#include "net/invite_password.h"
#include "net/content_filter.h"
#include "net/public_name.h"
#include "mods/character_registry.h"
#include "mods/world_registry.h"
#include "net/security_utils.h"
#include "net/serializer.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <sstream>

namespace psycoop {

namespace {

constexpr float kSnapshotPeriodSec = 1.0f / 30.0f;
constexpr float kKeepAlivePeriodSec = 1.0f;
constexpr float kLanBeaconPeriodSec = 1.5f;
constexpr float kRelayHeartbeatPeriodSec = 5.0f;
constexpr float kRelayAnswerSec = 12.0f;   // three registrations, then say the server is silent
constexpr float kHandshakeRetrySec = 0.5f;
// A host that crashed keeps its room code for 30 seconds, and the next one has to wait for it.
constexpr float kTakeoverRegisterSec = 45.0f;
constexpr float kFollowHostSec = 50.0f;
constexpr std::uint8_t kGlobalSyncTableId = 0xFF;
constexpr std::size_t kMaxChatLogEntries = 200;

std::string sanitize_printable_text(const std::string& in, std::size_t max_len) {
    std::string out;
    out.reserve(std::min(in.size(), max_len));
    for (unsigned char c : in) {
        if (out.size() >= max_len) break;
        if (c < 0x20 || c == 0x7F) continue;
        out.push_back(static_cast<char>(c));
    }
    return out;
}

bool is_safe_level_name(const std::string& level) {
    if (level.empty() || level.size() > 16) return false;
    for (unsigned char c : level) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

bool is_finite_vec3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool is_sane_world_vec3(const Vec3& v) {
    constexpr float kMaxWorldCoord = 500000.0f;
    return is_finite_vec3(v) &&
           std::fabs(v.x) <= kMaxWorldCoord &&
           std::fabs(v.y) <= kMaxWorldCoord &&
           std::fabs(v.z) <= kMaxWorldCoord;
}

bool is_intro_or_menu_level(const std::string& level_code) {
    if (level_code.empty()) return false; // Wait until MainMenu/level is actually active (never interrupt boot/loading)
    std::string u = level_code;
    for (char& c : u) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return u == "MAINMENU" || u == "ST00" || u == "ST01" || u == "TITLE" ||
           u == "START" || u == "MENU" || u == "DEMO" || u.rfind("ST", 0) == 0;
}

float vec3_dist(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Emote lines come from many levels' banks, so load the right one before playing the cue.
static void preload_voice_bank(EngineAdapter& adapter, const std::string& bank) {
    if (bank.empty() || bank == "commonvoice") return;
    adapter.execute_game_lua("if __psycoop_preload_voice_banks then __psycoop_preload_voice_banks('" + bank + "', 1) end");
}

int match_emote_wheel_slot(const std::string& text) {
    for (int i = 0; i < CoopNetworkManager::kEmoteWheelCount; ++i) {
        if (text == CoopNetworkManager::emote_wheel_slot(i).chat_msg) {
            return i;
        }
    }
    if (text == "Over here! Come check this out!") return 0;
    if (text == "Follow me!") return 6;
    if (text == "Nice job!") return 1;
    if (text == "Watch out! Enemy ahead!") return 5;
    if (text == "Ready for the next world!") return 7;
    if (text == "Eh, eh-eh! Eh, eh, eheh!") return 3;
    return -1;
}

void announce_progression_milestones(const SavedProgression& before,
                                     const SavedProgression& after,
                                     const std::string& who,
                                     EngineAdapter& adapter) {
    if (after.psi_rank > before.psi_rank && before.psi_rank >= 1) {
        adapter.play_sound_cue("RankUpPsi");
        adapter.show_hud_message("[multiplayer] " + who + " reached PSI Rank " +
                                 std::to_string(after.psi_rank) + "!");
    }
    const std::uint32_t newly_unlocked = after.unlocked_powers & ~before.unlocked_powers;
    if (newly_unlocked != 0) {
        struct PowerEntry { std::uint32_t flag; const char* name; };
        static constexpr PowerEntry kPowers[] = {
            {kPsiMarksmanship, "PSI Blast (Marksmanship)"},
            {kPsiPyrokinesis,  "Pyrokinesis"},
            {kPsiTelekinesis,  "Telekinesis"},
            {kPsiInvisibility, "Invisibility"},
            {kPsiClairvoyance, "Clairvoyance"},
            {kPsiLevitation,   "Levitation"},
            {kPsiShield,       "PSI Shield"},
            {kPsiConfusion,    "Confusion"},
        };
        for (const auto& p : kPowers) {
            if ((newly_unlocked & p.flag) != 0) {
                adapter.play_sound_cue("Find_PSI");
                adapter.show_hud_message("[multiplayer] " + who + " unlocked " + p.name + "!");
            }
        }
    }
}

} // namespace

namespace {
bool global_flag(const CoopSession& session, const std::string& key, bool fallback) {
    const auto v = session.global_sync_table().get(key);
    return v && std::holds_alternative<bool>(*v) ? std::get<bool>(*v) : fallback;
}

// Home networks, and the ranges Tailscale, Hamachi and Radmin VPN use
bool is_lan_address(const std::string& ip) {
    int a = 0, b = 0;
    if (std::sscanf(ip.c_str(), "%d.%d.", &a, &b) != 2) return false;
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254) ||
           (a == 100 && b >= 64 && b <= 127) || a == 25 || a == 26;
}
} // namespace

bool CoopNetworkManager::start_host(std::uint16_t port, const std::string& display_name) {
    stop();
    if (!transport_.bind(port)) {
        return false;
    }

    if (relay_enabled_ && !psynet_.start(transport_,relay_endpoint_,relay_room_code_,true)) {
        transport_.close();
        return false;
    }
    role_ = NetworkRole::Host;
    connected_ = true;
    local_global_index_ = 0;
    local_name_ = display_name;

    auto& np = session_.network_players()[0];
    np.connected = true;
    np.global_index = 0;
    np.display_name = display_name;
    np.character = local_character_;
    np.is_server_host = true;
    session_.recompute_area_hosts();
    if (dedicated_server_) {
        // Lets clients tell the server's slot apart (they leave it out of lists and joins)
        session_.global_sync_table().set("dedicatedServer", true);
    }

    const bool is_coop = (gamemode_.empty() || gamemode_ == "coop");
    loaded_from_save_ = false;
    story_save_ours_ = false;
    last_story_save_ = told_story_save_ = StorySave::NotStarted;
    story_saved_at_ = 0;
    story_intro_played_ = false;
    set_story_start(StoryStart::None);
    session_.global_sync_table().set("storyLevel", std::string());

    if (is_coop) {
        // Co-op Campaign respects natural Psychonauts area gating unless Free-Roam Override is enabled!
        if (!coop_save_slot_.empty()) {
            const auto dir = coop_saves_dir_.empty() ? CoopSaveStore::default_saves_dir() : coop_saves_dir_;
            CoopSaveData loaded{};
            if (CoopSaveStore::load(dir, coop_save_slot_, loaded)) {
                loaded_from_save_ = true;
                story_save_ours_ = true;
                story_saved_at_ = loaded.saved_at_epoch;
                saved_ = loaded.progression;
                if (!loaded.last_level.empty() && is_safe_level_name(loaded.last_level)) {
                    start_level_ = loaded.last_level;
                }
                for (const auto& [lvl, ent_name] : loaded.collected_entities) {
                    EntityState es{};
                    es.entity_id = hash_entity_name(ent_name);
                    es.level_code = lvl;
                    es.flags = kEntityCollected;
                    es.revision = 1;
                    es.entity_name = ent_name;
                    entity_store_.apply(es);
                }
                for (auto ev : loaded.world_events) {
                    if (!sanitize_world_event(ev)) continue;
                    const std::string dkey = world_event_dedup_key(ev);
                    if (world_events_.find(dkey) == world_events_.end()) {
                        world_event_order_.push_back(dkey);
                    }
                    world_events_[dkey] = std::move(ev);
                }
            } else if (CoopSaveStore::exists(dir, coop_save_slot_)) {
                last_story_save_ = StorySave::SlotTaken; // it can't be read, and it won't be saved over
            }
        }
        if (!free_roam_override_) {
            hub_warp_portal_ = false;
            if (!loaded_from_save_) {
                start_level_ = kStoryStartLevel;
            }
        } else {
            hub_warp_portal_ = true;
        }
    } else {
        // Party / Competitive modes automatically unlock ALL 8 PSI powers, key items, and ALL 48 maps + Hub Warp Portal!
        unlock_all_powers_ = true;
        unlock_all_items_ = true;
        hub_warp_portal_ = true;
        keep_cutscenes_ = false;
    }

    session_.global_sync_table().set("gamemode", gamemode_);
    session_.global_sync_table().set("keep_cutscenes", keep_cutscenes_);
    session_.global_sync_table().set("unlock_all_powers", unlock_all_powers_);
    session_.global_sync_table().set("unlock_all_items", unlock_all_items_);
    session_.global_sync_table().set("player_collision", player_collision_);
    session_.global_sync_table().set("friendly_fire", friendly_fire_);
    session_.global_sync_table().set("enemy_damage_pct", static_cast<std::int64_t>(enemy_damage_pct_));
    session_.global_sync_table().set("enemy_health_pct", static_cast<std::int64_t>(enemy_health_pct_));
    session_.global_sync_table().set("enemy_speed_pct", static_cast<std::int64_t>(enemy_speed_pct_));
    session_.global_sync_table().set("gravity_pct", static_cast<std::int64_t>(gravity_pct_));
    session_.global_sync_table().set("player_speed_pct", static_cast<std::int64_t>(player_speed_pct_));
    session_.global_sync_table().set("player_scale_pct", static_cast<std::int64_t>(player_scale_pct_));
    session_.global_sync_table().set("one_hit_ko", one_hit_ko_);
    session_.global_sync_table().set("enemies_attack", enemies_attack_);
    session_.global_sync_table().set("attack_passive_animals", attack_passive_animals_);
    session_.global_sync_table().set("peaceful_aggressive_animals", peaceful_aggressive_animals_);
    for (std::size_t i = 0; i < kSharedOptionCount; ++i) {
        session_.global_sync_table().set(shared_options()[i].key, shared_options_[i]);
    }
    session_.global_sync_table().set("coop_revive", coop_revive_);
    session_.global_sync_table().set("host_migration", host_migration_);
    session_.global_sync_table().set("rulesPopup", rules_popup_);
    session_.global_sync_table().set("rulesShown", std::int64_t{0});
    session_.global_sync_table().set("roomName", server_name_);
    session_.global_sync_table().set("roomPublic", public_listing_);
    session_.global_sync_table().set("shared_healing", shared_healing_);
    session_.global_sync_table().set("free_roam_override", free_roam_override_);
    session_.global_sync_table().set("hub_warp_portal", hub_warp_portal_);
    if (unlock_all_powers_) {
        saved_.unlocked_powers |= kPsiAll;
    }
    if (lan_broadcast_enabled_ && !relay_enabled_) {
        lan_discovery_.open_broadcaster();
        lan_beacon_accum_ = kLanBeaconPeriodSec; // Broadcast immediately on first tick
    }
    if (relay_enabled_) {
        relay_heartbeat_accum_ = kRelayHeartbeatPeriodSec;
        send_relay_register();
    }
    return true;
}

void CoopNetworkManager::set_unlock_all_powers(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    unlock_all_powers_ = enabled;
    session_.global_sync_table().set("unlock_all_powers", unlock_all_powers_);
    if (unlock_all_powers_) {
        saved_.unlocked_powers |= kPsiAll;
        publish_saved_progression(saved_);
        if (adapter) {
            adapter->apply_saved_progression(saved_);
            adapter->play_sound_cue("RankUpPsi");
            adapter->show_hud_message("[multiplayer] Server Rule: All 8 PSI Powers unlocked for everyone!");
        }
        send_chat("All 8 PSI Powers are now UNLOCKED for everyone in the server!");
    } else {
        if (adapter) {
            adapter->play_sound_cue("MenuPopup");
            adapter->show_hud_message("[multiplayer] Server Rule: PSI Powers switched back to progression mode.");
        }
        send_chat("Server Rule: PSI Powers switched back to normal progression mode.");
    }
}

bool CoopNetworkManager::unlock_all_items() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("unlock_all_items");
        if (v && std::holds_alternative<bool>(*v)) {
            return std::get<bool>(*v);
        }
    }
    return unlock_all_items_;
}

void CoopNetworkManager::set_unlock_all_items(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    unlock_all_items_ = enabled;
    session_.global_sync_table().set("unlock_all_items", unlock_all_items_);
    if (adapter) {
        adapter->set_unlock_all_items(unlock_all_items_);
        adapter->set_unlock_cu_doors(are_all_areas_unlocked() || unlock_all_items_);
        adapter->play_sound_cue(unlock_all_items_ ? "Find_PSI" : "MenuPopup");
        adapter->show_hud_message(
            unlock_all_items_
                ? "[multiplayer] Server Rule: All Key Items & Collective Unconscious doors unlocked!"
                : "[multiplayer] Server Rule: Key Items switched back to progression mode.");
    }
    send_chat(unlock_all_items_
                  ? "All Key Items (Brainer, Smelling Salts, Cobweb Duster, Dowsing Rod, Dream Fluff, Mental Magnet, Bacon) are now UNLOCKED for everyone!"
                  : "Server Rule: Key Items switched back to normal progression mode.");
}

bool CoopNetworkManager::player_collision() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("player_collision");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return player_collision_;
}

void CoopNetworkManager::set_player_collision(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    player_collision_ = enabled;
    session_.global_sync_table().set("player_collision", player_collision_);
    if (adapter) {
        adapter->set_player_collision(player_collision_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(player_collision_
                                      ? "[multiplayer] Player Collision: ON (players bump & block each other)"
                                      : "[multiplayer] Player Collision: OFF (players pass through each other)");
    }
    send_chat(player_collision_ ? "Player-to-Player Collision is now ON!"
                                : "Player-to-Player Collision is now OFF.");
}

bool CoopNetworkManager::friendly_fire() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("friendly_fire");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return friendly_fire_;
}

void CoopNetworkManager::set_friendly_fire(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    friendly_fire_ = enabled;
    session_.global_sync_table().set("friendly_fire", friendly_fire_);
    if (adapter) {
        adapter->set_friendly_fire(friendly_fire_);
        adapter->play_sound_cue(friendly_fire_ ? "AlertDefault" : "MenuPopup");
        adapter->show_hud_message(friendly_fire_
                                      ? "[multiplayer] Friendly Fire (PvP): ON (melee & PSI powers hurt teammates!)"
                                      : "[multiplayer] Friendly Fire (PvP): OFF (teammates cannot damage each other)");
    }
    send_chat(friendly_fire_ ? "Friendly Fire (PvP) is now ON! Watch out for punches and PSI Blasts!"
                             : "Friendly Fire (PvP) is now OFF.");
}

int CoopNetworkManager::enemy_damage_pct() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("enemy_damage_pct");
        if (v && std::holds_alternative<std::int64_t>(*v)) {
            return static_cast<int>(std::clamp<std::int64_t>(std::get<std::int64_t>(*v), 0, 400));
        }
    }
    return enemy_damage_pct_;
}

int CoopNetworkManager::enemy_health_pct() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("enemy_health_pct");
        if (v && std::holds_alternative<std::int64_t>(*v)) {
            return static_cast<int>(std::clamp<std::int64_t>(std::get<std::int64_t>(*v), 50, 500));
        }
    }
    return enemy_health_pct_;
}

int CoopNetworkManager::enemy_speed_pct() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("enemy_speed_pct");
        if (v && std::holds_alternative<std::int64_t>(*v)) {
            return static_cast<int>(std::clamp<std::int64_t>(std::get<std::int64_t>(*v), 50, 250));
        }
    }
    return enemy_speed_pct_;
}

void CoopNetworkManager::set_enemy_difficulty(int damage_pct, int health_pct, int speed_pct, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    enemy_damage_pct_ = std::clamp(damage_pct, 0, 400);
    enemy_health_pct_ = std::clamp(health_pct, 50, 500);
    enemy_speed_pct_ = std::clamp(speed_pct, 50, 250);
    session_.global_sync_table().set("enemy_damage_pct", static_cast<std::int64_t>(enemy_damage_pct_));
    session_.global_sync_table().set("enemy_health_pct", static_cast<std::int64_t>(enemy_health_pct_));
    session_.global_sync_table().set("enemy_speed_pct", static_cast<std::int64_t>(enemy_speed_pct_));
    const std::string summary = "Enemy Difficulty: DMG " + std::to_string(enemy_damage_pct_) +
                                "% | HP " + std::to_string(enemy_health_pct_) +
                                "% | SPD " + std::to_string(enemy_speed_pct_) + "%";
    if (adapter) {
        adapter->set_enemy_difficulty(enemy_damage_pct_, enemy_health_pct_, enemy_speed_pct_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

int CoopNetworkManager::gravity_pct() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("gravity_pct");
        if (v && std::holds_alternative<std::int64_t>(*v)) {
            return static_cast<int>(std::clamp<std::int64_t>(std::get<std::int64_t>(*v), 25, 200));
        }
    }
    return gravity_pct_;
}

int CoopNetworkManager::player_speed_pct() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("player_speed_pct");
        if (v && std::holds_alternative<std::int64_t>(*v)) {
            return static_cast<int>(std::clamp<std::int64_t>(std::get<std::int64_t>(*v), 50, 250));
        }
    }
    return player_speed_pct_;
}

void CoopNetworkManager::set_physics_modifiers(int gravity_pct, int player_speed_pct, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    gravity_pct_ = std::clamp(gravity_pct, 25, 200);
    player_speed_pct_ = std::clamp(player_speed_pct, 50, 250);
    session_.global_sync_table().set("gravity_pct", static_cast<std::int64_t>(gravity_pct_));
    session_.global_sync_table().set("player_speed_pct", static_cast<std::int64_t>(player_speed_pct_));
    std::string grav_tag = std::to_string(gravity_pct_) + "%";
    if (gravity_pct_ == 50) grav_tag = "50% (Moon)";
    else if (gravity_pct_ == 100) grav_tag = "100% (Normal)";
    std::string spd_tag = std::to_string(player_speed_pct_) + "%";
    if (player_speed_pct_ == 150) spd_tag = "150% (Turbo)";
    else if (player_speed_pct_ == 100) spd_tag = "100% (Normal)";
    const std::string summary = "Physics Modifiers: Gravity " + grav_tag + " | Player Speed " + spd_tag;
    if (adapter) {
        adapter->set_physics_modifiers(gravity_pct_, player_speed_pct_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

int CoopNetworkManager::player_scale_pct() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("player_scale_pct");
        if (v && std::holds_alternative<std::int64_t>(*v)) {
            return static_cast<int>(std::clamp<std::int64_t>(std::get<std::int64_t>(*v), 50, 175));
        }
    }
    return player_scale_pct_;
}

void CoopNetworkManager::set_player_scale_pct(int scale_pct, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    player_scale_pct_ = std::clamp(scale_pct, 50, 175);
    session_.global_sync_table().set("player_scale_pct", static_cast<std::int64_t>(player_scale_pct_));
    std::string tag = std::to_string(player_scale_pct_) + "%";
    if (player_scale_pct_ <= 60) tag += " (Tiny)";
    else if (player_scale_pct_ < 95) tag += " (Small)";
    else if (player_scale_pct_ == 100) tag += " (Normal)";
    else if (player_scale_pct_ >= 150) tag += " (Giant)";
    else tag += " (Big)";
    const std::string summary = "Character Scale: " + tag;
    if (adapter) {
        adapter->set_player_scale(player_scale_pct_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

bool CoopNetworkManager::one_hit_ko() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("one_hit_ko");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return one_hit_ko_;
}

void CoopNetworkManager::set_one_hit_ko(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    one_hit_ko_ = enabled;
    session_.global_sync_table().set("one_hit_ko", one_hit_ko_);
    session_.global_sync_table().set("enemies_attack", enemies_attack_);
    const std::string summary = one_hit_ko_
        ? "One-Hit KO Mode: ON (any enemy or PvP hit is an instant KO!)"
        : "One-Hit KO Mode: OFF (normal health restored)";
    if (adapter) {
        adapter->set_one_hit_ko(one_hit_ko_);
        adapter->play_sound_cue(one_hit_ko_ ? "AlertDefault" : "MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

bool CoopNetworkManager::enemies_attack() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("enemies_attack");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return enemies_attack_;
}

void CoopNetworkManager::set_enemies_attack(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    enemies_attack_ = enabled;
    session_.global_sync_table().set("enemies_attack", enemies_attack_);
    const std::string summary = enemies_attack_
        ? "Enemies Attack: ON (Enemies & bosses attack normally)"
        : "Peaceful Mode: ON (Enemies will not attack or damage players!)";
    if (adapter) {
        adapter->set_enemies_attack(enemies_attack_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

bool CoopNetworkManager::attack_passive_animals() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("attack_passive_animals");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return attack_passive_animals_;
}

void CoopNetworkManager::set_attack_passive_animals(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    attack_passive_animals_ = enabled;
    session_.global_sync_table().set("attack_passive_animals", attack_passive_animals_);
    const std::string summary = attack_passive_animals_
        ? "Attack Passive Animals: ON (Squirrels, birds & bunnies can be attacked normally)"
        : "Protect Passive Animals: ON (Non-aggressive animals cannot be attacked or harmed!)";
    if (adapter) {
        adapter->set_wildlife_rules(attack_passive_animals_, peaceful_aggressive_animals_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

bool CoopNetworkManager::peaceful_aggressive_animals() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("peaceful_aggressive_animals");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return peaceful_aggressive_animals_;
}

void CoopNetworkManager::set_peaceful_aggressive_animals(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    peaceful_aggressive_animals_ = enabled;
    session_.global_sync_table().set("peaceful_aggressive_animals", peaceful_aggressive_animals_);
    const std::string summary = peaceful_aggressive_animals_
        ? "Peaceful Aggressive Animals: ON (Bears, cougars & rats won't attack and cannot be attacked!)"
        : "Peaceful Aggressive Animals: OFF (Aggressive wildlife behaves normally)";
    if (adapter) {
        adapter->set_wildlife_rules(attack_passive_animals_, peaceful_aggressive_animals_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

bool CoopNetworkManager::shared_option(std::size_t index) const {
    if (index >= kSharedOptionCount) return false;
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get(shared_options()[index].key);
        return v && std::holds_alternative<bool>(*v) && std::get<bool>(*v);
    }
    return shared_options_[index];
}

void CoopNetworkManager::set_shared_option(std::size_t index, bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host || index >= kSharedOptionCount) return;
    const auto& option = shared_options()[index];
    shared_options_[index] = enabled;
    session_.global_sync_table().set(option.key, enabled);
    const std::string summary = std::string(option.label) + (enabled ? ": ON" : ": OFF");
    if (adapter) {
        adapter->set_shared_tweaks(shared_tweak_list());
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] " + summary);
    }
    send_chat(summary);
}

std::string CoopNetworkManager::shared_tweak_list() const {
    std::string out;
    if (peaceful_aggressive_animals()) out += ",peaceful_predators";
    if (!attack_passive_animals()) out += ",protect_animals";
    if (!enemies_attack()) out += ",calm_predators";
    for (std::size_t i = 0; i < kSharedOptionCount; ++i) {
        if (shared_option(i)) out += std::string(",") + shared_options()[i].tweak;
    }
    return out.empty() ? out : out + ",";
}

void CoopNetworkManager::start_countdown(int seconds, EngineAdapter* /*adapter*/) {
    if (role_ != NetworkRole::Host) return;
    const int sec = std::clamp(seconds, 3, 10);
    countdown_active_ = true;
    countdown_remaining_sec_ = static_cast<float>(sec);
    countdown_go_hold_sec_ = 0.0f;
    last_published_countdown_ = sec;
    session_.global_sync_table().set("countdownSec", static_cast<std::int64_t>(sec));
    send_chat("Psychic Countdown started: " + std::to_string(sec) + "s... Get ready!");
}

int CoopNetworkManager::countdown_seconds_left() const {
    const auto v = session_.global_sync_table().get("countdownSec");
    if (v && std::holds_alternative<std::int64_t>(*v)) {
        return static_cast<int>(std::get<std::int64_t>(*v));
    }
    return -1;
}

bool CoopNetworkManager::host_migration() const {
    if (role_ == NetworkRole::Client) return global_flag(session_, "host_migration", false);
    return host_migration_;
}

void CoopNetworkManager::set_host_migration(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    host_migration_ = enabled;
    session_.global_sync_table().set("host_migration", host_migration_);
    choose_next_host();
    if (adapter) {
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(host_migration_ ? "[multiplayer] If you leave, another player becomes the host."
                                                  : "[multiplayer] If you leave, the game ends for everyone.");
    }
}

bool CoopNetworkManager::rules_popup() const {
    if (role_ == NetworkRole::Client) return global_flag(session_, "rulesPopup", false);
    return rules_popup_;
}

void CoopNetworkManager::set_rules_popup(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    rules_popup_ = enabled;
    session_.global_sync_table().set("rulesPopup", rules_popup_);
    if (adapter) {
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(rules_popup_ ? "[multiplayer] Players see the rules when they join or the rules change."
                                               : "[multiplayer] The rules pop-up is off. Players can still read them with /rules.");
    }
}

void CoopNetworkManager::show_rules_to_everyone() {
    if (role_ != NetworkRole::Host) return;
    session_.global_sync_table().set("rulesShown", rules_shown() + 1);
}

std::int64_t CoopNetworkManager::rules_shown() const {
    const auto v = session_.global_sync_table().get("rulesShown");
    return v && std::holds_alternative<std::int64_t>(*v) ? std::get<std::int64_t>(*v) : 0;
}

// The host says who's next, so everyone agrees when it's gone. On a LAN it also gives that player's
// address, which the others don't know. Internet games by IP can't move, since only the old host was reachable.
void CoopNetworkManager::choose_next_host() {
    if (role_ != NetworkRole::Host) return;
    std::int64_t next = -1;
    std::string address;
    const auto& players = session_.network_players();
    if (host_migration_ && !dedicated_server()) {
        int guests = 0;
        for (std::uint8_t i = 1; i < kMaxPlayers; ++i) guests += players[i].connected ? 1 : 0;
        for (std::uint8_t i = 1; i < kMaxPlayers && next < 0; ++i) {
            if (!players[i].connected) continue;
            if (relay_enabled_) {
                const auto key = session_.player_sync_table(i).get("hostKey");
                if (key && std::holds_alternative<std::string>(*key) && std::get<std::string>(*key).size() == 16) next = i;
                continue;
            }
            const Endpoint& ep = peer_endpoints_[i];
            const bool this_pc = ep.ip.rfind("127.", 0) == 0;
            bool all_here = this_pc;
            for (std::uint8_t j = 1; j < kMaxPlayers && all_here; ++j) {
                if (players[j].connected && peer_endpoints_[j].ip.rfind("127.", 0) != 0) all_here = false;
            }
            if (guests > 1 && !(this_pc ? all_here : is_lan_address(ep.ip))) continue;
            next = i;
            address = ep.ip + ":" + std::to_string(ep.port);
        }
    }
    session_.global_sync_table().set("nextHost", next);
    session_.global_sync_table().set("nextHostAt", address);
}

bool CoopNetworkManager::move_to_next_host(EngineAdapter& adapter) {
    if (role_ != NetworkRole::Client || following_host_ || !host_migration()) return false;
    const auto& globals = session_.global_sync_table();
    const auto slot = globals.get("nextHost");
    if (!slot || !std::holds_alternative<std::int64_t>(*slot)) return false;
    const std::int64_t next = std::get<std::int64_t>(*slot);
    if (next < 1 || next >= static_cast<std::int64_t>(kMaxPlayers)) return false;

    std::string key;
    Endpoint address;
    if (next != local_global_index_) {
        if (relay_enabled_) {
            const auto v = session_.player_sync_table(static_cast<std::size_t>(next)).get("hostKey");
            if (!v || !std::holds_alternative<std::string>(*v) || std::get<std::string>(*v).size() != 16) return false;
            key = std::get<std::string>(*v);
        } else {
            const auto v = globals.get("nextHostAt");
            if (!v || !std::holds_alternative<std::string>(*v)) return false;
            const std::string& at = std::get<std::string>(*v);
            const auto colon = at.rfind(':');
            if (colon == std::string::npos) return false;
            address.ip = at.substr(0, colon);
            const int port = std::atoi(at.c_str() + colon + 1);
            if (port <= 0 || port > 65535 || UdpTransport::resolve_ipv4(address.ip) != address.ip) return false;
            address.port = static_cast<std::uint16_t>(port);
        }
    }

    stop_spectate(&adapter, false);
    for (std::size_t i = 0; i < kMaxPlayers; ++i) {
        if (spawned_puppets_[i]) adapter.despawn_remote_puppet(static_cast<std::uint8_t>(i));
        spawned_puppets_[i] = false;
        interpolators_[i].reset();
        latest_states_[i] = PlayerState{};
        adapter.clear_world_portal(static_cast<std::uint8_t>(i));
    }
    adapter.set_local_controls_paused(false);
    adapter.set_sky_drop_mode(false);
    adapter.play_sound_cue("AlertDefault");
    if (next == local_global_index_) {
        become_host(adapter);
        return true;
    }

    const std::string name = session_.network_players()[static_cast<std::size_t>(next)].display_name;
    for (auto& p : session_.network_players()) {
        p.connected = false;
        p.is_area_host = false;
    }
    connected_ = false;
    following_host_ = true;
    host_reconnecting_ = true;
    host_reconnect_elapsed_sec_ = 0.0f;
    handshake_retry_accum_ = 0.0f;
    relay_notfound_warned_ = true;   // the room is gone for a moment, which isn't worth a message
    new_client_nonce();
    adapter.show_hud_message("[multiplayer] The host left. Joining " + name + ", who's hosting now...");
    if (relay_enabled_) {
        relay_host_pin_ = key;
        relay_peer_resolved_ = false;
        psynet_.start(transport_, relay_endpoint_, relay_room_code_, false, relay_host_pin_);
    } else {
        host_endpoint_ = address;
        send_handshake_hello();
    }
    return true;
}

// Keeps what the last host shared as this player's own rules.
void CoopNetworkManager::adopt_host_rules() {
    const auto flag = [&](const char* key, bool& value) { value = global_flag(session_, key, value); };
    const auto percent = [&](const char* key, int& value) {
        const auto v = session_.global_sync_table().get(key);
        if (v && std::holds_alternative<std::int64_t>(*v)) {
            value = static_cast<int>(std::clamp<std::int64_t>(std::get<std::int64_t>(*v), 0, 500));
        }
    };
    const auto text = [&](const char* key) {
        const auto v = session_.global_sync_table().get(key);
        return v && std::holds_alternative<std::string>(*v) ? std::get<std::string>(*v) : std::string();
    };
    gamemode_ = text("gamemode").empty() ? "coop" : text("gamemode");
    flag("keep_cutscenes", keep_cutscenes_);
    flag("unlock_all_powers", unlock_all_powers_);
    flag("unlock_all_items", unlock_all_items_);
    flag("player_collision", player_collision_);
    flag("friendly_fire", friendly_fire_);
    percent("enemy_damage_pct", enemy_damage_pct_);
    percent("enemy_health_pct", enemy_health_pct_);
    percent("enemy_speed_pct", enemy_speed_pct_);
    percent("gravity_pct", gravity_pct_);
    percent("player_speed_pct", player_speed_pct_);
    percent("player_scale_pct", player_scale_pct_);
    flag("one_hit_ko", one_hit_ko_);
    flag("enemies_attack", enemies_attack_);
    flag("attack_passive_animals", attack_passive_animals_);
    flag("peaceful_aggressive_animals", peaceful_aggressive_animals_);
    for (std::size_t i = 0; i < kSharedOptionCount; ++i) {
        shared_options_[i] = global_flag(session_, shared_options()[i].key, shared_options_[i]);
    }
    flag("coop_revive", coop_revive_);
    flag("shared_healing", shared_healing_);
    flag("free_roam_override", free_roam_override_);
    flag("hub_warp_portal", hub_warp_portal_);
    host_migration_ = true;
    rules_popup_ = global_flag(session_, "rulesPopup", rules_popup_);
    server_name_ = sanitize_printable_text(text("roomName"), 48);
    for (char& c : server_name_) if (c == '|') c = '-';
    public_listing_ = global_flag(session_, "roomPublic", false);
}

// The host is always slot 0, so this player moves there and the others join again.
void CoopNetworkManager::become_host(EngineAdapter& adapter) {
    auto& players = session_.network_players();
    const std::uint8_t old_slot = local_global_index_;
    former_players_.clear();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!players[i].display_name.empty() && session_.player_sync_table(i).size() > 0) {
            former_players_.push_back({players[i].display_name, session_.player_sync_table(i)});
        }
    }
    NetworkPlayer me = players[old_slot];
    const SyncTable mine = session_.player_sync_table(old_slot);
    adopt_host_rules();

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        players[i] = NetworkPlayer{};
        players[i].global_index = i;
        session_.player_sync_table(i).clear();
        session_.global_sync_table().set("portal_" + std::to_string(i), std::string());
    }
    me.connected = true;
    me.global_index = 0;
    me.is_server_host = true;
    me.character = local_character_;
    me.ping_ms = 0;
    if (me.display_name.empty()) me.display_name = local_name_;
    players[0] = me;
    for (const auto& change : mine.snapshot_all()) {
        if (change.key != "hostKey") session_.player_sync_table(0).set(change.key, change.value);
    }
    for (const char* key : {"serverLevel", "customModes"}) {
        if (session_.global_sync_table().get(key)) session_.global_sync_table().set(key, std::string());
    }

    role_ = NetworkRole::Host;
    connected_ = true;
    local_global_index_ = 0;
    host_reconnecting_ = false;
    host_reconnect_elapsed_sec_ = 0.0f;
    following_host_ = false;
    dedicated_server_ = false;
    lobby_locked_ = false;
    client_joined_host_level_ = true;
    intro_warp_sent_ = true;
    // The story save belongs to the last host. /save starts one here, and won't write over another.
    coop_save_slot_.clear();
    loaded_from_save_ = false;
    story_save_ours_ = false;
    last_story_save_ = told_story_save_ = StorySave::NotStarted;
    story_saved_at_ = 0;
    story_intro_played_ = true;
    story_countdown_ = false;
    story_start_now_ = false;
    for (auto& channel : channels_) channel.reset();
    for (auto& queue : legacy_pending_) queue.clear();
    legacy_overflow_.fill(false);
    peer_endpoints_.fill(Endpoint{});
    peer_client_nonces_.fill(0);
    peer_last_heard_sec_.fill(elapsed_sec_);
    world_event_budget_.fill({});
    combat_event_budget_.fill({});
    collect_budget_.fill({});
    flood_budget_.fill({});
    countdown_active_ = false;
    last_published_countdown_ = -1;
    session_.global_sync_table().set("countdownSec", static_cast<std::int64_t>(-1));
    session_.recompute_area_hosts();
    took_over_ = true;
    ++takeovers_;
    takeover_wait_sec_ = 0.0f;
    next_host_accum_ = 1.0f;

    adapter.show_hud_message("[multiplayer] The host left, so you're hosting now. The others are joining you.");
    if (relay_enabled_) {
        ice_active_ = false;
        relay_registered_ = false;
        relay_peer_resolved_ = false;
        psynet_.start(transport_, relay_endpoint_, relay_room_code_, true);
        relay_heartbeat_accum_ = 0.0f;
        send_relay_register();
    } else if (lan_broadcast_enabled_) {
        lan_discovery_.open_broadcaster();
        lan_beacon_accum_ = kLanBeaconPeriodSec;
    }
    choose_next_host();
}

bool CoopNetworkManager::coop_revive() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("coop_revive");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return coop_revive_;
}

void CoopNetworkManager::set_coop_revive(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    coop_revive_ = enabled;
    session_.global_sync_table().set("coop_revive", coop_revive_);
    if (adapter) {
        adapter->set_coop_revive(coop_revive_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(coop_revive_
                                      ? "[multiplayer] Co-op Psychic Revive: ON (teammates can rescue downed players)"
                                      : "[multiplayer] Co-op Psychic Revive: OFF (standard respawn on KO)");
    }
    send_chat(coop_revive_ ? "Co-op Psychic Revive is now ON! Walk near downed teammates to rescue them."
                           : "Co-op Psychic Revive is now OFF.");
}

bool CoopNetworkManager::shared_healing() const {
    if (role_ == NetworkRole::Client) {
        const auto v = session_.global_sync_table().get("shared_healing");
        if (v && std::holds_alternative<bool>(*v)) return std::get<bool>(*v);
    }
    return shared_healing_;
}

void CoopNetworkManager::set_shared_healing(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    shared_healing_ = enabled;
    session_.global_sync_table().set("shared_healing", shared_healing_);
    if (adapter) {
        adapter->set_shared_healing(shared_healing_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(shared_healing_
                                      ? "[multiplayer] Shared Co-op Healing: ON (health pickups share +1 HP with nearby teammates)"
                                      : "[multiplayer] Shared Co-op Healing: OFF");
    }
    send_chat(shared_healing_ ? "Shared Co-op Healing is now ON!"
                              : "Shared Co-op Healing is now OFF.");
}

bool CoopNetworkManager::scenes_play() const {
    if (story_waiting()) return false;   // whatever the rule says
    const auto mode = session_.global_sync_table().get("gamemode");
    return keep_cutscenes_ || (mode && std::holds_alternative<std::string>(*mode) && std::get<std::string>(*mode) == "boss_rush");
}

void CoopNetworkManager::set_keep_cutscenes(bool keep, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    keep_cutscenes_ = keep;
    session_.global_sync_table().set("keep_cutscenes", keep_cutscenes_);
    if (adapter) {
        scenes_sent_ = scenes_play();
        adapter->set_cutscenes_enabled(scenes_sent_);
    }
    send_chat(keep_cutscenes_ ? "Story Co-op cutscenes enabled."
              : scenes_play() ? "Cutscene skipping enabled, but Boss Rush still plays its scenes."
                              : "Open-World cutscene skipping enabled.");
}

void CoopNetworkManager::set_hub_warp_portal(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    hub_warp_portal_ = enabled;
    session_.global_sync_table().set("hub_warp_portal", hub_warp_portal_);
    if (adapter) {
        adapter->set_hub_portal_enabled(hub_warp_portal_);
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(hub_warp_portal_
                                      ? "[multiplayer] Hub Psychic Warp Portal ENABLED in Main Campgrounds."
                                      : "[multiplayer] Hub Psychic Warp Portal DISABLED.");
    }
    send_chat(hub_warp_portal_
                  ? "Host enabled the Hub Psychic Warp Portal in Main Campgrounds!"
                  : "Host disabled the Hub Psychic Warp Portal.");
}

bool CoopNetworkManager::is_coop_gated() const {
    std::string mode = gamemode_;
    if (auto mv = session_.global_sync_table().get("gamemode");
        mv && std::holds_alternative<std::string>(*mv)) {
        mode = std::get<std::string>(*mv);
    }
    const bool is_coop = (mode.empty() || mode == "coop");
    if (!is_coop) return false;
    if (auto fv = session_.global_sync_table().get("free_roam_override");
        fv && std::holds_alternative<bool>(*fv)) {
        return !std::get<bool>(*fv);
    }
    return !free_roam_override_;
}

void CoopNetworkManager::set_free_roam_override(bool enabled, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) return;
    free_roam_override_ = enabled;
    session_.global_sync_table().set("free_roam_override", free_roam_override_);
    if (gamemode_.empty() || gamemode_ == "coop") {
        hub_warp_portal_ = free_roam_override_;
        session_.global_sync_table().set("hub_warp_portal", hub_warp_portal_);
        if (adapter) {
            adapter->set_hub_portal_enabled(hub_warp_portal_);
        }
    }
    if (adapter) {
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(free_roam_override_
                                      ? "[multiplayer] Co-op Free-Roam Override ON: All 48 levels & Hub Warp Portal unlocked!"
                                      : "[multiplayer] Co-op Gated Mode ON: Areas unlock through normal campaign progression.");
    }
    send_chat(free_roam_override_
                  ? "Host unlocked Co-op Free-Roam Override (All 48 levels & Hub Warp Portal enabled)!"
                  : "Host switched Co-op back to Gated Campaign Progression.");
}

CoopNetworkManager::StorySave CoopNetworkManager::write_story(bool asked) {
    std::string active_mode = gamemode_;
    if (auto mv = session_.global_sync_table().get("gamemode");
        mv && std::holds_alternative<std::string>(*mv)) {
        active_mode = std::get<std::string>(*mv);
    }
    if (role_ != NetworkRole::Host || (!active_mode.empty() && active_mode != "coop")) return StorySave::NoStory;
    if (story_waiting() || !story_pending_level_.empty()) return StorySave::NotStarted;
    if (coop_save_slot_.empty()) return StorySave::NoSlot;
    const auto dir = coop_saves_dir_.empty() ? CoopSaveStore::default_saves_dir() : coop_saves_dir_;
    // The story in this slot was never loaded: the session started in another mode or with no slot,
    // or the file can't be read. Saving would wipe it.
    if (!story_save_ours_ && CoopSaveStore::exists(dir, coop_save_slot_)) return StorySave::SlotTaken;
    if (!asked && last_played_level_.empty() && !loaded_from_save_) return StorySave::NotStarted;
    CoopSaveData data{};
    data.slot_id = coop_save_slot_;
    data.saved_at_epoch = CoopSaveStore::now_epoch();
    // Not the menu: the host may be on the way out
    data.last_level = !last_played_level_.empty()
                          ? last_played_level_
                          : (start_level_.empty() ? std::string("CAMA") : start_level_);
    data.progression = saved_;
    data.collected_entities = entity_store_.list_all_collected();
    data.world_events.reserve(world_event_order_.size());
    for (const auto& dkey : world_event_order_) {
        auto it = world_events_.find(dkey);
        if (it != world_events_.end()) {
            data.world_events.push_back(it->second);
        }
    }
    if (!CoopSaveStore::save(dir, data)) return StorySave::Failed;
    story_save_ours_ = true;
    story_saved_at_ = data.saved_at_epoch;
    story_unsaved_sec_ = 0.0f;
    return StorySave::Saved;
}

bool CoopNetworkManager::save_coop_progress(EngineAdapter* adapter, bool silent) {
    if (silent) {
        last_story_save_ = write_story(false);
        return last_story_save_ == StorySave::Saved;
    }
    const auto say = [&](bool good, const std::string& message) {
        if (!adapter) return;
        adapter->play_sound_cue(good ? "MenuPopup" : "Negative_no_beep");
        adapter->show_hud_message("[multiplayer] " + message);
    };
    if (role_ != NetworkRole::Host) {
        say(false, "Only the host can save the story.");
        return false;
    }
    const std::string wanted = coop_save_slot_;
    StorySave result = write_story(true);
    if (result == StorySave::NoSlot || result == StorySave::SlotTaken) {
        const auto dir = coop_saves_dir_.empty() ? CoopSaveStore::default_saves_dir() : coop_saves_dir_;
        const std::string empty = CoopSaveStore::empty_slot(dir);
        if (empty.empty()) {
            last_story_save_ = result;
            say(false, "Erase one in the main menu: Host a Game, Play Co-op");
            say(false, "Not saved. Every slot has a story.");
            return false;
        }
        coop_save_slot_ = empty;
        story_save_ours_ = false;
        result = write_story(true);
    }
    last_story_save_ = result;
    const std::string slot = CoopSaveStore::slot_name(coop_save_slot_);
    if (result == StorySave::NoStory) {
        say(false, "Only Co-op Campaign has a story to save.");
    } else if (result == StorySave::NotStarted) {
        say(false, "The story hasn't started yet.");
    } else if (result != StorySave::Saved) {
        say(false, "Couldn't save the story in " + slot + ".");
    } else if (!wanted.empty() && wanted != coop_save_slot_) {
        say(true, "Story saved in " + slot + ". " + CoopSaveStore::slot_name(wanted) + " has another.");
    } else {
        say(true, "Story saved in " + slot + ".");
    }
    return result == StorySave::Saved;
}

// On arriving in an area: what the host should know about the save that just happened, or didn't
void CoopNetworkManager::tell_story_save(StorySave result, EngineAdapter& adapter) {
    if (role_ != NetworkRole::Host || dedicated_server_) return;
    // Short lines, because the feed cuts long ones
#if defined(__APPLE__)
    const std::string how = "OPT+2, Save the Story";
#else
    const std::string how = "F2, Save the Story";
#endif
    const auto say = [&](const std::string& message) { adapter.show_hud_message("[multiplayer] " + message); };
    const std::string slot = CoopSaveStore::slot_name(coop_save_slot_);
    const bool again = result == told_story_save_;
    if (result == StorySave::Saved) {
        if (!again) say("To save it any time: " + how);
        say("Story saved in " + slot + "." + (again ? "" : " It saves by itself."));
    } else if (result == StorySave::Failed) {
        say("Couldn't save the story in " + slot + ".");
    } else if (!again && (result == StorySave::NoSlot || result == StorySave::SlotTaken)) {
        say("To keep it: " + how);
        say("This story isn't being saved." + (result == StorySave::SlotTaken ? " " + slot + " has another." : ""));
    }
    told_story_save_ = result;
}

CharacterId CoopNetworkManager::effective_character_for_player(std::uint8_t global_index) const {
    if (global_index >= kMaxPlayers) return CharacterId::Raz;
    const auto& gst = session_.global_sync_table();
    auto mv = gst.get("gamemode");
    auto rv = gst.get("roundState");
    if (mv && std::holds_alternative<std::string>(*mv) &&
        rv && std::holds_alternative<std::int64_t>(*rv)) {
        const std::string& m = std::get<std::string>(*mv);
        if (m == "hide_and_seek" && std::get<std::int64_t>(*rv) == 2) {
            const auto cv = gst.get("seekerCensors");
            auto sv = session_.player_sync_table(global_index).get("isSeeker");
            if (cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv) &&
                sv && std::holds_alternative<bool>(*sv) && std::get<bool>(*sv)) {
                return CharacterId::Censor;
            }
        }
    }
    return session_.network_players()[global_index].character;
}

void CoopNetworkManager::push_chat_entry(std::uint8_t sender_global_index, std::string sender_name, std::string text) {
    if (chat_log_.size() >= kMaxChatLogEntries) {
        chat_log_.erase(chat_log_.begin());
    }
    chat_log_.push_back(ChatEntry{sender_global_index, std::move(sender_name), std::move(text), next_chat_seq_++});
}

void CoopNetworkManager::configure_lobby_options(const std::string& server_name,
                                                 const std::string& password,
                                                 bool public_listing) {
    server_name_ = sanitize_printable_text(server_name, 48);
    for (char& c : server_name_) {
        if (c == '|') c = '-';
    }
    password_hash_ = hash_lobby_password(password);
    public_listing_ = public_listing;
}

std::string CoopNetworkManager::online_invite() const {
    if (!relay_enabled_ || role_ != NetworkRole::Host || !relay_registered_ || relay_room_code_.empty()) return {};
    const std::string invite = relay_room_code_ + "@" + relay_host_name_ + ":" + std::to_string(relay_endpoint_.port);
    const std::string fp = psynet_.fingerprint();
    return fp.empty() ? invite : invite + "#" + fp;
}

std::string CoopNetworkManager::online_invite_with_password() const {
    std::string invite = online_invite();
    const std::string password = invite_password();
    if (invite.empty() || password.empty()) return invite;
    if (invite.find('#') == std::string::npos) invite += "#";
    return invite + "." + encode_invite_password(password);
}

void CoopNetworkManager::configure_relay(const std::string& relay_host,
                                         std::uint16_t relay_port,
                                         const std::string& room_code) {
    if (relay_host.empty() || room_code.empty() || relay_port == 0) {
        relay_enabled_ = false;
        relay_room_code_.clear();
        return;
    }
    const std::string resolved_ip = UdpTransport::resolve_ipv4(relay_host);
    if (resolved_ip.empty()) {
        relay_enabled_ = false;
        relay_room_code_.clear();
        return;
    }
    relay_enabled_ = true;
    relay_endpoint_ = Endpoint{resolved_ip, relay_port};
    relay_room_code_ = room_code;
    relay_host_name_ = relay_host;
    relay_registered_ = false;
    relay_answered_ = false;
    relay_unanswered_sec_ = 0.0f;
    relay_peer_resolved_ = false;
    relay_heartbeat_accum_ = kRelayHeartbeatPeriodSec;
}

bool CoopNetworkManager::start_client_via_relay(const std::string& relay_host,
                                                std::uint16_t relay_port,
                                                const std::string& room_code,
                                                const std::string& display_name) {
    stop();
    if (relay_host.empty() || room_code.empty() || relay_port == 0) {
        return false;
    }
    configure_relay(relay_host, relay_port, room_code);
    if (!relay_enabled_) {
        return false;
    }
    if (!transport_.bind(0)) {
        relay_enabled_ = false;
        relay_room_code_.clear();
        return false;
    }
    role_ = NetworkRole::Client;
    connected_ = false;
    password_prompt_needed_ = false;
    password_prompt_reason_.clear();
    retry_via_relay_ = true;
    retry_relay_host_ = relay_host;
    retry_relay_port_ = relay_port;
    retry_room_code_ = room_code;
    retry_display_name_ = display_name;
    local_global_index_ = 0;
    local_name_ = display_name;
    new_client_nonce();
    host_endpoint_ = relay_endpoint_;
    handshake_retry_accum_ = 0.0f;
    initial_connect_elapsed_sec_ = 0.0f;
    relay_notfound_warned_ = false;
    room_busy_ = false;
    if (!psynet_.start(transport_,relay_endpoint_,relay_room_code_,false,relay_host_pin_)) {
        stop();
        return false;
    }
    return true;
}

// Identifies this connection to the host, so a reconnect starts a fresh channel.
void CoopNetworkManager::new_client_nonce() {
    std::random_device rd;
    const auto t = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    local_client_nonce_ = static_cast<std::uint32_t>(rd()) ^ t ^ static_cast<std::uint32_t>(transport_.local_port() * 2654435761u);
    if (local_client_nonce_ == 0) local_client_nonce_ = 1u;
    channels_[0].reset();
}

void CoopNetworkManager::cleanup_to_main_menu(EngineAdapter& adapter,
                                              const std::string& hud_message,
                                              const std::string& sound_cue,
                                              bool load_menu) {
    stop_spectate(&adapter, false);
    for (std::size_t i = 0; i < kMaxPlayers; ++i) {
        if (spawned_puppets_[i]) {
            adapter.despawn_remote_puppet(static_cast<std::uint8_t>(i));
            spawned_puppets_[i] = false;
        }
    }
    adapter.set_local_controls_paused(false);
    adapter.set_sky_drop_mode(false);
    adapter.clear_team_checkpoint();
    for (std::uint8_t s = 0; s < kMaxPlayers; ++s) {
        adapter.clear_world_portal(s);
    }
    adapter.set_local_character(CharacterId::Raz);
    adapter.set_hub_portal_enabled(false);
    adapter.set_photo_mode(false);
    adapter.set_player_scale(100);
    adapter.set_one_hit_ko(false);
    adapter.set_enemies_attack(true);
    adapter.set_wildlife_rules(true, false);
    adapter.set_shared_tweaks("");
    adapter.set_physics_modifiers(100, 100);
    adapter.set_enemy_difficulty(100, 100, 100);
    adapter.set_player_collision(false);
    adapter.set_friendly_fire(false);
    adapter.set_coop_revive(false);
    adapter.set_shared_healing(false);
    adapter.set_unlock_all_items(false);
    adapter.set_unlock_cu_doors(false);
    keep_cutscenes_ = scenes_sent_ = true;
    adapter.set_cutscenes_enabled(true);
    if (!sound_cue.empty()) {
        adapter.play_sound_cue(sound_cue);
    }
    skip_intro_ = false;
    stop();
    if (!hud_message.empty()) {
        adapter.show_hud_message(hud_message);
    }
    if (load_menu && adapter.is_lua_ready()) {
        warp_and_track_level(adapter, "STMU");
    }
}

void CoopNetworkManager::warp_and_track_level(EngineAdapter& adapter, const std::string& level_code) {
    if (level_code.size() > 6 && level_code.compare(level_code.size() - 6, 6, "_NIGHT") == 0) {
        active_night_level_ = level_code;
        active_night_base_ = level_code.substr(0, level_code.size() - 6);
    } else {
        active_night_level_.clear();
        active_night_base_.clear();
    }
    scenes_sent_ = scenes_play(); // before the level loads, or its first scene could be skipped
    adapter.set_cutscenes_enabled(scenes_sent_);
    adapter.warp_to_level(level_code);
}

std::string CoopNetworkManager::normalize_observed_level(const std::string& raw_level) {
    if (raw_level.empty() || active_night_base_.empty()) {
        return raw_level;
    }
    // Psychonauts' GetCurrentLevelName() returns the 4-letter base code (e.g. "CAGP")
    // even when a *_NIGHT packfile (e.g. "CAGP_NIGHT.ppf") is loaded. Preserve the
    // full *_NIGHT code in C++ across Lua VM resets so joiners load the same night map.
    if (raw_level == active_night_base_) {
        return active_night_level_;
    }
    if (raw_level != active_night_level_ && !is_intro_or_menu_level(raw_level)) {
        active_night_level_.clear();
        active_night_base_.clear();
    }
    return raw_level;
}

void CoopNetworkManager::leave_multiplayer(EngineAdapter& adapter) {
    if (role_ == NetworkRole::Disconnected) {
        return;
    }
    cleanup_to_main_menu(adapter,
                         "[multiplayer] Left multiplayer session - returning to Main Menu",
                         "JournalDown");
}

void CoopNetworkManager::leave_at_main_menu(EngineAdapter& adapter) {
    if (role_ == NetworkRole::Disconnected) {
        return;
    }
    cleanup_to_main_menu(adapter,
                         role_ == NetworkRole::Host ? "[multiplayer] Closed your multiplayer game at the Main Menu"
                                                    : "[multiplayer] Left the multiplayer game at the Main Menu",
                         "JournalDown", false);
}

bool CoopNetworkManager::start_client(const std::string& host_ip, std::uint16_t host_port, const std::string& display_name) {
    stop();
    relay_enabled_ = false;
    relay_endpoint_ = {};
    relay_room_code_.clear();

    const std::string resolved_ip = UdpTransport::resolve_ipv4(host_ip);
    if (resolved_ip.empty() || host_port == 0) {
        return false;
    }
    if (!transport_.bind(0)) {
        return false;
    }

    role_ = NetworkRole::Client;
    connected_ = false;
    password_prompt_needed_ = false;
    password_prompt_reason_.clear();
    retry_via_relay_ = false;
    retry_host_ip_ = host_ip;
    retry_host_port_ = host_port;
    retry_display_name_ = display_name;
    local_global_index_ = 0;
    local_name_ = display_name;
    new_client_nonce();
    host_endpoint_ = Endpoint{resolved_ip, host_port};
    handshake_retry_accum_ = 0.0f;
    initial_connect_elapsed_sec_ = 0.0f;
    relay_notfound_warned_ = false;
    room_busy_ = false;

    send_handshake_hello();
    return true;
}

bool CoopNetworkManager::submit_retry_password(const std::string& password, EngineAdapter& adapter) {
    password_prompt_needed_ = false;
    password_prompt_reason_.clear();
    password_hash_ = hash_lobby_password(password);
    skip_intro_ = retry_skip_intro_;
    const std::string name = retry_display_name_.empty() ? (local_name_.empty() ? "Player" : local_name_) : retry_display_name_;
    adapter.show_hud_message("[multiplayer] Submitting server password and reconnecting...");
    if (retry_via_relay_ && !retry_relay_host_.empty() && !retry_room_code_.empty()) {
        return start_client_via_relay(retry_relay_host_, retry_relay_port_, retry_room_code_, name);
    }
    if (!retry_host_ip_.empty() && retry_host_port_ > 0) {
        return start_client(retry_host_ip_, retry_host_port_, name);
    }
    return false;
}

void CoopNetworkManager::stop() {
    world_event_budget_.fill({});
    combat_event_budget_.fill({});
    collect_budget_.fill({});
    flood_budget_.fill({});
    active_night_level_.clear();
    active_night_base_.clear();
    if (connected_ && role_ == NetworkRole::Host && !coop_save_slot_.empty()) {
        save_coop_progress(nullptr, true);
    }
    if (connected_ && role_ == NetworkRole::Host) {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PeerDisconnect, 0, 0});
        w.write_u8(0); // peer_idx 0 = Host shutting down lobby
        w.finalize_header();
        // Send 3 copies for UDP delivery reliability so joiners react instantly
        for (int rep = 0; rep < 3; ++rep) {
            for (std::uint8_t i = 1; i < kMaxPlayers; ++i) {
                if (session_.network_players()[i].connected) send_now_to_peer(i, w.bytes());
            }
        }
    } else if (connected_ && role_ == NetworkRole::Client) {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PeerDisconnect, local_global_index_, 0});
        w.write_u8(local_global_index_);
        w.finalize_header();
        for (int rep = 0; rep < 3; ++rep) send_now_to_host(w.bytes());
    }
    if (relay_enabled_ && role_ == NetworkRole::Host && !relay_room_code_.empty()) {
        const std::string unreg = "PSYRELAY1|UNREGISTER|" + relay_room_code_;
        transport_.send_to(relay_endpoint_, std::vector<std::uint8_t>(unreg.begin(), unreg.end()));
    }

    const bool tearing_down_session = (role_ != NetworkRole::Disconnected);
    for (auto& channel : channels_) channel.reset();
    for (auto& queue : legacy_pending_) queue.clear();
    legacy_overflow_.fill(false);
    relay_send_tokens_ = 0.0f;
    psynet_.reset();
    ice_active_ = false;
    transport_.close();
    lan_discovery_.close();
    entity_store_.clear();
    world_events_.clear();
    world_event_order_.clear();
    banned_peers_.clear();
    lobby_locked_ = false;
    puppet_low_hp_.fill(false);
    peer_client_nonces_.fill(0);
    local_state_valid_for_level_ = false;
    pending_mid_round_notice_ = false;
    initial_connect_elapsed_sec_ = 0.0f;
    relay_notfound_warned_ = false;
    room_busy_ = false;
    peer_chat_window_start_sec_.fill(0.0);
    peer_chat_window_count_.fill(0);
    peer_ping_window_start_sec_.fill(0.0);
    peer_ping_window_count_.fill(0);
    chat_rate_limited_drops_ = 0;
    ping_rate_limited_drops_ = 0;
    pending_arrival_target_ = 0xFF;
    pending_arrival_level_.clear();
    pending_arrival_timeout_sec_ = 0.0f;
    saved_ = SavedProgression{};
    if (tearing_down_session) {
        // Prevent previous lobby rules/relay state from leaking into a subsequent new session
        unlock_all_powers_ = false;
        unlock_all_items_ = false;
        player_collision_ = false;
        friendly_fire_ = false;
        enemy_damage_pct_ = 100;
        enemy_health_pct_ = 100;
        enemy_speed_pct_ = 100;
        gravity_pct_ = 100;
        player_speed_pct_ = 100;
        player_scale_pct_ = 100;
        one_hit_ko_ = false;
        enemies_attack_ = true;
        attack_passive_animals_ = true;
        peaceful_aggressive_animals_ = false;
        shared_options_ = {};
        pending_spawn_voice_cues_.clear();
        pending_spawn_voice_delay_sec_ = 0.0f;
        coop_revive_ = true;
        shared_healing_ = true;
        free_roam_override_ = false;
        hub_warp_portal_ = true;
        relay_enabled_ = false;
        relay_endpoint_ = {};
        relay_room_code_.clear();
    }
    role_ = NetworkRole::Disconnected;
    connected_ = false;
    local_global_index_ = 0;
    host_reconnecting_ = false;
    host_reconnect_elapsed_sec_ = 0.0f;
    intro_warp_sent_ = false;
    client_joined_host_level_ = false;
    status_announced_ = false;
    local_character_applied_ = false;
    intro_retry_accum_ = 0.0f;
    client_join_wait_sec_ = 0.0f;
    relay_registered_ = false;
    relay_peer_resolved_ = false;
    relay_heartbeat_accum_ = 0.0f;
    last_local_level_.clear();
    last_played_level_.clear();
    waiting_for_host_level_ = false;
    story_wait_sec_ = 0.0f;
    follow_story_level_.clear();
    follow_story_sec_ = 1.0f;
    story_was_waiting_ = false;
    story_begun_ = false;
    story_countdown_ = false;
    story_start_now_ = false;
    story_pending_level_.clear();
    story_pending_sec_ = 0.0f;
    elapsed_sec_ = 0.0;
    char_switch_cooldown_sec_ = 0.0f;
    coop_rally_cooldown_sec_ = 0.0f;
    emote_voice_cooldown_sec_ = 0.0f;
    photo_mode_ = false;
    countdown_active_ = false;
    countdown_remaining_sec_ = 0.0f;
    countdown_go_hold_sec_ = 0.0f;
    last_published_countdown_ = -1;
    pending_cu_entry_ = false;
    pending_cu_delay_sec_ = 0.0f;
    pending_cu_timeout_sec_ = 0.0f;
    pending_cu_attempts_ = 0;
    spectate_target_slot_ = 0xFF;
    spectate_saved_level_.clear();
    unstuck_cooldown_sec_ = 0.0f;
    snapshot_accum_ = 0.0f;
    npc_sync_accum_ = 0.0f;
    progression_poll_accum_ = 0.0f;
    keepalive_accum_ = 0.0f;
    lan_beacon_accum_ = 0.0f;
    handshake_retry_accum_ = 0.0f;
    pending_local_hud_.clear();
    pending_collected_records_.clear();
    last_published_boss_hud_.clear();
    last_published_hit_by_.clear();
    chat_log_.clear();
    active_pings_.clear();
    auth_failures_.clear();
    wrong_passwords_ = {};
    peer_endpoints_.fill(Endpoint{});
    spawned_puppets_.fill(false);
    spawned_puppet_chars_.fill(CharacterId::Raz);
    peer_last_heard_sec_.fill(0.0);
    low_hp_alert_cooldown_.fill(0.0f);
    latest_states_.fill(PlayerState{});
    for (auto& interp : interpolators_) {
        interp.reset();
    }
    session_ = CoopSession{};
    took_over_ = false;
    following_host_ = false;
    takeover_wait_sec_ = 0.0f;
    next_host_accum_ = 1.0f;
    former_players_.clear();
}

static bool adds_progress(const SavedProgression& candidate, const SavedProgression& current) {
    return
        ((candidate.unlocked_powers & ~current.unlocked_powers) != 0) ||
        ((candidate.unlocked_minds_mask & ~current.unlocked_minds_mask) != 0) ||
        ((candidate.collected_brains_mask & ~current.collected_brains_mask) != 0) ||
        ((candidate.scavenger_items_mask & ~current.scavenger_items_mask) != 0) ||
        (candidate.psi_rank > current.psi_rank) ||
        (candidate.arrowheads > current.arrowheads) ||
        (candidate.psi_cards > current.psi_cards) ||
        (candidate.psi_cores > current.psi_cores) ||
        (candidate.cobwebs > current.cobwebs);
}

void CoopNetworkManager::tick(EngineAdapter& adapter, float dt_seconds) {
    if (role_ == NetworkRole::Disconnected) {
        return;
    }

    const float dt = std::max(0.0f, dt_seconds);
    elapsed_sec_ += dt;
    if (char_switch_cooldown_sec_ > 0.0f) {
        char_switch_cooldown_sec_ = std::max(0.0f, char_switch_cooldown_sec_ - dt);
    }
    if (coop_rally_cooldown_sec_ > 0.0f) {
        coop_rally_cooldown_sec_ = std::max(0.0f, coop_rally_cooldown_sec_ - dt);
    }
    if (emote_voice_cooldown_sec_ > 0.0f) {
        emote_voice_cooldown_sec_ = std::max(0.0f, emote_voice_cooldown_sec_ - dt);
    }
    if (unstuck_cooldown_sec_ > 0.0f) {
        unstuck_cooldown_sec_ = std::max(0.0f, unstuck_cooldown_sec_ - dt);
    }

    // 1. Drain all incoming UDP datagrams and flush local queued HUD chat announcements
    if (!pending_local_hud_.empty()) {
        for (const auto& msg : pending_local_hud_) {
            adapter.show_hud_message(msg);
        }
        pending_local_hud_.clear();
    }
    ReceivedDatagram dgram;
    // Bounded, so a flood of packets can slow the game but never freeze it.
    for (int received = 0; received < 2048 && transport_.poll_receive(dgram); ++received) {
        if (!relay_enabled_) handle_datagram(dgram,adapter);
        else if (dgram.from == relay_endpoint_) {
            if (dgram.payload.size() >= 10 && std::memcmp(dgram.payload.data(),"PSYRELAY1|",10)==0)
                handle_relay_control(std::string(dgram.payload.begin(),dgram.payload.end()),adapter);
            else psynet_.input(dgram.payload);
        }
        if (role_ == NetworkRole::Disconnected) return;
    }
    if (relay_enabled_) {
        psynet_.tick();
        // While following the next host, the last one's room can still answer. That's retried below.
        if (role_ == NetworkRole::Client && !relay_peer_resolved_ && !following_host_ && psynet_.pin_mismatch()) {
            last_disconnect_reason_ = "The room's host key doesn't match the invite";
            cleanup_to_main_menu(adapter,
                                 "[multiplayer] This room's host doesn't match your invite, so it may not be the game "
                                 "you were invited to. Not joining.",
                                 "AlertDefault");
            return;
        }
        if (role_ == NetworkRole::Client && !relay_peer_resolved_ && psynet_.host_address().port) {
            host_endpoint_ = psynet_.host_address();
            relay_peer_resolved_ = true;
            send_handshake_hello();
            adapter.show_hud_message(psynet_.host_verified()
                ? "[multiplayer] PsyNet 2 encrypted relay connected (host verified)"
                : "[multiplayer] PsyNet 2 encrypted relay connected (host not verified: a full invite with # checks it)");
        }
        if (ice_active_ != psynet_.using_ice()) {
            ice_active_ = !ice_active_;
            adapter.show_hud_message(ice_active_ ? "[multiplayer] PsyNet 2 ICE connected" :
                                                   "[multiplayer] PsyNet 2 using relay fallback");
        }
        while (psynet_.poll(dgram)) {
            handle_datagram(dgram,adapter);
            if (role_ == NetworkRole::Disconnected) return;
        }
    }

    // 1b. Announce local networking status once the game's Lua VM / HUD is active.
    // Sync keep_cutscenes BEFORE get_current_level_code() so open-world cutscene hooks
    // never fire on frame 1 when Story Co-op (keep_cutscenes = true) is selected.
    const bool lua_ready = adapter.is_lua_ready();
    if (!status_announced_ && lua_ready) {
        status_announced_ = true;
        scenes_sent_ = scenes_play();
        adapter.set_cutscenes_enabled(scenes_sent_);
        if (role_ == NetworkRole::Host) {
            adapter.show_hud_message("[multiplayer] Hosting on UDP " + std::to_string(transport_.local_port()) + " as " + local_name_);
        } else if (role_ == NetworkRole::Client && !connected_) {
            if (relay_enabled_) adapter.show_hud_message("[multiplayer] Connecting to PsyNet 2 room " + relay_room_code_);
            else adapter.show_hud_message("[multiplayer] Connecting to " + host_endpoint_.ip + ":" + std::to_string(host_endpoint_.port) + "...");
        }
    }
    // Keep Client's server rules (cutscenes & unlock_all_powers) synchronized with Host's GlobalSyncTable
    if (role_ == NetworkRole::Client && connected_) {
        if (auto kc = session_.global_sync_table().get("keep_cutscenes");
            kc && std::holds_alternative<bool>(*kc)) {
            keep_cutscenes_ = std::get<bool>(*kc);
        }
        if (auto up = session_.global_sync_table().get("unlock_all_powers");
            up && std::holds_alternative<bool>(*up)) {
            const bool host_all_powers = std::get<bool>(*up);
            if (host_all_powers != unlock_all_powers_) {
                unlock_all_powers_ = host_all_powers;
                if (unlock_all_powers_) {
                    saved_.unlocked_powers |= kPsiAll;
                    if (lua_ready) {
                        adapter.apply_saved_progression(saved_);
                        adapter.play_sound_cue("RankUpPsi");
                    }
                    adapter.show_hud_message("[multiplayer] Server Rule: All 8 PSI Powers unlocked for everyone!");
                } else {
                    adapter.show_hud_message("[multiplayer] Server Rule: PSI Powers set to normal progression.");
                }
            }
        }
    }
    if (lua_ready && scenes_play() != scenes_sent_) { // the mode or the rule changed
        scenes_sent_ = scenes_play();
        adapter.set_cutscenes_enabled(scenes_sent_);
    }
    if (unlock_all_powers_ && (saved_.unlocked_powers & kPsiAll) != kPsiAll) {
        saved_.unlocked_powers |= kPsiAll;
        if (lua_ready) {
            adapter.apply_saved_progression(saved_);
        }
    }
    const std::string current_level = lua_ready ? normalize_observed_level(adapter.get_current_level_code()) : std::string{};
    if (lua_ready) tick_story_wait(adapter, current_level, dt);

    // 1c. Skip main menu and drop straight into the shared world.
    // Wait until Psychonauts actually finishes StartUp() and loads the menu level (e.g. STMU)
    // before calling Global:prepareNewGame() + LoadNewLevel(target), so the engine's own
    // boot transition into STMU never overwrites our warp.
    //
    // CRITICAL CLIENT RULE: A joining Client ALWAYS loads into the Host's active gameplay
    // level (never a stale local Host-tab start_level_). Wait up to 12s for Host's actual
    // gameplay level; if Client somehow loaded a different level before Host arrived, warp
    // immediately once Host's real gameplay level is received.
    // With a dedicated server (which is in no level), join the first player's level instead.
    std::string host_lvl;
    std::string host_name;
    bool server_room_empty = false;
    if (role_ == NetworkRole::Client && connected_) {
        const auto& ps = session_.network_players();
        host_lvl = ps[0].level_code;
        host_name = ps[0].display_name;
        if (server_is_dedicated()) {
            host_lvl.clear();
            server_room_empty = true;
            if (auto sl = session_.global_sync_table().get("serverLevel"); sl && std::holds_alternative<std::string>(*sl)) {
                const std::string& lvl = std::get<std::string>(*sl);
                if (is_safe_level_name(lvl)) host_lvl = lvl;   // the level the server is running
            }
            for (std::size_t i = 1; i < kMaxPlayers; ++i) {
                if (i == local_global_index_ || !ps[i].connected) continue;
                server_room_empty = false;
                if (!ps[i].level_code.empty() && !is_intro_or_menu_level(ps[i].level_code)) {
                    host_lvl = ps[i].level_code;
                    host_name = ps[i].display_name;
                    break;
                }
            }
        }
    }
    // While the host watches the opening movie, the story is already open to join
    const bool story_open = role_ == NetworkRole::Client && connected_ && !story_begun_ &&
                            story_start() == StoryStart::Starting && !story_level().empty();
    if (story_open) host_lvl = story_level();
    const bool host_has_gameplay_level = !host_lvl.empty() && !is_intro_or_menu_level(host_lvl);
    waiting_for_host_level_ = role_ == NetworkRole::Client && connected_ && !client_joined_host_level_ &&
                              !host_has_gameplay_level && !server_is_dedicated();
    // The host's story comes after the Welcome. The level's script reads it while loading, so wait for it.
    bool story_here = true;
    if (role_ == NetworkRole::Client && connected_ && !client_joined_host_level_) {
        const auto sent = session_.player_sync_table(local_global_index_).get("storySent");
        story_here = sent && std::holds_alternative<std::int64_t>(*sent) &&
                     std::get<std::int64_t>(*sent) == static_cast<std::int64_t>(local_client_nonce_);
        if (!story_here) {
            // A slow connection can take a while. Go ahead in the end, so a lost marker can't hold a player here.
            story_wait_sec_ += dt;
            story_here = story_wait_sec_ >= 30.0f;
        }
    }
    if (role_ == NetworkRole::Client && connected_ && !story_begun_) {
        const StoryStart start = story_start();
        if (start == StoryStart::Waiting) story_was_waiting_ = true;
        const bool left_behind = start == StoryStart::Started && story_was_waiting_ && client_joined_host_level_;
        if (story_open || (left_behind && !story_level().empty())) {
            // Without Skip Intro, only players who are already in the waiting room
            if ((skip_intro_ || client_joined_host_level_) && !world_entry_held_ && story_here && lua_ready && !current_level.empty()) {
                client_joined_host_level_ = true;
                intro_warp_sent_ = true;
                begin_story(adapter);
            }
        } else if (start == StoryStart::Started) {
            story_begun_ = true;   // joined later, so without the movie
        }
    }
    if (role_ == NetworkRole::Client && host_has_gameplay_level && !(story_open && !story_begun_)) {
        start_level_ = host_lvl;
        if (current_level == host_lvl) {
            client_joined_host_level_ = true;
        } else if (!client_joined_host_level_ && skip_intro_ && !world_entry_held_ && story_here && lua_ready && !current_level.empty()) {
            client_joined_host_level_ = true;
            intro_warp_sent_ = true;
            intro_retry_accum_ = 0.0f;
            adapter.show_hud_message("[multiplayer] Joining " + host_name + " in " + host_lvl + "...");
            stage_story(adapter);
            warp_and_track_level(adapter, host_lvl);
        }
    }

    if (skip_intro_ && !world_entry_held_ && story_here && lua_ready && story_pending_level_.empty() && is_intro_or_menu_level(current_level)) {
        // Going ahead alone would start another copy of the story, so wait as long as the host is in the menu.
        // A dedicated server may never name a level.
        const bool waiting_for_host_level = waiting_for_host_level_ ||
            (role_ == NetworkRole::Client && !host_has_gameplay_level && !server_room_empty &&
             client_join_wait_sec_ < 12.0f);
        if (waiting_for_host_level) {
            const float before = client_join_wait_sec_;
            client_join_wait_sec_ += dt;
            if (waiting_for_host_level_ && before < 4.0f && client_join_wait_sec_ >= 4.0f) {
                adapter.show_hud_message("[multiplayer] Waiting for " + host_name + " to start playing...");
            }
        } else {
            std::string target_lvl = start_level_.empty() ? std::string("CAMA") : start_level_;
            const bool new_story = role_ == NetworkRole::Host && (gamemode_.empty() || gamemode_ == "coop") &&
                                   !dedicated_server_ && !story_intro_played_ && !loaded_from_save_ &&
                                   target_lvl == kStoryStartLevel;
            if (!intro_warp_sent_ && new_story) {
                intro_warp_sent_ = true;
                intro_retry_accum_ = 0.0f;
                auto& g = session_.global_sync_table();
                g.set("storyLevel", target_lvl);
                g.set("storyMovie", show_story_intro_);
                if (!wait_for_players_) {
                    begin_story(adapter);
                } else {
                    target_lvl = "CAMA";
                    start_level_ = target_lvl;
                    set_story_start(StoryStart::Waiting);
                    session_.player_sync_table(local_global_index_).set("ready", false);
                    adapter.show_hud_message("[multiplayer] Waiting in " + WorldRegistry::friendly_name(target_lvl) +
                                             ". The story starts when everyone is ready.");
                    warp_and_track_level(adapter, target_lvl);
                }
            } else if (!intro_warp_sent_) {
                intro_warp_sent_ = true;
                intro_retry_accum_ = 0.0f;
                if (role_ == NetworkRole::Client && host_has_gameplay_level) {
                    client_joined_host_level_ = true;
                }
                adapter.show_hud_message(loaded_from_save_
                                             ? ("[multiplayer] Continuing the story in " + CoopSaveStore::slot_name(coop_save_slot_) + ", from " +
                                                WorldRegistry::friendly_name(target_lvl) + "...")
                                             : ("[multiplayer] Loading " + WorldRegistry::friendly_name(target_lvl) + "..."));
                stage_story(adapter);
                warp_and_track_level(adapter, target_lvl);
            } else {
                intro_retry_accum_ += dt_seconds;
                if (intro_retry_accum_ >= 3.0f) {
                    intro_retry_accum_ = 0.0f;
                    warp_and_track_level(adapter, target_lvl);
                }
            }
        }
    }

    // Let natural exits run first. A guest can finish a local scene or loading screen
    // before following. Never use the waiting room or a dedicated server as a story leader.
    const bool away_from_story = client_joined_host_level_ && follows_story_host() && !world_entry_held_ && story_pending_level_.empty() &&
        !story_waiting() && story_start() != StoryStart::Starting && session_.network_players()[0].connected &&
        host_has_gameplay_level && is_safe_level_name(host_lvl) && !current_level.empty() &&
        !is_intro_or_menu_level(current_level) && current_level != host_lvl;
    if (!away_from_story || !lua_ready || adapter.is_in_cutscene()) {
        follow_story_level_.clear();
        follow_story_sec_ = 1.0f;
    } else if (follow_story_level_ != host_lvl || current_level != last_local_level_) {
        follow_story_level_ = host_lvl;
        follow_story_sec_ = 1.0f;
    } else {
        follow_story_sec_ -= dt;
        if (follow_story_sec_ <= 0.0f) {
            // An ignored load can be retried after ten seconds. No new-game reset here.
            follow_story_sec_ = 10.0f;
            pending_arrival_target_ = 0xFF;
            pending_arrival_level_.clear();
            adapter.show_hud_message("[multiplayer] Following " + host_name + " to " +
                                     WorldRegistry::friendly_name(host_lvl) + "...");
            stage_story(adapter);
            warp_and_track_level(adapter, host_lvl);
        }
    }

    // 2. Retry handshake (and PsyNet relay resolution / symmetric-NAT fallback) if client isn't connected yet
    if (role_ == NetworkRole::Client && !connected_) {
        if (host_reconnecting_) {
            host_reconnect_elapsed_sec_ += dt;
            if (host_reconnect_elapsed_sec_ >= (following_host_ ? kFollowHostSec : host_reconnect_timeout_sec_)) {
                if (move_to_next_host(adapter)) return;
                last_disconnect_reason_ = "Host disconnected";
                cleanup_to_main_menu(adapter,
                                     "[multiplayer] Host disconnected - returning to Main Menu",
                                     "AlertDefault");
                return;
            }
        } else {
            initial_connect_elapsed_sec_ += dt;
            if (initial_connect_elapsed_sec_ >= initial_connect_timeout_sec_) {
                last_disconnect_reason_ = room_busy_ ? "Too many players on your internet connection are in this room"
                                                     : "Connection timed out (host unreachable)";
                cleanup_to_main_menu(adapter, "[multiplayer] " + last_disconnect_reason_ + " - returning to Main Menu",
                                     "AlertDefault");
                return;
            }
        }
        handshake_retry_accum_ += dt_seconds;
        if (relay_enabled_) {
            if (!relay_peer_resolved_) {
                if (handshake_retry_accum_ >= kHandshakeRetrySec) {
                    handshake_retry_accum_ = 0.0f;
                    if (following_host_ && psynet_.pin_mismatch()) {
                        psynet_.start(transport_, relay_endpoint_, relay_room_code_, false, relay_host_pin_);
                    }
                    send_relay_join();
                }
                return;
            }
        }
        if (handshake_retry_accum_ >= kHandshakeRetrySec) {
            handshake_retry_accum_ = 0.0f;
            send_handshake_hello();
        }
        return;
    }

    if (role_ == NetworkRole::Host && relay_enabled_ && waiting_for_code()) {
        takeover_wait_sec_ += std::max(0.0f, dt_seconds);
        if (takeover_wait_sec_ >= kTakeoverRegisterSec) {
            // The last host is still there, so it was this player's connection that failed.
            last_disconnect_reason_ = "Lost connection to the host";
            cleanup_to_main_menu(adapter, "[multiplayer] Lost connection to the host - returning to Main Menu", "AlertDefault");
            return;
        }
    }
    tick_relay_room(adapter, dt_seconds);

    // 3. Periodic heartbeat & RTT ping measurement + timeout eviction + ping/alert TTL decay
    keepalive_accum_ += dt_seconds;
    if (keepalive_accum_ >= kKeepAlivePeriodSec) {
        keepalive_accum_ = 0.0f;
        send_keepalive();
    }
    for (auto it = active_pings_.begin(); it != active_pings_.end();) {
        it->remaining_sec -= dt_seconds;
        if (it->remaining_sec <= 0.0f) {
            it = active_pings_.erase(it);
        } else {
            ++it;
        }
    }
    for (float& cd : low_hp_alert_cooldown_) {
        if (cd > 0.0f) cd = std::max(0.0f, cd - dt_seconds);
    }
    if (role_ == NetworkRole::Client && connected_) {
        // A full channel means the host stopped acknowledging messages. Later ones would be lost, so connect again.
        if ((elapsed_sec_ - peer_last_heard_sec_[0]) >= peer_timeout_sec_ || channels_[0].overflowed()) {
            for (std::size_t i = 0; i < kMaxPlayers; ++i) {
                if (spawned_puppets_[i]) {
                    adapter.despawn_remote_puppet(static_cast<std::uint8_t>(i));
                    spawned_puppets_[i] = false;
                }
                interpolators_[i].reset();
            }
            for (auto& p : session_.network_players()) {
                p.connected = false;
                p.is_area_host = false;
            }
            connected_ = false;
            host_reconnecting_ = true;
            host_reconnect_elapsed_sec_ = 0.0f;
            handshake_retry_accum_ = 0.0f;
            new_client_nonce();
            adapter.play_sound_cue("AlertDefault");
            adapter.show_hud_message("[multiplayer] Lost connection to host - reconnecting (returning to menu in " +
                                     std::to_string(static_cast<int>(host_reconnect_timeout_sec_)) + "s)...");
            if (relay_enabled_) {
                relay_peer_resolved_ = false;
                psynet_.start(transport_,relay_endpoint_,relay_room_code_,false,relay_host_pin_);
            } else {
                send_handshake_hello();
            }
            return;
        }
    }
    if (role_ == NetworkRole::Host) {
        check_peer_timeouts(adapter);
        next_host_accum_ += dt;
        if (next_host_accum_ >= 1.0f) {
            next_host_accum_ = 0.0f;
            choose_next_host();
        }
        tick_lan_beacon(dt_seconds);
    }

    // 4. Check local level transitions
    if (current_level != last_local_level_) {
        if (spectate_target_slot_ != 0xFF) {
            stop_spectate(&adapter, false);
        }
        // Despawn all puppets from the previous level before updating level_code
        for (std::size_t i = 0; i < kMaxPlayers; ++i) {
            if (spawned_puppets_[i]) {
                adapter.despawn_remote_puppet(static_cast<std::uint8_t>(i));
                spawned_puppets_[i] = false;
                interpolators_[i].reset();
            }
        }
        last_local_level_ = current_level;
        if (!current_level.empty() && !is_intro_or_menu_level(current_level)) last_played_level_ = current_level;
        local_character_applied_ = false;
        local_state_valid_for_level_ = false;
        if (lua_ready) {
            scenes_sent_ = scenes_play();
            adapter.set_cutscenes_enabled(scenes_sent_);
            adapter.set_hub_portal_enabled(hub_warp_portal_);
        }
        if (dedicated_server()) {
            // A dedicated server has no avatar in any level (see set_dedicated_server), but the
            // first player to join an empty room loads the level it's running.
            session_.network_players()[local_global_index_].level_code.clear();
            session_.recompute_area_hosts();
            // In a menu there's no level to send them to, so don't leave the old one behind.
            const bool in_level = !current_level.empty() && !is_intro_or_menu_level(current_level);
            session_.global_sync_table().set("serverLevel", in_level ? current_level : std::string());
        } else {
            session_.network_players()[local_global_index_].level_code = current_level;
            session_.recompute_area_hosts();
            send_level_change(current_level);
        }

        // Apply shared progression, collectibles, and world events recorded for this session/level
        if (lua_ready && !current_level.empty() && !is_intro_or_menu_level(current_level)) {
            PlayerState fresh_local = adapter.read_local_player_state();
            fresh_local.local_index = 0;
            fresh_local.character = local_character_;
            latest_states_[local_global_index_] = fresh_local;
            local_state_valid_for_level_ = true;
            adapter.apply_saved_progression(saved_);
            if (role_ == NetworkRole::Host && current_level.size() >= 2 && is_safe_level_name(current_level)) {
                adapter.execute_game_lua("__psycoop_snapshot_level_saved('" + current_level.substr(0, 2) + "')");
            }
            for (const auto& ent : entity_store_.list_for_level(current_level)) {
                if ((ent.flags & kEntityCollected) && !ent.entity_name.empty()) {
                    adapter.mark_remote_entity_collected(ent.entity_name);
                }
            }
            for (const auto& dkey : world_event_order_) {
                auto it = world_events_.find(dkey);
                if (it == world_events_.end()) continue;
                const WorldEvent& ev = it->second;
                const bool level_scoped = (ev.kind == WorldEventKind::EntityMessage ||
                                           ev.kind == WorldEventKind::EntityDestroy);
                if (!level_scoped || ev.scope == current_level) {
                    adapter.apply_remote_world_event(ev);
                }
            }
            if (role_ == NetworkRole::Host) {
                save_coop_progress(nullptr, true);
                tell_story_save(last_story_save_, adapter);
            }
            // Announce any teammates already present in this map!
            std::string present_mates;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (i == local_global_index_ || !session_.network_players()[i].connected) continue;
                if (session_.network_players()[i].level_code == current_level) {
                    if (!present_mates.empty()) present_mates += ", ";
                    present_mates += session_.network_players()[i].display_name;
                }
            }
            if (!present_mates.empty()) {
                adapter.show_hud_message("[multiplayer] Entered " + WorldRegistry::friendly_name(current_level) +
                                         " (with " + present_mates + ")");
            }
        }
    }

    // 4b. Drain any collectibles & world events (Global:save, goals, doors/switches/enemies)
    if (lua_ready && !last_local_level_.empty() && !is_intro_or_menu_level(last_local_level_)) {
        // A dedicated server's own idle character must never collect, open or trigger anything
        // for the players, so its local events are drained and dropped.
        // A guest who took a different exit must not advance that area's story for the group.
        const bool own_events_count = !dedicated_server() && !away_from_story;
        // The waiting room isn't part of the story, so nothing done there is kept
        const bool before_story = story_waiting() || !story_pending_level_.empty();
        for (const auto& name : adapter.drain_local_collected_entities()) {
            if (own_events_count && !before_story) publish_collected_entity(last_local_level_, name);
        }
        for (const auto& ev : adapter.drain_local_world_events()) {
            const bool passing = ev.kind == WorldEventKind::EnemyDamage || ev.kind == WorldEventKind::TeamHeal ||
                                 ev.kind == WorldEventKind::ReviveAction;
            if (own_events_count && (passing || !before_story)) publish_world_event(ev);
        }
    }

    if (lua_ready && !dedicated_server() && !last_local_level_.empty() &&
        !is_intro_or_menu_level(last_local_level_) && !local_character_applied_) {
        adapter.execute_game_lua(cutscene_character_ ? "__psycoop_cutscene_character = 1" : "__psycoop_cutscene_character = 0");
        bool applied = true;
        if (local_character_ != CharacterId::Raz) {
            applied = adapter.set_local_character(local_character_);
        } else {
            adapter.execute_game_lua("if __psycoop_preload_voice_banks then __psycoop_preload_voice_banks('bbvoice', 1) end");
        }
        if (applied) {
            local_character_applied_ = true;
            const auto& cdef = CharacterRegistry::find_by_id(local_character_);
            // Short 0.45s settle delay lets Psychonauts finish SetDelayedStartMusic / level bank init
            // so initial spawn voicelines never get cut off mid-sentence on macOS/Linux/Windows!
            pending_spawn_voice_cues_ = cdef.joined_spawn_cues();
            pending_spawn_voice_delay_sec_ = 0.45f;
            if (local_global_index_ > 0) {
                adapter.execute_game_lua("__psycoop_apply_spawn_offset(" + std::to_string(local_global_index_) + ")");
            }
        }
    }
    if (!pending_spawn_voice_cues_.empty()) {
        if (last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
            pending_spawn_voice_cues_.clear();
            pending_spawn_voice_delay_sec_ = 0.0f;
        } else {
            pending_spawn_voice_delay_sec_ -= dt_seconds;
            if (pending_spawn_voice_delay_sec_ <= 0.0f) {
                const std::string cues = pending_spawn_voice_cues_;
                pending_spawn_voice_cues_.clear();
                pending_spawn_voice_delay_sec_ = 0.0f;
                adapter.play_priority_random_sound_cue(cues);
            }
        }
    }

    // 5. Send local 30 Hz PlayerState snapshot
    snapshot_accum_ += dt_seconds;
    if (snapshot_accum_ >= kSnapshotPeriodSec) {
        snapshot_accum_ = 0.0f;
        PlayerState local_state = adapter.read_local_player_state();
        local_state.local_index = 0;
        local_state.character = effective_character_for_player(local_global_index_);
        latest_states_[local_global_index_] = local_state;
        local_state_valid_for_level_ = true;
        send_local_snapshot(local_state);
    }

    // A minute after the last save, save again: what the group picks up or does in an area counts too
    story_unsaved_sec_ += dt;
    if (story_unsaved_sec_ >= kStoryAutosaveSec) {
        story_unsaved_sec_ = 0.0f;
        if (role_ == NetworkRole::Host && !last_local_level_.empty() && !is_intro_or_menu_level(last_local_level_)) {
            save_coop_progress(nullptr, true);
        }
    }

    // 5b. Poll local SavedProgression at 2 Hz and publish any newly unlocked powers/rank/arrowheads
    // (not a dedicated server's own: it isn't a player, so it unlocks nothing for anyone)
    if (lua_ready && !dedicated_server() && !away_from_story && !story_waiting() && story_pending_level_.empty() &&
        !last_local_level_.empty() && !is_intro_or_menu_level(last_local_level_)) {
        progression_poll_accum_ += dt_seconds;
        if (progression_poll_accum_ >= 0.5f) {
            progression_poll_accum_ = 0.0f;
            const SavedProgression local_prog = adapter.read_local_saved_progression();
            if (adds_progress(local_prog, saved_)) {
                const SavedProgression before = saved_;
                publish_saved_progression(local_prog);
                announce_progression_milestones(before, saved_,
                                                local_name_.empty() ? std::string("Team") : local_name_,
                                                adapter);
                if (role_ == NetworkRole::Host && !coop_save_slot_.empty()) {
                    save_coop_progress(nullptr, true);
                }
            }
        }
    }

    // Tell the host who last hit this player, so a knockout goes to the right one.
    if (lua_ready) {
        const std::string hit_by = adapter.read_last_hit_by();
        if (!hit_by.empty() && hit_by.size() <= 32 && hit_by != last_published_hit_by_) {
            last_published_hit_by_ = hit_by;
            session_.player_sync_table(local_global_index_).set("hitBy", hit_by);
        }
    }

    // 5c. Area-Host authoritative 15 Hz NPC & enemy movement/animation sync + Live Boss Status HUD
    // The player who runs the boss's area reports it. Guests put theirs in their own table and
    // the host shares it, so the boss bar and Boss Rush don't depend on where the host is.
    {
        const bool in_level = lua_ready && !last_local_level_.empty() && !is_intro_or_menu_level(last_local_level_);
        std::string boss;
        if (in_level && session_.network_players()[local_global_index_].is_area_host) {
            const std::string info = adapter.read_active_boss_status();
            if (!info.empty()) boss = last_local_level_ + "|" + info;
        }
        if (role_ == NetworkRole::Client && boss != last_published_boss_hud_) {
            last_published_boss_hud_ = boss;
            session_.player_sync_table(local_global_index_).set("bossInfo", boss);
        } else if (role_ == NetworkRole::Host) {
            for (std::uint8_t i = 1; boss.empty() && i < kMaxPlayers; ++i) {
                const auto& p = session_.network_players()[i];
                if (!p.connected || !p.is_area_host || p.level_code.empty()) continue;
                const auto v = session_.player_sync_table(i).get("bossInfo");
                if (v && std::holds_alternative<std::string>(*v) &&
                    std::get<std::string>(*v).rfind(p.level_code + "|", 0) == 0) {
                    boss = sanitize_printable_text(std::get<std::string>(*v), 160);
                }
            }
            if (boss != last_published_boss_hud_) {
                last_published_boss_hud_ = boss;
                std::array<std::string, 4> part{};   // level, name, health percent, target
                std::istringstream fields(boss);
                for (auto& field : part) std::getline(fields, field, '|');
                auto& gst = session_.global_sync_table();
                gst.set("bossName", part[1]);
                gst.set("bossLevel", part[1].empty() ? std::string() : part[0]);
                if (!part[1].empty()) {
                    gst.set("bossHpPct", static_cast<std::int64_t>(std::clamp(std::atoi(part[2].c_str()), 0, 100)));
                }
                gst.set("bossTarget", part[1].empty() ? std::string() : part[3]);
            }
        }
    }
    if (lua_ready && !last_local_level_.empty() && !is_intro_or_menu_level(last_local_level_)) {
        const auto& me = session_.network_players()[local_global_index_];
        bool has_same_level_peer = false;
        if (me.is_area_host) {
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (i != local_global_index_ && session_.network_players()[i].connected &&
                    session_.network_players()[i].level_code == last_local_level_) {
                    has_same_level_peer = true;
                    break;
                }
            }
        }
        if (has_same_level_peer) {
            npc_sync_accum_ += dt_seconds;
            if (npc_sync_accum_ >= 0.066f) {
                npc_sync_accum_ = 0.0f;
                const auto npcs = adapter.read_local_npc_states();
                if (!npcs.empty()) {
                    const std::size_t count = std::min<std::size_t>(npcs.size(), 24);
                    // Long names can make one batch too big for a packet, so send as many as it takes.
                    constexpr std::size_t kBatchBytes = 800;
                    for (std::size_t first = 0; first < count;) {
                        PacketWriter entries;
                        std::size_t n = 0;
                        while (first + n < count && entries.bytes().size() < kBatchBytes) {
                            entries.write_npc_sync_entry(npcs[first + n]);
                            ++n;
                        }
                        PacketWriter w;
                        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::NpcStateBatch, local_global_index_, 0});
                        w.write_string(last_local_level_);
                        w.write_u8(static_cast<std::uint8_t>(n));
                        for (std::size_t k = 0; k < n; ++k) {
                            w.write_npc_sync_entry(npcs[first + k]);
                        }
                        w.finalize_header();
                        first += n;
                        if (role_ == NetworkRole::Host) {
                            broadcast_same_level_from_host(w.bytes(), last_local_level_, local_global_index_);
                        } else if (role_ == NetworkRole::Client) {
                            send_packet_to_host(w.bytes());
                        }
                    }
                }
            }
        }
    }

    // 5b. Host-authoritative Synced Psychic Countdown (3..2..1..GO!) - tick before flush for zero-frame lag
    if (role_ == NetworkRole::Host && countdown_active_) {
        if (countdown_remaining_sec_ > 0.0f) {
            countdown_remaining_sec_ = std::max(0.0f, countdown_remaining_sec_ - dt_seconds);
            const int sec_i = static_cast<int>(std::ceil(countdown_remaining_sec_));
            if (sec_i != last_published_countdown_) {
                last_published_countdown_ = sec_i;
                session_.global_sync_table().set("countdownSec", static_cast<std::int64_t>(sec_i));
                if (sec_i == 0) {
                    countdown_go_hold_sec_ = 1.6f;
                    send_chat("GO!! GO!! GO!!");
                }
            }
        } else {
            countdown_go_hold_sec_ -= dt_seconds;
            if (countdown_go_hold_sec_ <= 0.0f) {
                countdown_active_ = false;
                last_published_countdown_ = -1;
                session_.global_sync_table().set("countdownSec", static_cast<std::int64_t>(-1));
            }
        }
    }

    // 6. Replicate dirty SyncTable keys
    flush_dirty_sync_tables();
    flush_channels(adapter, dt);

    // 7. Update or despawn remote puppets based on shared level_code
    const auto& players = session_.network_players();
    for (std::size_t i = 0; i < kMaxPlayers; ++i) {
        if (i == local_global_index_) {
            continue;
        }

        const bool same_level = players[i].connected &&
                                !last_local_level_.empty() &&
                                players[i].level_code == last_local_level_;

        if (same_level && interpolators_[i].has_state()) {
            PlayerState sampled = interpolators_[i].sample(dt_seconds);
            sampled.character = effective_character_for_player(static_cast<std::uint8_t>(i));
            latest_states_[i] = sampled;
            if (spawned_puppets_[i] && spawned_puppet_chars_[i] != sampled.character) {
                adapter.despawn_remote_puppet(static_cast<std::uint8_t>(i));
                spawned_puppets_[i] = false;
            }
            if (!spawned_puppets_[i]) {
                spawned_puppets_[i] = adapter.ensure_remote_puppet(static_cast<std::uint8_t>(i), sampled.character);
                if (spawned_puppets_[i]) {
                    spawned_puppet_chars_[i] = sampled.character;
                    adapter.set_remote_puppet_name(static_cast<std::uint8_t>(i), players[i].display_name);
                    const bool is_low = (sampled.health > 0 && sampled.health <= 3);
                    puppet_low_hp_[i] = is_low;
                    adapter.execute_game_lua("if __psycoop_set_puppet_low_hp then __psycoop_set_puppet_low_hp(" +
                                             std::to_string(i) + ", " + (is_low ? "1" : "0") + ") end");
                }
            }
            if (spawned_puppets_[i]) {
                const bool is_low = (sampled.health > 0 && sampled.health <= 3);
                if (is_low != puppet_low_hp_[i]) {
                    puppet_low_hp_[i] = is_low;
                    adapter.execute_game_lua("if __psycoop_set_puppet_low_hp then __psycoop_set_puppet_low_hp(" +
                                             std::to_string(i) + ", " + (is_low ? "1" : "0") + ") end");
                }
                adapter.update_remote_puppet(static_cast<std::uint8_t>(i), sampled);
            }
        } else if (spawned_puppets_[i]) {
            adapter.despawn_remote_puppet(static_cast<std::uint8_t>(i));
            spawned_puppets_[i] = false;
            puppet_low_hp_[i] = false;
            interpolators_[i].reset();
        }
    }

    // 7b. Teammate Spectate Follow: float invisibly behind target teammate in the same level
    if (spectate_target_slot_ != 0xFF && lua_ready) {
        const bool glimpsing = glimpse_sec_ > 0.0f;
        glimpse_sec_ = std::max(0.0f, glimpse_sec_ - dt_seconds);
        const bool gone = !players[spectate_target_slot_].connected || players[spectate_target_slot_].level_code != current_level;
        if (glimpsing ? glimpse_sec_ <= 0.0f || gone : !is_spectate_allowed_by_mode()) {
            stop_spectate(&adapter, true);
        }
    }
    if (spectate_target_slot_ != 0xFF && lua_ready) {
        auto valid_target = [&](std::uint8_t s) -> bool {
            return s < kMaxPlayers && s != local_global_index_ &&
                   players[s].connected && players[s].level_code == current_level &&
                   has_player_state(s);
        };
        if (!valid_target(spectate_target_slot_)) {
            std::uint8_t fallback = 0xFF;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (valid_target(i)) { fallback = i; break; }
            }
            if (fallback != 0xFF) {
                spectate_target_slot_ = fallback;
                adapter.show_hud_message("[multiplayer] Spectating " + players[fallback].display_name + ".");
            } else {
                stop_spectate(&adapter, true);
            }
        }
        if (spectate_target_slot_ != 0xFF && has_player_state(spectate_target_slot_)) {
            const PlayerState& tgt = latest_states_[spectate_target_slot_];
            char cmd[192];
            std::snprintf(cmd, sizeof(cmd),
                          "if __psycoop_spectate_tick then __psycoop_spectate_tick(%.2f, %.2f, %.2f, %.2f) end",
                          tgt.position.x, tgt.position.y, tgt.position.z, tgt.rotation_deg.y);
            adapter.execute_game_lua(cmd);
        }
    }

    // 7d. Pending Collective Unconscious Room Entry (persisted in C++ across CASA level reload with retries!)
    if (pending_cu_entry_) {
        pending_cu_timeout_sec_ -= dt_seconds;
        if (pending_cu_timeout_sec_ <= 0.0f) {
            pending_cu_entry_ = false;
            pending_cu_attempts_ = 0;
        } else if (lua_ready && current_level == "CASA") {
            pending_cu_delay_sec_ -= dt_seconds;
            if (pending_cu_delay_sec_ <= 0.0f) {
                adapter.set_unlock_cu_doors(true);
                adapter.execute_game_lua("if __psycoop_finish_cu_entry then __psycoop_finish_cu_entry() end");
                ++pending_cu_attempts_;
                if (pending_cu_attempts_ >= 3) {
                    pending_cu_entry_ = false;
                    pending_cu_attempts_ = 0;
                } else {
                    pending_cu_delay_sec_ = 0.55f;
                }
            }
        }
    }

    // 8. Smooth post-warp arrival spacing: once a cross-level /tp or F7 warp finishes loading,
    //    gently place the player right beside the teammate they warped to!
    // A scene places the player itself, so wait for it to end.
    if (pending_arrival_target_ < kMaxPlayers && !adapter.is_in_cutscene()) {
        pending_arrival_timeout_sec_ -= dt_seconds;
        const auto& tp = players[pending_arrival_target_];
        if (pending_arrival_timeout_sec_ <= 0.0f || !tp.connected || is_teleport_blocked_by_mode()) {
            pending_arrival_target_ = 0xFF;
            pending_arrival_level_.clear();
        } else if (lua_ready && !last_local_level_.empty() &&
                   last_local_level_ == pending_arrival_level_ &&
                   tp.level_code == last_local_level_ &&
                   interpolators_[pending_arrival_target_].has_state()) {
            Vec3 dest = latest_states_[pending_arrival_target_].position;
            dest.x += 160.0f;
            dest.y += 25.0f;
            adapter.teleport_local_player(dest);
            adapter.play_sound_cue("CensorPortalSwoosh");
            adapter.show_hud_message("[multiplayer] Arrived beside " + tp.display_name + "!");
            pending_arrival_target_ = 0xFF;
            pending_arrival_level_.clear();
        }
    }
}

void CoopNetworkManager::publish_saved_progression(const SavedProgression& delta) {
    merge_saved(saved_, delta);
    if (!connected_) {
        return;
    }

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::SavedDelta, local_global_index_, 0});
    w.write_saved(saved_);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        broadcast_from_host(w.bytes());
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
}

bool CoopNetworkManager::publish_entity_state(const EntityState& state) {
    if (!connected_) return false;
    // Enforce Area-Host authority: only the Area Host of state.level_code may publish updates
    const auto& me = session_.network_players()[local_global_index_];
    if (!me.is_area_host || me.level_code != state.level_code) {
        return false;
    }

    if (!entity_store_.apply(state)) {
        return false;
    }

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::EntitySnapshot, local_global_index_, 0});
    w.write_entity_state(state);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        broadcast_same_level_from_host(w.bytes(), state.level_code, local_global_index_);
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
    return true;
}

bool CoopNetworkManager::publish_collected_entity(const std::string& level_code, const std::string& entity_name) {
    if (!connected_ || level_code.empty() || entity_name.empty()) return false;

    const std::uint32_t eid = hash_entity_name(entity_name);
    const EntityState* existing = entity_store_.find(level_code, eid);
    if (existing && (existing->flags & kEntityCollected)) {
        return false; // Already collected and synced
    }

    EntityState state{};
    state.entity_id = eid;
    state.level_code = level_code;
    state.flags = kEntityCollected;
    state.revision = existing ? (existing->revision + 1) : 1;
    state.entity_name = entity_name;

    if (!entity_store_.apply(state)) {
        return false;
    }

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::EntitySnapshot, local_global_index_, 0});
    w.write_entity_state(state);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        pending_collected_records_.push_back(CollectedRecord{local_global_index_, level_code, entity_name});
        broadcast_same_level_from_host(w.bytes(), level_code, local_global_index_);
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
    return true;
}

void CoopNetworkManager::set_local_character(CharacterId character, EngineAdapter* adapter) {
    local_character_ = character;
    session_.network_players()[local_global_index_].character = character;
    if (adapter) {
        adapter->set_local_character(character);
    }
    if (!connected_) {
        return;
    }

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PlayerCharacter, local_global_index_, 0});
    w.write_u16(static_cast<std::uint16_t>(character));
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        broadcast_from_host(w.bytes());
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
}

bool CoopNetworkManager::try_switch_local_character(CharacterId character, EngineAdapter& adapter) {
    if (char_switch_cooldown_sec_ > 0.0f) {
        const int rem = std::max(1, static_cast<int>(char_switch_cooldown_sec_ + 0.9f));
        adapter.show_hud_message("[multiplayer] Character switch cooldown (" + std::to_string(rem) + "s)...");
        return false;
    }
    char_switch_cooldown_sec_ = char_switch_cooldown_duration_sec_;
    set_local_character(character, &adapter);
    const auto& next = CharacterRegistry::find_by_id(character);
    // Debounce character-switch voice lines by 0.25s so rapid character cycling never
    // overlaps PlaySound/LoadSoundData streams or exhausts OpenAL's voice pool.
    pending_spawn_voice_cues_ = next.joined_spawn_cues();
    pending_spawn_voice_delay_sec_ = 0.25f;
    adapter.show_hud_message("[multiplayer] Character: " + next.display_name + " (F6 to cycle)");
    return true;
}

CharacterId CoopNetworkManager::cycle_local_character(EngineAdapter& adapter) {
    const auto& all = CharacterRegistry::builtins();
    std::size_t idx = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].id == local_character_) {
            idx = (i + 1) % all.size();
            break;
        }
    }
    const auto& next = all[idx];
    try_switch_local_character(next.id, adapter);
    return local_character_;
}

bool CoopNetworkManager::is_teleport_blocked_by_mode(std::string* out_mode_label) const {
    const auto& gst = session_.global_sync_table();
    std::string mode;
    if (auto mv = gst.get("gamemode"); mv && std::holds_alternative<std::string>(*mv)) {
        mode = std::get<std::string>(*mv);
    }
    std::int64_t rstate = 0;
    if (auto rv = gst.get("roundState"); rv && std::holds_alternative<std::int64_t>(*rv)) {
        rstate = std::get<std::int64_t>(*rv);
    }
    if (rstate != 1 && rstate != 2) {
        return false; // Waiting or Ended: free movement/teleport allowed
    }
    if (mode.rfind("mod_", 0) == 0) {   // a game mode from a mod
        if (out_mode_label) {
            const auto name = gst.get("modeName");
            *out_mode_label = name && std::holds_alternative<std::string>(*name) ? std::get<std::string>(*name) : "a mod's game mode";
        }
        return true;
    }
    if (mode == "hide_and_seek" || mode == "hideseek") {
        if (out_mode_label) *out_mode_label = "Hide & Seek";
        return true;
    }
    if (mode == "koth" || mode == "king_of_the_mind" || mode == "king") {
        if (out_mode_label) *out_mode_label = "King of the Mind";
        return true;
    }
    if (mode == "race" || mode == "mental_race") {
        if (out_mode_label) *out_mode_label = "Mental Race";
        return true;
    }
    if (mode == "keep_away" || mode == "crown" || mode == "psychic_crown") {
        if (out_mode_label) *out_mode_label = "Psychic Crown";
        return true;
    }
    if (mode == "floor_is_lava" || mode == "lava") {
        if (out_mode_label) *out_mode_label = "Floor Is Lava";
        return true;
    }
    if (mode == "freeze_tag" || mode == "freeze" || mode == "freezetag") {
        if (out_mode_label) *out_mode_label = "Psychic Freeze Tag";
        return true;
    }
    if (mode == "hot_potato" || mode == "hotpotato" || mode == "potato" || mode == "bomb") {
        if (out_mode_label) *out_mode_label = "Psychic Hot Potato";
        return true;
    }
    if (mode == "battle_royale" || mode == "battleroyale" || mode == "br" || mode == "royale") {
        if (out_mode_label) *out_mode_label = "Psychic Battle Royale";
        return true;
    }
    if (mode == "figment_hunt" || mode == "figmenthunt" || mode == "figment" || mode == "figments") {
        if (out_mode_label) *out_mode_label = "Figment Hunt";
        return true;
    }
    if (mode == "capture_brain" || mode == "scavenger_hunt") {
        if (out_mode_label) {
            *out_mode_label = mode == "capture_brain" ? "Capture the Brain" : "Scavenger Hunt";
        }
        return true;
    }
    return false;
}

std::vector<std::string> CoopNetworkManager::round_maps() const {
    const auto v = session_.global_sync_table().get("huntMaps");
    if (!connected_ || !v || !std::holds_alternative<std::string>(*v) || !is_teleport_blocked_by_mode()) return {};
    std::vector<std::string> out;
    std::istringstream list(std::get<std::string>(*v));
    std::string map;
    while (out.size() < 16 && std::getline(list, map, ',')) {
        if (is_safe_level_name(map) && !is_intro_or_menu_level(map)) out.push_back(map);
    }
    return out;
}

// Portals and /goto don't use the game's own exits, so locked_map() alone doesn't stop them
bool CoopNetworkManager::story_host_leads_travel(EngineAdapter& adapter) const {
    if (!follows_story_host()) return false;
    adapter.show_hud_message("[multiplayer] The host leads the story. You'll follow when they change areas.");
    return true;
}

bool CoopNetworkManager::kept_in_waiting_room(EngineAdapter& adapter) const {
    if (!story_waiting()) return false;
    adapter.play_sound_cue("MenuCancel");
    adapter.show_hud_message("[multiplayer] Everyone is waiting here for the story to start.");
    return true;
}

std::string CoopNetworkManager::locked_map() const {
    const auto& gst = session_.global_sync_table();
    const auto text = [&](const char* key) {
        const auto v = gst.get(key);
        return v && std::holds_alternative<std::string>(*v) ? std::get<std::string>(*v) : std::string();
    };
    if (story_waiting()) return "CAMA";   // the players' own exits are closed, as in a round
    // A mod's game mode may need more than one map
    if (!connected_ || !is_teleport_blocked_by_mode() || text("gamemode").rfind("mod_", 0) == 0) return {};
    if (const auto maps = round_maps(); !maps.empty()) {   // the one the player is on now
        const std::string here = last_local_level_.substr(0, last_local_level_.find("_NIGHT"));
        return std::find(maps.begin(), maps.end(), here) != maps.end() ? here : maps.front();
    }
    const std::string arena = text("arenaLevel");
    return is_safe_level_name(arena) && !is_intro_or_menu_level(arena) ? arena : std::string();
}

std::uint8_t CoopNetworkManager::find_connected_player_by_name(const std::string& query, bool exclude_self) const {
    std::string q;
    for (unsigned char c : query) {
        if (!std::isspace(c)) q.push_back(static_cast<char>(std::tolower(c)));
    }
    if (q.empty()) return 0xFF;

    const auto& players = session_.network_players();
    // Exact case-insensitive match first (also supports "#1".."#16" slot notation)
    if (q[0] == '#' && q.size() >= 2) {
        int slot = std::atoi(q.c_str() + 1) - 1;
        if (slot >= 0 && slot < static_cast<int>(kMaxPlayers)) {
            const auto idx = static_cast<std::uint8_t>(slot);
            if (players[idx].connected && (!exclude_self || idx != local_global_index_)) {
                return idx;
            }
        }
    }
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!players[i].connected) continue;
        if (exclude_self && i == local_global_index_) continue;
        std::string low;
        for (unsigned char c : players[i].display_name) {
            if (!std::isspace(c)) low.push_back(static_cast<char>(std::tolower(c)));
        }
        if (low == q) return i;
    }
    // Unique prefix match
    std::uint8_t prefix_hit = 0xFF;
    int hits = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!players[i].connected) continue;
        if (exclude_self && i == local_global_index_) continue;
        std::string low;
        for (unsigned char c : players[i].display_name) {
            if (!std::isspace(c)) low.push_back(static_cast<char>(std::tolower(c)));
        }
        if (low.rfind(q, 0) == 0) {
            prefix_hit = i;
            ++hits;
        }
    }
    return (hits == 1) ? prefix_hit : 0xFF;
}

bool CoopNetworkManager::teleport_to_teammate(EngineAdapter& adapter) {
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Not connected to a lobby yet.");
        return false;
    }
    std::string blocked_mode;
    if (is_teleport_blocked_by_mode(&blocked_mode)) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Teleporting is disabled during active " + blocked_mode + " rounds!");
        return false;
    }
    if (adapter.is_in_cutscene()) {
        adapter.show_hud_message("[multiplayer] Wait for this scene to end, or use /unstuck.");
        return false;
    }
    const auto& players = session_.network_players();
    std::vector<std::uint8_t> candidates;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (i != local_global_index_ && players[i].connected) {
            candidates.push_back(i);
        }
    }
    if (candidates.empty()) {
        adapter.show_hud_message("[multiplayer] No teammates connected to teleport to.");
        return false;
    }
    // Cycle smoothly through connected teammates on repeated F7 presses
    std::uint8_t target = candidates.front();
    for (std::size_t k = 0; k < candidates.size(); ++k) {
        if (candidates[k] == last_teleport_target_) {
            target = candidates[(k + 1) % candidates.size()];
            break;
        }
    }
    return teleport_to_slot(target, adapter);
}

bool CoopNetworkManager::teleport_to_player(const std::string& query, EngineAdapter& adapter) {
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Not connected to a lobby yet.");
        return false;
    }
    std::string blocked_mode;
    if (is_teleport_blocked_by_mode(&blocked_mode)) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Teleporting is disabled during active " + blocked_mode + " rounds!");
        return false;
    }
    if (adapter.is_in_cutscene()) {
        adapter.show_hud_message("[multiplayer] Wait for this scene to end, or use /unstuck.");
        return false;
    }
    const std::uint8_t target = find_connected_player_by_name(query, true);
    if (target == 0xFF) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Player not found: " + query + " (use /players)");
        return false;
    }
    return teleport_to_slot(target, adapter);
}

bool CoopNetworkManager::teleport_to_slot(std::uint8_t target, EngineAdapter& adapter) {
    last_teleport_target_ = target;
    const auto& players = session_.network_players();
    const auto& tp = players[target];
    // A teammate still watching a scene must not pull the story back to the previous map.
    if (target != 0 && is_coop_gated() && !server_is_dedicated() && tp.level_code != players[0].level_code) {
        adapter.show_hud_message("[multiplayer] Wait for your teammate to reach the host's area.");
        return false;
    }
    if (!tp.level_code.empty() && tp.level_code != last_local_level_ && !is_intro_or_menu_level(tp.level_code)) {
        pending_arrival_target_ = target;
        pending_arrival_level_ = tp.level_code;
        pending_arrival_timeout_sec_ = 12.0f;
        adapter.play_sound_cue("CensorPortalSwoosh");
        adapter.show_hud_message("[multiplayer] Warping to " + tp.display_name + " in " + tp.level_code + "...");
        warp_and_track_level(adapter, tp.level_code);
        return true;
    }
    if (interpolators_[target].has_state()) {
        Vec3 dest = latest_states_[target].position;
        dest.x += 160.0f;
        dest.y += 25.0f;
        adapter.teleport_local_player(dest);
        adapter.play_sound_cue("CensorPortalSwoosh");
        adapter.show_hud_message("[multiplayer] Teleported to " + tp.display_name + "!");
        return true;
    }
    adapter.show_hud_message("[multiplayer] Waiting for " + tp.display_name + "'s position...");
    return false;
}

bool CoopNetworkManager::bring_player_to_host(const std::string& query, EngineAdapter& adapter) {
    if (role_ != NetworkRole::Host) {
        adapter.show_hud_message("[multiplayer] Only the Host can use /bring.");
        return false;
    }
    if (last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
        adapter.show_hud_message("[multiplayer] Enter a world before summoning players.");
        return false;
    }
    const std::uint8_t target = find_connected_player_by_name(query, true);
    if (target == 0xFF || target == 0) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Player not found: " + query + " (use /players)");
        return false;
    }
    Vec3 dest = latest_states_[0].position;
    dest.x += 160.0f;
    dest.y += 25.0f;

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WarpCommand, 0, 0});
    w.write_string(last_local_level_);
    w.write_bool(true);
    w.write_vec3(dest);
    w.write_u8(target);
    w.finalize_header();
    send_packet_to_peer(target, w.bytes());

    const std::string& tname = session_.network_players()[target].display_name;
    adapter.play_sound_cue("CensorPortalSwoosh");
    adapter.show_hud_message("[multiplayer] Brought " + tname + " to " + WorldRegistry::short_label(last_local_level_) + "!");
    return true;
}

bool CoopNetworkManager::goto_world(const std::string& world_query, EngineAdapter& adapter) {
    if (story_host_leads_travel(adapter)) return false;
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Connect to a lobby before using /goto.");
        return false;
    }
    {
        std::string low = world_query;
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (low == "cu" || low == "unconscious" || low == "doors" || low == "collective") {
            return enter_collective_unconscious(adapter);
        }
    }
    const auto resolved = WorldRegistry::resolve_level_code(world_query);
    if (!resolved || !is_safe_level_name(*resolved)) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Unknown world '" + world_query + "'. Type /worlds to list destinations.");
        return false;
    }
    if (*resolved == "CAMA") {
        return return_to_main_hub(adapter);
    }
    if (kept_in_waiting_room(adapter)) return false;
    if (is_coop_gated() && !hub_warp_portal_) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Co-op Gated Mode: unlock areas by playing, or enable Free-Roam Override (/freeroam on) or Hub Warp Portal (/portal).");
        return false;
    }
    std::string blocked_mode;
    const auto maps = round_maps();
    if (is_teleport_blocked_by_mode(&blocked_mode) && std::find(maps.begin(), maps.end(), WorldRegistry::base_code(*resolved)) == maps.end()) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] World travel (/goto) is disabled during active " + blocked_mode + " rounds!");
        return false;
    }
    pending_cu_entry_ = false;
    pending_cu_attempts_ = 0;
    pending_arrival_target_ = 0xFF;
    pending_arrival_level_.clear();
    adapter.play_sound_cue("CensorPortalSwoosh");
    adapter.show_hud_message("[multiplayer] Traveling to " + WorldRegistry::short_label(*resolved) + "...");
    warp_and_track_level(adapter, *resolved);
    return true;
}

bool CoopNetworkManager::return_to_main_hub(EngineAdapter& adapter) {
    if (story_host_leads_travel(adapter)) return false;
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Connect to a lobby before returning to the Main Hub.");
        return false;
    }
    std::string blocked_mode;
    const auto maps = round_maps();
    if (!locked_map().empty() && is_teleport_blocked_by_mode(&blocked_mode) &&
        std::find(maps.begin(), maps.end(), "CAMA") == maps.end()) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] You can't leave the map during " + blocked_mode + " rounds!");
        return false;
    }
    pending_cu_entry_ = false;
    pending_cu_attempts_ = 0;
    pending_arrival_target_ = 0xFF;
    pending_arrival_level_.clear();
    adapter.play_sound_cue("CensorPortalSwoosh");
    adapter.show_hud_message("[multiplayer] Returning to Main Hub (Campgrounds)...");
    warp_and_track_level(adapter, "CAMA");
    return true;
}

bool CoopNetworkManager::enter_collective_unconscious(EngineAdapter& adapter) {
    if (story_host_leads_travel(adapter)) return false;
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Connect to a lobby before entering the Collective Unconscious.");
        return false;
    }
    if (kept_in_waiting_room(adapter)) return false;
    std::string blocked_mode;
    if (is_teleport_blocked_by_mode(&blocked_mode)) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Collective Unconscious travel is disabled during active " + blocked_mode + " rounds.");
        return false;
    }
    if (is_coop_gated() && !unlock_all_items() && !hub_warp_portal_) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Co-op Gated Mode: enable Free-Roam (/freeroam on), Hub Warp Portal (/portal), or All Items (/allitems on) to jump directly to the Collective Unconscious.");
        return false;
    }
    stop_spectate(&adapter, false);
    pending_arrival_target_ = 0xFF;
    pending_arrival_level_.clear();
    if (last_local_level_ != "CASA") {
        pending_cu_entry_ = true;
        pending_cu_delay_sec_ = 0.65f;
        pending_cu_timeout_sec_ = 15.0f;
        pending_cu_attempts_ = 0;
    } else {
        pending_cu_entry_ = false;
        pending_cu_attempts_ = 0;
    }
    adapter.set_unlock_cu_doors(true);
    adapter.play_sound_cue("CensorPortalSwoosh");
    adapter.show_hud_message("[multiplayer] Entering the Collective Unconscious (10 Mental World Doors)...");
    adapter.enter_collective_unconscious();
    return true;
}

std::string CoopNetworkManager::serialize_world_portal(const WorldPortal& portal) {
    if (!portal.active || !is_safe_level_name(portal.source_level) || !is_safe_level_name(portal.dest_level) ||
        !is_sane_world_vec3(portal.position)) {
        return {};
    }
    std::string clean_owner = sanitize_printable_text(portal.owner_name, 24);
    for (char& c : clean_owner) {
        if (c == '|' || c == '\'' || c == '\\') c = ' ';
    }
    if (clean_owner.empty()) clean_owner = "Player";
    char buf[192];
    std::snprintf(buf, sizeof(buf), "%s|%s|%s|%.1f|%.1f|%.1f",
                  clean_owner.c_str(),
                  portal.source_level.c_str(),
                  portal.dest_level.c_str(),
                  portal.position.x,
                  portal.position.y,
                  portal.position.z);
    return std::string(buf);
}

bool CoopNetworkManager::parse_world_portal(std::uint8_t owner_slot, const std::string& raw, WorldPortal& out) {
    out = WorldPortal{};
    if (owner_slot >= kMaxPlayers || raw.empty() || raw.size() > 220) return false;
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= raw.size()) {
        const std::size_t bar = raw.find('|', start);
        if (bar == std::string::npos) {
            parts.push_back(raw.substr(start));
            break;
        }
        parts.push_back(raw.substr(start, bar - start));
        start = bar + 1;
    }
    if (parts.size() != 6) return false;
    if (!is_safe_level_name(parts[1]) || !is_safe_level_name(parts[2])) return false;
    try {
        const float x = std::stof(parts[3]);
        const float y = std::stof(parts[4]);
        const float z = std::stof(parts[5]);
        const Vec3 pos{x, y, z};
        if (!is_sane_world_vec3(pos)) return false;
        out.owner_index = owner_slot;
        out.owner_name = sanitize_printable_text(parts[0], 24);
        if (out.owner_name.empty()) out.owner_name = "Player " + std::to_string(owner_slot);
        out.source_level = parts[1];
        out.dest_level = parts[2];
        out.position = pos;
        out.active = true;
        return true;
    } catch (...) {
        return false;
    }
}

std::optional<WorldPortal> CoopNetworkManager::active_world_portal(std::uint8_t owner_slot) const {
    if (owner_slot >= kMaxPlayers) return std::nullopt;
    const auto v = session_.global_sync_table().get("portal_" + std::to_string(owner_slot));
    if (!v || !std::holds_alternative<std::string>(*v)) return std::nullopt;
    WorldPortal p{};
    if (!parse_world_portal(owner_slot, std::get<std::string>(*v), p)) return std::nullopt;
    return p;
}

std::vector<WorldPortal> CoopNetworkManager::list_world_portals_in_level(const std::string& level_code) const {
    std::vector<WorldPortal> out;
    if (level_code.empty()) return out;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (auto p = active_world_portal(i)) {
            if (p->source_level == level_code) {
                out.push_back(*p);
            }
        }
    }
    return out;
}

bool CoopNetworkManager::drop_world_portal(const std::string& dest_query, EngineAdapter& adapter) {
    if (story_host_leads_travel(adapter)) return false;
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Connect to a lobby before opening a Psychic Portal.");
        return false;
    }
    if (kept_in_waiting_room(adapter)) return false;
    const std::string cur_level = normalize_observed_level(adapter.get_current_level_code());
    if (cur_level.empty() || !is_safe_level_name(cur_level) || is_intro_or_menu_level(cur_level)) {
        adapter.show_hud_message("[multiplayer] Enter a playable map before dropping a Psychic Portal.");
        return false;
    }

    std::string dest_code = "CAMA";
    if (!dest_query.empty()) {
        std::string lower = dest_query;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "town" || lower == "hub" || lower == "camp") {
            dest_code = "CAMA";
        } else if (lower == "cu" || lower == "unconscious" || lower == "doors" || lower == "collective") {
            dest_code = "CU";
        } else if (auto resolved = WorldRegistry::resolve_level_code(dest_query)) {
            dest_code = *resolved;
        } else {
            adapter.play_sound_cue("MenuCancel");
            adapter.show_hud_message("[multiplayer] Unknown portal destination '" + dest_query + "'. Type /worlds to list maps.");
            return false;
        }
    }

    if (dest_code != "CAMA" || !locked_map().empty()) {
        std::string blocking_mode;
        if (is_teleport_blocked_by_mode(&blocking_mode)) {
            adapter.play_sound_cue("MenuCancel");
            adapter.show_hud_message("[multiplayer] Destination portals are disabled during active " + blocking_mode + " rounds" +
                                     (locked_map().empty() ? " (Town Portal to Hub still works!)." : "."));
            return false;
        }
        if (is_coop_gated() && !hub_warp_portal_ && !(dest_code == "CU" && unlock_all_items())) {
            adapter.play_sound_cue("MenuCancel");
            adapter.show_hud_message("[multiplayer] Co-op Gated Mode: drop a Town Portal to Main Hub (/townportal) or enable /portal or /freeroam on for any-map portals.");
            return false;
        }
    }

    const PlayerState me = adapter.read_local_player_state();
    const float rad = me.rotation_deg.y * 0.0174532925f;
    const Vec3 drop_pos{
        me.position.x + std::sin(rad) * 180.0f,
        me.position.y + 95.0f,
        me.position.z + std::cos(rad) * 180.0f,
    };
    if (!is_sane_world_vec3(drop_pos)) return false;

    const std::string friendly = (dest_code == "CU")
                                     ? std::string("Collective Unconscious (Mental Doors)")
                                     : WorldRegistry::friendly_name(dest_code);
    adapter.play_sound_cue("CensorPortalSwoosh");

    if (role_ == NetworkRole::Host) {
        WorldPortal p{};
        p.owner_index = local_global_index_;
        p.owner_name = local_name_.empty() ? "Host" : local_name_;
        p.source_level = cur_level;
        p.dest_level = dest_code;
        p.position = drop_pos;
        p.active = true;
        session_.global_sync_table().set("portal_" + std::to_string(local_global_index_), serialize_world_portal(p));
        const std::string kind = (dest_code == "CAMA") ? "Town Portal" : (dest_code == "CU" ? "Collective Unconscious Door" : "Psychic Portal");
        send_chat(p.owner_name + " opened a " + kind + " -> " + friendly + "! Walk up and press [E] to enter.");
    } else {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PortalAction, local_global_index_, 0});
        w.write_u8(1); // open
        w.write_string(cur_level);
        w.write_string(dest_code);
        w.write_vec3(drop_pos);
        w.finalize_header();
        send_packet_to_host(w.bytes());
        adapter.show_hud_message("[multiplayer] Opening Psychic Portal -> " + friendly + "...");
    }
    return true;
}

bool CoopNetworkManager::close_local_world_portal(EngineAdapter* adapter) {
    if (!connected_) return false;
    if (role_ == NetworkRole::Host) {
        session_.global_sync_table().set("portal_" + std::to_string(local_global_index_), std::string(""));
        if (adapter) {
            adapter->play_sound_cue("MenuCancel");
            adapter->show_hud_message("[multiplayer] Closed your Psychic Portal.");
        }
    } else {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PortalAction, local_global_index_, 0});
        w.write_u8(0); // close
        w.write_string("");
        w.write_string("");
        w.write_vec3(Vec3{});
        w.finalize_header();
        send_packet_to_host(w.bytes());
        if (adapter) {
            adapter->play_sound_cue("MenuCancel");
            adapter->show_hud_message("[multiplayer] Closing your Psychic Portal...");
        }
    }
    return true;
}

bool CoopNetworkManager::drop_team_checkpoint(EngineAdapter& adapter) {
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Connect to a lobby before placing a Team Checkpoint.");
        return false;
    }
    std::string blocked_mode;
    if (is_teleport_blocked_by_mode(&blocked_mode)) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Team Checkpoints are disabled during active " + blocked_mode + " rounds.");
        return false;
    }
    const std::string cur_level = normalize_observed_level(adapter.get_current_level_code());
    if (cur_level.empty() || !is_safe_level_name(cur_level) || is_intro_or_menu_level(cur_level)) {
        adapter.show_hud_message("[multiplayer] Enter a playable map before placing a Team Checkpoint.");
        return false;
    }
    const PlayerState me = adapter.read_local_player_state();
    if (!is_sane_world_vec3(me.position)) return false;

    const std::string owner = local_name_.empty() ? (role_ == NetworkRole::Host ? "Host" : "Player") : local_name_;
    adapter.play_sound_cue("Find_PSI");
    if (role_ == NetworkRole::Host) {
        auto& g = session_.global_sync_table();
        g.set("cpLevel", cur_level);
        g.set("cpOwner", owner);
        g.set("cpX", static_cast<double>(me.position.x));
        g.set("cpY", static_cast<double>(me.position.y));
        g.set("cpZ", static_cast<double>(me.position.z));
        adapter.sync_team_checkpoint(cur_level, owner, me.position);
        send_chat(owner + " placed a Team Checkpoint in " + WorldRegistry::short_label(cur_level) + "! Use /returncp or F2 to warp back.");
    } else {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PortalAction, local_global_index_, 0});
        w.write_u8(2); // set team checkpoint
        w.write_string(cur_level);
        w.write_string("");
        w.write_vec3(me.position);
        w.finalize_header();
        send_packet_to_host(w.bytes());
        adapter.show_hud_message("[multiplayer] Placing Team Checkpoint in " + WorldRegistry::short_label(cur_level) + "...");
    }
    return true;
}

bool CoopNetworkManager::warp_to_team_checkpoint(EngineAdapter& adapter) {
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Connect to a lobby first.");
        return false;
    }
    std::string blocked_mode;
    if (is_teleport_blocked_by_mode(&blocked_mode)) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Checkpoint warp is disabled during active " + blocked_mode + " rounds.");
        return false;
    }
    const auto cp = active_team_checkpoint();
    if (!cp) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] No Team Checkpoint set yet! Drop one with /checkpoint (or F2).");
        return false;
    }
    const std::string cur_level = normalize_observed_level(adapter.get_current_level_code());
    if (cur_level != cp->level_code) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Team Checkpoint is in " + WorldRegistry::short_label(cp->level_code) +
                                 " (enter that map first or warp there).");
        return false;
    }
    Vec3 dest = cp->position;
    dest.y += 20.0f;
    adapter.teleport_local_player(dest);
    adapter.play_sound_cue("CensorPortalSwoosh");
    adapter.show_hud_message("[multiplayer] Warped to " + cp->owner_name + "'s Team Checkpoint!");
    return true;
}

bool CoopNetworkManager::clear_team_checkpoint(EngineAdapter* adapter) {
    if (!connected_) return false;
    if (role_ == NetworkRole::Host) {
        auto& g = session_.global_sync_table();
        g.set("cpLevel", std::string(""));
        g.set("cpOwner", std::string(""));
        if (adapter) {
            adapter->clear_team_checkpoint();
            adapter->play_sound_cue("MenuCancel");
            adapter->show_hud_message("[multiplayer] Cleared the active Team Checkpoint.");
        }
        send_chat("Team Checkpoint cleared.");
    } else {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PortalAction, local_global_index_, 0});
        w.write_u8(3); // clear team checkpoint
        w.write_string("");
        w.write_string("");
        w.write_vec3(Vec3{});
        w.finalize_header();
        send_packet_to_host(w.bytes());
        if (adapter) {
            adapter->play_sound_cue("MenuCancel");
            adapter->show_hud_message("[multiplayer] Clearing Team Checkpoint...");
        }
    }
    return true;
}

std::optional<TeamCheckpoint> CoopNetworkManager::active_team_checkpoint() const {
    const auto& g = session_.global_sync_table();
    auto lv = g.get("cpLevel");
    if (!lv || !std::holds_alternative<std::string>(*lv)) return std::nullopt;
    const std::string lvl = std::get<std::string>(*lv);
    if (lvl.empty() || !is_safe_level_name(lvl)) return std::nullopt;
    TeamCheckpoint cp{};
    cp.level_code = lvl;
    if (auto ov = g.get("cpOwner"); ov && std::holds_alternative<std::string>(*ov)) {
        cp.owner_name = std::get<std::string>(*ov);
    }
    auto read_f = [&](const char* k) -> float {
        auto v = g.get(k);
        if (!v) return 0.0f;
        if (std::holds_alternative<double>(*v)) return static_cast<float>(std::get<double>(*v));
        if (std::holds_alternative<std::int64_t>(*v)) return static_cast<float>(std::get<std::int64_t>(*v));
        return 0.0f;
    };
    cp.position = Vec3{read_f("cpX"), read_f("cpY"), read_f("cpZ")};
    if (!is_sane_world_vec3(cp.position)) return std::nullopt;
    cp.active = true;
    return cp;
}

bool CoopNetworkManager::enter_world_portal(std::uint8_t owner_slot, EngineAdapter& adapter) {
    if (story_host_leads_travel(adapter)) return false;
    const auto portal = active_world_portal(owner_slot);
    if (!portal) {
        adapter.show_hud_message("[multiplayer] That Psychic Portal has closed.");
        return false;
    }
    const std::string cur_level = normalize_observed_level(adapter.get_current_level_code());
    if (portal->source_level != cur_level) {
        return false;
    }
    const std::string friendly = (portal->dest_level == "CU")
                                     ? std::string("Collective Unconscious (Mental Doors)")
                                     : WorldRegistry::friendly_name(portal->dest_level);
    adapter.show_hud_message("[multiplayer] Stepping through " + portal->owner_name + "'s Portal -> " + friendly + "!");
    if (portal->dest_level == "CAMA") {
        return return_to_main_hub(adapter);
    }
    if (portal->dest_level == "CU") {
        return enter_collective_unconscious(adapter);
    }
    return goto_world(portal->dest_level, adapter);
}

bool CoopNetworkManager::unstuck_local_player(EngineAdapter& adapter) {
    if (!connected_ || last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
        adapter.show_hud_message("[multiplayer] Enter a playable world before using /unstuck.");
        return false;
    }
    if (unstuck_cooldown_sec_ > 0.0f) {
        const int rem = std::max(1, static_cast<int>(unstuck_cooldown_sec_ + 0.9f));
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] /unstuck cooldown (" + std::to_string(rem) + "s)...");
        return false;
    }
    unstuck_cooldown_sec_ = unstuck_cooldown_duration_sec_;
    adapter.execute_game_lua("if __psycoop_leave_scene then __psycoop_leave_scene() end");

    const PlayerState me = adapter.read_local_player_state();
    Vec3 dest = me.position;
    bool nudged_to_teammate = false;

    // In Co-op (or Waiting/Ended), prefer moving gently beside a nearby same-level teammate if within 20m
    if (!is_teleport_blocked_by_mode()) {
        const auto& players = session_.network_players();
        float best_dist = 2000.0f;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (i == local_global_index_ || !players[i].connected) continue;
            if (players[i].level_code != last_local_level_ || !interpolators_[i].has_state()) continue;
            const float d = vec3_dist(me.position, latest_states_[i].position);
            if (d > 80.0f && d < best_dist) {
                best_dist = d;
                dest = latest_states_[i].position;
                dest.x += 120.0f;
                dest.y += 45.0f;
                nudged_to_teammate = true;
            }
        }
    }
    if (!nudged_to_teammate) {
        dest.y += 180.0f;
        dest.x += 35.0f;
    }
    adapter.teleport_local_player(dest);
    adapter.play_sound_cue("CensorPortalSwoosh");
    adapter.show_hud_message(nudged_to_teammate
                                 ? "[multiplayer] Unstuck! Repositioned beside a nearby teammate."
                                 : "[multiplayer] Unstuck! Nudged upward to clear geometry.");
    return true;
}

bool CoopNetworkManager::kick_player(const std::string& query,
                                     const std::string& reason,
                                     EngineAdapter& adapter,
                                     bool ban) {
    if (role_ != NetworkRole::Host) {
        adapter.show_hud_message("[multiplayer] Only the Host can kick or ban players.");
        return false;
    }
    const std::uint8_t target = find_connected_player_by_name(query, true);
    if (target == 0xFF || target == 0) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Player not found: " + query + " (use /players)");
        return false;
    }
    const std::string tname = session_.network_players()[target].display_name;
    const std::string clean_reason = sanitize_printable_text(reason, 64);
    const std::string final_reason = !clean_reason.empty()
                                         ? clean_reason
                                         : (ban ? "Banned by Host" : "Kicked by Host");
    if (ban) {
        std::string ban_key;
        if (relay_enabled_) {
            ban_key = "relay:";
            // The name they asked for is what they'll send again, not the "(2)" shown in the room
            for (unsigned char c : peer_requested_names_[target]) ban_key.push_back(static_cast<char>(std::tolower(c)));
        } else {
            ban_key = peer_endpoints_[target].ip;
        }
        if (!ban_key.empty()) {
            banned_peers_.insert(ban_key);
        }
    }

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PeerDisconnect, 0, 0});
    w.write_u8(target);
    w.write_string(final_reason);
    w.finalize_header();
    for (int rep = 0; rep < 3; ++rep) {
        send_now_to_peer(target, w.bytes());
    }

    disconnect_peer(target, adapter, true);
    adapter.play_sound_cue("AlertDefault");
    const std::string verb = ban ? "banned" : "kicked";
    send_chat(tname + " was " + verb + " by Host (" + final_reason + ").");
    // Online players have no lasting identity, so a ban there only knows their name
    if (ban && relay_enabled_) {
        adapter.show_hud_message("[multiplayer] Online bans go by name. Use /lock on to stop new joins.");
    }
    return true;
}

std::size_t CoopNetworkManager::clear_bans(EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) {
        if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can manage bans.");
        return 0;
    }
    const std::size_t n = banned_peers_.size();
    banned_peers_.clear();
    if (adapter) {
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message("[multiplayer] Cleared " + std::to_string(n) + " session ban(s).");
    }
    return n;
}

void CoopNetworkManager::set_lobby_locked(bool locked, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host) {
        if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can lock or unlock the lobby.");
        return;
    }
    lobby_locked_ = locked;
    session_.global_sync_table().set("lobby_locked", lobby_locked_);
    if (adapter) {
        adapter->play_sound_cue("MenuPopup");
        adapter->show_hud_message(lobby_locked_ ? "[multiplayer] Lobby LOCKED (new players cannot join)."
                                                : "[multiplayer] Lobby UNLOCKED (new players can join).");
    }
    send_chat(lobby_locked_ ? "Lobby is now LOCKED by Host." : "Lobby is now UNLOCKED by Host.");
}

CoopNetworkManager::StoryStart CoopNetworkManager::story_start() const {
    const auto v = session_.global_sync_table().get("storyStart");
    const std::int64_t n = v && std::holds_alternative<std::int64_t>(*v) ? std::get<std::int64_t>(*v) : 0;
    return n >= 1 && n <= 3 ? static_cast<StoryStart>(n) : StoryStart::None;
}

void CoopNetworkManager::set_story_start(StoryStart value) {
    session_.global_sync_table().set("storyStart", static_cast<std::int64_t>(value));
}

// Where the story starts, or empty when the host hasn't said
std::string CoopNetworkManager::story_level() const {
    const auto v = session_.global_sync_table().get("storyLevel");
    const std::string level = v && std::holds_alternative<std::string>(*v) ? std::get<std::string>(*v) : std::string();
    return is_safe_level_name(level) && !is_intro_or_menu_level(level) ? level : std::string();
}

bool CoopNetworkManager::story_waiting() const {
    return connected_ && story_start() == StoryStart::Waiting;
}

bool CoopNetworkManager::start_story_now(EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host || !story_waiting()) return false;
    story_start_now_ = true;
    if (adapter) adapter->play_sound_cue("GoalAppear");
    return true;
}

void CoopNetworkManager::stage_story(EngineAdapter& adapter) {
    std::vector<WorldEvent> story;
    for (const auto& dkey : world_event_order_) {
        const auto it = world_events_.find(dkey);
        if (it != world_events_.end() && it->second.kind == WorldEventKind::SavedVar) story.push_back(it->second);
    }
    adapter.stage_story(story);
}

void CoopNetworkManager::tick_story_wait(EngineAdapter& adapter, const std::string& current_level, float dt) {
    // A load that the game ignored is asked for again. Ticks stop while one is running.
    if (!story_pending_level_.empty()) {
        if (current_level == story_pending_level_) {
            story_pending_level_.clear();
        } else {
            story_pending_sec_ += dt;
            const float wait = is_intro_or_menu_level(current_level) ? 3.0f : 10.0f;
            if (story_pending_sec_ >= wait && !current_level.empty()) warp_to_story(adapter);
        }
    }
    if (role_ != NetworkRole::Host) return;
    if (story_start() == StoryStart::Starting) {
        // The last host may have left as the story started, before this player followed
        if (!story_begun_ && !current_level.empty()) begin_story(adapter);
        else if (story_begun_ && story_pending_level_.empty()) set_story_start(StoryStart::Started);
    }
    if (!story_waiting()) return;

    const auto stop_countdown = [&] {
        story_countdown_ = false;
        countdown_active_ = false;
        countdown_remaining_sec_ = 0.0f;
        last_published_countdown_ = -1;
        session_.global_sync_table().set("countdownSec", static_cast<std::int64_t>(-1));
    };
    if (!gamemode_.empty() && gamemode_ != "coop") {   // the host picked another mode instead
        if (story_countdown_) stop_countdown();
        story_start_now_ = false;
        set_story_start(StoryStart::None);
        return;
    }
    if (current_level.empty() || is_intro_or_menu_level(current_level)) return;

    bool everyone = true;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const auto& p = session_.network_players()[i];
        if (!p.connected) continue;
        const auto ready = session_.player_sync_table(i).get("ready");
        const bool here = i == local_global_index_ || (!p.level_code.empty() && !is_intro_or_menu_level(p.level_code));
        if (!here || !ready || !std::holds_alternative<bool>(*ready) || !std::get<bool>(*ready)) everyone = false;
    }
    if (!everyone && !story_start_now_) {
        if (story_countdown_) {
            stop_countdown();
            send_chat("Waiting again, because not everyone is ready.");
        }
        return;
    }
    if (!story_countdown_) {
        story_countdown_ = true;
        start_countdown(5, &adapter);
        return;
    }
    if (countdown_active_ && countdown_remaining_sec_ > 0.0f) return;
    stop_countdown();
    story_start_now_ = false;
    begin_story(adapter);
}

// Plays the opening movie, if the host wants it, and loads the first level as a new game.
void CoopNetworkManager::begin_story(EngineAdapter& adapter) {
    story_begun_ = true;
    if (role_ == NetworkRole::Host) {
        story_intro_played_ = true;
        set_story_start(StoryStart::Starting);
    }
    stop_spectate(&adapter, false);
    session_.player_sync_table(local_global_index_).set("ready", false);
    start_level_ = story_level();
    last_played_level_.clear();
    story_pending_level_ = start_level_;
    // The others start on this, and only frames that keep the connection alive run during the movie
    flush_dirty_sync_tables();
    flush_channels(adapter, 0.0f);
    if (global_flag(session_, "storyMovie", false)) {
        adapter.show_hud_message("[multiplayer] Playing Psychonauts opening story cutscene...");
        adapter.allow_story_movie();
        playing_movie_ = true;
        adapter.play_story_intro_video();
        playing_movie_ = false;
    }
    adapter.show_hud_message("[multiplayer] Loading " + WorldRegistry::friendly_name(start_level_) + "...");
    warp_to_story(adapter);
}

void CoopNetworkManager::warp_to_story(EngineAdapter& adapter) {
    story_pending_sec_ = 0.0f;
    stage_story(adapter);
    adapter.execute_game_lua("__psycoop_fresh_story = 1");
    warp_and_track_level(adapter, story_pending_level_);
}

bool CoopNetworkManager::local_ready() const {
    if (!connected_) return false;
    auto v = session_.player_sync_table(local_global_index_).get("ready");
    return v && std::holds_alternative<bool>(*v) && std::get<bool>(*v);
}

bool CoopNetworkManager::toggle_local_ready(EngineAdapter& adapter) {
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Connect to a lobby before marking ready.");
        return false;
    }
    const bool next = !local_ready();
    session_.player_sync_table(local_global_index_).set("ready", next);
    adapter.play_sound_cue(next ? "MenuPopup" : "MenuCancel");
    adapter.show_hud_message(next ? "[multiplayer] You are READY! (/ready to cancel)"
                                  : "[multiplayer] Ready status cleared.");
    return next;
}

bool CoopNetworkManager::send_ping(EngineAdapter& adapter) {
    if (!connected_ || last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
        adapter.show_hud_message("[multiplayer] Join a world before dropping a psychic ping (F5).");
        return false;
    }
    const PlayerState st = adapter.read_local_player_state();
    ActivePing ping{};
    ping.sender_index = local_global_index_;
    ping.sender_name = local_name_.empty() ? "Player" : local_name_;
    ping.level_code = last_local_level_;
    ping.position = st.position;
    ping.remaining_sec = 8.0f;

    active_pings_.erase(
        std::remove_if(active_pings_.begin(), active_pings_.end(),
                       [&](const ActivePing& p) { return p.sender_index == ping.sender_index; }),
        active_pings_.end());
    active_pings_.push_back(ping);

    std::string safe_label;
    for (char c : sanitize_printable_text(ping.sender_name, 24)) {
        if (c == '\'' || c == '\\' || c == '"') safe_label.push_back('\\');
        safe_label.push_back(c);
    }
    char lua_buf[512];
    std::snprintf(lua_buf, sizeof(lua_buf),
                  "if __psycoop_show_ping then __psycoop_show_ping(%u, %.2f, %.2f, %.2f, '%s') end",
                  static_cast<unsigned>(ping.sender_index),
                  ping.position.x, ping.position.y, ping.position.z,
                  safe_label.c_str());
    adapter.execute_game_lua(lua_buf);
    const auto& cdef = CharacterRegistry::find_by_id(local_character_);
    adapter.play_random_sound_cue(cdef.sfx_ping.empty() ? "Find_PSI" : cdef.sfx_ping);
    adapter.show_hud_message("[multiplayer] Dropped psychic ping beacon! (F5)");

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PlayerPing, local_global_index_, 0});
    w.write_string(ping.level_code);
    w.write_vec3(ping.position);
    w.finalize_header();
    if (role_ == NetworkRole::Host) {
        broadcast_same_level_from_host(w.bytes(), ping.level_code, local_global_index_);
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
    return true;
}

const CoopNetworkManager::EmoteWheelSlotInfo& CoopNetworkManager::emote_wheel_slot(int slot) {
    static constexpr EmoteWheelSlotInfo kWheelSlots[kEmoteWheelCount] = {
        {"wave",   "Wave",   "Hey everyone! Over here!",    false, true},
        {"cheer",  "Cheer",  "Awesome teamwork! Let's go!", false, true},
        {"dance",  "Dance",  "Time to groove!",             false, false},
        {"taunt",  "Taunt",  "Come and get me!",            false, false},
        {"laugh",  "Laugh",  "Haha! That was awesome!",     false, false},
        {"help",   "Help",   "Need backup over here!",      true,  false},
        {"follow", "Follow", "Follow me! I know the way!",  false, false},
        {"gg",     "GG",     "GG! Well played everyone!",   false, false},
    };
    const int idx = ((slot % kEmoteWheelCount) + kEmoteWheelCount) % kEmoteWheelCount;
    return kWheelSlots[idx];
}

bool CoopNetworkManager::send_wheel_emote(int slot, EngineAdapter& adapter) {
    if (!connected_ || last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
        return false;
    }
    const int idx = ((slot % kEmoteWheelCount) + kEmoteWheelCount) % kEmoteWheelCount;
    const auto& info = emote_wheel_slot(idx);
    const auto& cdef = CharacterRegistry::find_by_id(local_character_);
    const auto voice = CharacterRegistry::select_emote_voice(cdef, idx);
    const std::string anim_path = CharacterRegistry::select_emote_anim(cdef, idx);
    if (emote_voice_cooldown_sec_ <= 0.0f) {
        preload_voice_bank(adapter, voice.bank);
        adapter.play_priority_sound_cue(voice.cue);
        emote_voice_cooldown_sec_ = 1.2f;
    }
    if (!anim_path.empty()) {
        std::string safe_anim;
        safe_anim.reserve(anim_path.size());
        for (unsigned char ch : anim_path) {
            if (ch >= 0x20 && ch <= 0x7E && ch != '\'' && ch != '\\') safe_anim.push_back(static_cast<char>(ch));
        }
        adapter.execute_game_lua("if __psycoop_local_emote_fx then __psycoop_local_emote_fx('" + safe_anim + "', " +
                                 std::to_string(emote_anim_ticks(anim_path)) + ") end");
    } else {
        adapter.execute_game_lua("if __psycoop_local_emote_fx then __psycoop_local_emote_fx() end");
    }

    // Co-op Psychic Rally: cheering near teammates in Co-op restores +2 Mental Health (5s cooldown)
    if (info.coop_rally) {
        std::string active_mode;
        if (auto mv = session_.global_sync_table().get("gamemode"); mv && std::holds_alternative<std::string>(*mv)) {
            active_mode = std::get<std::string>(*mv);
        }
        const bool is_coop = active_mode.empty() || active_mode == "coop" ||
                             active_mode == "boss_rush" || active_mode == "bossrush";
        if (is_coop && coop_rally_cooldown_sec_ <= 0.0f && has_player_state(local_global_index_)) {
            const auto& players = session_.network_players();
            const Vec3 my_pos = latest_states_[local_global_index_].position;
            bool teammate_near = false;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (i == local_global_index_ || !players[i].connected) continue;
                if (players[i].level_code != last_local_level_ || !has_player_state(i)) continue;
                if (vec3_dist(my_pos, latest_states_[i].position) <= 400.0f) {
                    teammate_near = true;
                    break;
                }
            }
            if (teammate_near) {
                coop_rally_cooldown_sec_ = 5.0f;
                adapter.play_sound_cue("RankUpPsi");
                adapter.execute_game_lua("if __psycoop_coop_rally_heal then __psycoop_coop_rally_heal() end");
                adapter.show_hud_message("[multiplayer] Psychic Rally! Encouraged nearby teammates (+2 Mental Health)!");
            }
        }
    }
    if (info.drop_ping) {
        send_ping(adapter);
    }
    if (idx == 3 && (cdef.id == CharacterId::BobbyZilch || cdef.uses_raz_rig)) {
        send_chat("Eh, eh-eh! Eh, eh, eheh!");
    } else {
        send_chat(info.chat_msg);
    }
    return true;
}

void CoopNetworkManager::send_quick_emote(EngineAdapter& adapter) {
    const int slot = static_cast<int>(quick_emote_cursor_ % kEmoteWheelCount);
    quick_emote_cursor_ = static_cast<std::uint8_t>((quick_emote_cursor_ + 1) % kEmoteWheelCount);
    (void)send_wheel_emote(slot, adapter);
}

bool CoopNetworkManager::send_tactical_emote(const std::string& emote_id, EngineAdapter& adapter) {
    if (!connected_ || last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
        return false;
    }
    std::string e = emote_id;
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (e == "wave" || e == "hi" || e == "hello") return send_wheel_emote(0, adapter);
    if (e == "cheer" || e == "yay" || e == "nice") return send_wheel_emote(1, adapter);
    if (e == "dance" || e == "groove") return send_wheel_emote(2, adapter);
    if (e == "taunt" || e == "bringit") return send_wheel_emote(3, adapter);
    if (e == "laugh" || e == "haha" || e == "lol") return send_wheel_emote(4, adapter);
    if (e == "help" || e == "sos" || e == "medic") return send_wheel_emote(5, adapter);
    if (e == "follow" || e == "come") return send_wheel_emote(6, adapter);
    if (e == "gg" || e == "wp") return send_wheel_emote(7, adapter);
    if (e == "boss" || e == "attack") {
        const auto& cdef = CharacterRegistry::find_by_id(local_character_);
        adapter.play_sound_cue(CharacterRegistry::select_emote_voice_cue(cdef, 3));
        const std::string anim_path = CharacterRegistry::select_emote_anim(cdef, 3);
        adapter.execute_game_lua("if __psycoop_local_emote_fx then __psycoop_local_emote_fx('" + anim_path + "') end");
        send_chat("Focus the boss! Watch its aggro!");
        return true;
    }
    return false;
}

void CoopNetworkManager::set_photo_mode(bool enabled, EngineAdapter* adapter) {
    photo_mode_ = enabled;
    if (adapter) {
        adapter->set_photo_mode(enabled);
        adapter->play_sound_cue(enabled ? "MenuPopup" : "MenuCancel");
        if (!enabled) {
            adapter->show_hud_message("[multiplayer] Photo Mode OFF - HUD restored.");
        }
    }
}

void CoopNetworkManager::set_show_radar(bool enabled, EngineAdapter* adapter) {
    show_radar_ = enabled;
    if (adapter) {
        adapter->play_sound_cue(enabled ? "MenuPopup" : "MenuCancel");
        adapter->show_hud_message(enabled
                                      ? "[multiplayer] Psychic Compass Radar: ON (/radar off to hide)."
                                      : "[multiplayer] Psychic Compass Radar: OFF (/radar on to restore).");
    }
}

void CoopNetworkManager::set_compact_hud(bool enabled, EngineAdapter* adapter) {
    compact_hud_ = enabled;
    if (adapter) {
        adapter->play_sound_cue(enabled ? "MenuPopup" : "MenuCancel");
        adapter->show_hud_message(enabled
                                      ? "[multiplayer] HUD Layout: COMPACT (bottom hotkey bar hidden; /compacthud off for Standard)."
                                      : "[multiplayer] HUD Layout: STANDARD (full status bar and hotkey strip).");
    }
}

std::string CoopNetworkManager::spectate_target_name() const {
    if (spectate_target_slot_ >= kMaxPlayers) return {};
    const auto& p = session_.network_players()[spectate_target_slot_];
    return p.connected ? p.display_name : std::string{};
}

bool CoopNetworkManager::is_spectate_allowed_by_mode(std::string* out_mode_label) const {
    std::string blocked_mode;
    if (!is_teleport_blocked_by_mode(&blocked_mode)) {
        return true;
    }
    // Eliminated / caught players (Floor Is Lava, classic Hide & Seek) may spectate surviving teammates!
    const auto caught = session_.player_sync_table(local_global_index_).get("isCaught");
    if (caught && std::holds_alternative<bool>(*caught) && std::get<bool>(*caught)) {
        return true;
    }
    if (out_mode_label) *out_mode_label = blocked_mode;
    return false;
}

bool CoopNetworkManager::glimpse(EngineAdapter& adapter, std::uint8_t target) {
    const auto& players = session_.network_players();
    if (!connected_ || target >= kMaxPlayers || target == local_global_index_ || is_spectating() || !players[target].connected ||
        last_local_level_.empty() || players[target].level_code != last_local_level_ || !has_player_state(target) ||
        !has_player_state(local_global_index_)) return false;
    spectate_saved_pos_ = latest_states_[local_global_index_].position;
    spectate_saved_level_ = last_local_level_;
    spectate_target_slot_ = target;
    glimpse_sec_ = kGlimpseSec;
    adapter.set_local_controls_paused(true);
    adapter.play_sound_cue("Clairvoyance");
    return true;
}

void CoopNetworkManager::stop_spectate(EngineAdapter* adapter, bool restore_position) {
    const bool was_spec = (spectate_target_slot_ != 0xFF);
    glimpse_sec_ = 0.0f;
    spectate_target_slot_ = 0xFF;
    if (!was_spec) return;
    if (adapter) {
        adapter->execute_game_lua("if __psycoop_spectate_stop then __psycoop_spectate_stop() end");
        adapter->set_local_controls_paused(false);
        if (restore_position && !spectate_saved_level_.empty() && spectate_saved_level_ == last_local_level_) {
            adapter->teleport_local_player(spectate_saved_pos_);
        }
        adapter->play_sound_cue("MenuCancel");
        adapter->show_hud_message("[multiplayer] Exited Spectate Mode.");
    }
    spectate_saved_level_.clear();
}

bool CoopNetworkManager::toggle_spectate(EngineAdapter& adapter, const std::string& target_query) {
    if (!connected_ || last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
        return false;
    }
    std::string q = target_query;
    for (char& c : q) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (q == "off" || q == "stop" || q == "exit") {
        stop_spectate(&adapter, true);
        return true;
    }
    std::string blocked_mode;
    if (!is_spectate_allowed_by_mode(&blocked_mode)) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Spectate is disabled for active players during " + blocked_mode + " rounds.");
        return false;
    }
    const auto& players = session_.network_players();
    std::vector<std::uint8_t> candidates;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (i == local_global_index_ || !players[i].connected) continue;
        if (players[i].level_code == last_local_level_ && has_player_state(i)) {
            candidates.push_back(i);
        }
    }
    if (candidates.empty()) {
        if (spectate_target_slot_ != 0xFF) {
            stop_spectate(&adapter, true);
            return true;
        }
        adapter.show_hud_message("[multiplayer] No teammates in your current level to spectate.");
        return false;
    }
    std::uint8_t chosen = 0xFF;
    if (!q.empty() && q != "next") {
        const std::uint8_t by_name = find_connected_player_by_name(target_query, true);
        if (by_name < kMaxPlayers && players[by_name].level_code == last_local_level_ && has_player_state(by_name)) {
            chosen = by_name;
        } else {
            adapter.show_hud_message("[multiplayer] Player '" + target_query + "' is not in your current level.");
            return false;
        }
    } else if (spectate_target_slot_ != 0xFF) {
        if (q != "next" && candidates.size() == 1) {
            stop_spectate(&adapter, true);
            return true;
        }
        auto it = std::find(candidates.begin(), candidates.end(), spectate_target_slot_);
        if (it == candidates.end() || (it + 1) == candidates.end()) {
            if (q == "next") {
                chosen = candidates.front();
            } else {
                stop_spectate(&adapter, true);
                return true;
            }
        } else {
            chosen = *(it + 1);
        }
    } else {
        chosen = candidates.front();
    }
    if (spectate_target_slot_ == 0xFF && has_player_state(local_global_index_)) {
        spectate_saved_pos_ = latest_states_[local_global_index_].position;
        spectate_saved_level_ = last_local_level_;
    }
    spectate_target_slot_ = chosen;
    adapter.set_local_controls_paused(true);
    adapter.play_sound_cue("Clairvoyance");
    adapter.show_hud_message("[multiplayer] Spectating " + players[chosen].display_name +
                             " (/spectate next to switch, /spectate off to return).");
    return true;
}

bool CoopNetworkManager::summon_all_to_local_level(EngineAdapter& adapter) {
    if (role_ != NetworkRole::Host) {
        adapter.show_hud_message("[multiplayer] Only the Host can summon everyone (use F7 to warp to Host).");
        return false;
    }
    if (last_local_level_.empty() || is_intro_or_menu_level(last_local_level_)) {
        return false;
    }
    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WarpCommand, local_global_index_, 0});
    w.write_string(last_local_level_);
    w.finalize_header();
    broadcast_from_host(w.bytes());
    adapter.play_sound_cue("CensorPortalSwoosh");
    adapter.show_hud_message("[multiplayer] Summoning all players to " + last_local_level_ + "!");
    return true;
}

void CoopNetworkManager::broadcast_warp(const std::string& level_code, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host || level_code.empty()) {
        return;
    }
    pending_cu_entry_ = false;
    pending_cu_attempts_ = 0;
    if (adapter) {
        warp_and_track_level(*adapter, level_code);
    }
    flush_dirty_sync_tables(); // guests need the new mode before they load the level

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WarpCommand, local_global_index_, 0});
    w.write_string(level_code);
    w.finalize_header();
    broadcast_from_host(w.bytes());
}

void CoopNetworkManager::move_player_to(std::uint8_t target_index, const Vec3& position, EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host || target_index >= kMaxPlayers) return;
    const auto& target = session_.network_players()[target_index];
    if (!target.connected || target.level_code.empty()) return;
    if (target_index == local_global_index_) {
        if (adapter) adapter->teleport_local_player(position);
        return;
    }
    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WarpCommand, 0, 0});
    w.write_string(target.level_code);
    w.write_bool(true);
    w.write_vec3(position);
    w.write_u8(target_index);
    w.finalize_header();
    send_packet_to_peer(target_index, w.bytes());
}

void CoopNetworkManager::warp_player_to_level(std::uint8_t target_index,
                                              const std::string& level_code,
                                              EngineAdapter* adapter) {
    if (role_ != NetworkRole::Host || level_code.empty() || target_index >= kMaxPlayers) {
        return;
    }
    if (target_index == local_global_index_) {
        pending_cu_entry_ = false;
        pending_cu_attempts_ = 0;
        if (adapter) {
            warp_and_track_level(*adapter, level_code);
        }
        return;
    }
    if (!session_.network_players()[target_index].connected) {
        return;
    }
    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WarpCommand, 0, 0});
    w.write_string(level_code);
    w.write_bool(false); // level warp only, keep default spawn position
    w.write_vec3(Vec3{});
    w.write_u8(target_index);
    w.finalize_header();
    send_packet_to_peer(target_index, w.bytes());
}

void CoopNetworkManager::send_chat(const std::string& raw_text) {
    if (!connected_ || raw_text.empty()) {
        return;
    }
    const std::string text = sanitize_printable_text(raw_text, 256);
    if (text.empty()) {
        return;
    }

    push_chat_entry(local_global_index_, local_name_, text);
    pending_local_hud_.push_back("[" + local_name_ + "] " + text);

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::ChatMessage, local_global_index_, 0});
    w.write_string(text);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        broadcast_from_host(w.bytes());
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
}

bool CoopNetworkManager::send_whisper(const std::string& target_query,
                                      const std::string& raw_text,
                                      EngineAdapter& adapter) {
    if (!connected_) {
        adapter.show_hud_message("[multiplayer] Not connected to a lobby.");
        return false;
    }
    const std::uint8_t target = find_connected_player_by_name(target_query, true);
    if (target == 0xFF) {
        adapter.play_sound_cue("MenuCancel");
        adapter.show_hud_message("[multiplayer] Whisper target not found: " + target_query + " (use /players)");
        return false;
    }
    const std::string text = sanitize_printable_text(raw_text, 256);
    if (text.empty()) {
        adapter.show_hud_message("[multiplayer] Usage: /w <player> <message>");
        return false;
    }
    const std::string& tname = session_.network_players()[target].display_name;
    push_chat_entry(local_global_index_, "To " + tname, text);
    adapter.show_hud_message("[Whisper to " + tname + "] " + text);
    adapter.play_sound_cue("MenuLetterToggle");

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::ChatMessage, local_global_index_, 0});
    w.write_string(text);
    w.write_u8(target);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        send_packet_to_peer(target, w.bytes());
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
    return true;
}

void CoopNetworkManager::send_handshake_hello() {
    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::HandshakeHello, 0, 0});
    w.write_string(local_name_);
    w.write_string(last_local_level_);
    w.write_u16(static_cast<std::uint16_t>(local_character_));
    w.write_string(password_hash_);
    w.write_u32(local_client_nonce_);
    w.write_u8(kNetFeatureChannel);
    w.write_u16(kProtocolVersion);   // older hosts ignore this
    w.finalize_header();
    send_packet_to_host(w.bytes());
}

void CoopNetworkManager::send_keepalive() {
    const std::uint32_t now_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(elapsed_sec_ * 1000.0));
    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::KeepAlive, local_global_index_, 0});
    w.write_u8(0); // ping request
    w.write_u32(now_ms);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        broadcast_from_host(w.bytes());
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
}

void CoopNetworkManager::send_level_change(const std::string& level_code) {
    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PlayerLevelChange, local_global_index_, 0});
    w.write_string(level_code);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        broadcast_from_host(w.bytes());
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
}

bool CoopNetworkManager::server_is_dedicated() const {
    if (dedicated_server()) return true;
    if (role_ != NetworkRole::Client) return false;
    const auto v = session_.global_sync_table().get("dedicatedServer");
    return v && std::holds_alternative<bool>(*v) && std::get<bool>(*v);
}

bool CoopNetworkManager::is_mode_player(std::size_t i) const {
    if (i >= kMaxPlayers || !session_.network_players()[i].connected) return false;
    return !(i == 0 && server_is_dedicated());
}

std::string CoopNetworkManager::anchor_level() const {
    const auto& players = session_.network_players();
    if (!server_is_dedicated()) return players[0].level_code;
    for (std::size_t i = 1; i < kMaxPlayers; ++i) {
        if (is_mode_player(i) && !players[i].level_code.empty() && !is_intro_or_menu_level(players[i].level_code)) {
            return players[i].level_code;
        }
    }
    return {};
}

std::uint8_t CoopNetworkManager::anchor_slot() const {
    if (!server_is_dedicated()) return 0;
    for (std::uint8_t i = 1; i < kMaxPlayers; ++i) {
        if (is_mode_player(i) && has_player_state(i)) return i;
    }
    return 0;
}

void CoopNetworkManager::send_local_snapshot(const PlayerState& state) {
    if (last_local_level_.empty() || dedicated_server()) {
        return;
    }

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PlayerSnapshot, local_global_index_, 0});
    w.write_player_state(state);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        broadcast_same_level_from_host(w.bytes(), last_local_level_, local_global_index_);
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
}

void CoopNetworkManager::send_sync_snapshot_to_peer(std::uint8_t target_index) {
    auto send_table = [this, target_index](std::uint8_t table_id, const SyncTable& table) {
        for (const auto& change : table.snapshot_all()) {
            PacketWriter w;
            w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::SyncTableDelta, 0, 0});
            w.write_u8(table_id);
            w.write_sync_change(change);
            w.finalize_header();
            send_packet_to_peer(target_index, w.bytes());
        }
    };

    send_table(kGlobalSyncTableId, session_.global_sync_table());
    const auto& players = session_.network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (players[i].connected) {
            send_table(i, session_.player_sync_table(i));
        }
    }
}

std::string CoopNetworkManager::world_event_dedup_key(const WorldEvent& ev) {
    switch (ev.kind) {
        case WorldEventKind::SavedVar:
            return "S:" + ev.scope + ":" + ev.key;
        case WorldEventKind::GoalActivate:
        case WorldEventKind::GoalDeactivate:
            return "G:" + ev.key;
        case WorldEventKind::EntityMessage:
            return "M:" + ev.scope + ":" + ev.key;
        case WorldEventKind::EntityDestroy:
            return "K:" + ev.scope + ":" + ev.key;
        case WorldEventKind::InventoryItem:
            return "I:" + ev.key;
        case WorldEventKind::EnemyDamage:
            return "ED:" + ev.scope + ":" + ev.key;
        case WorldEventKind::TeamHeal:
            return "TH:" + ev.scope + ":" + ev.key;
        case WorldEventKind::ReviveAction:
            return "REV:" + ev.scope + ":" + ev.key;
    }
    return "U:" + ev.scope + ":" + ev.key;
}

namespace {

// Save keys the game keeps per player. Mirrors __psycoop_is_local_only_save_key in the Lua
// bridge, which never sends them, so a peer that sends one isn't a normal client.
bool is_local_only_save_key(const std::string& k) {
    static const std::unordered_set<std::string> kKeys = {
        "lastSubLevel", "playerRespawnPointName", "bLoadedFromMainMenu", "bLoadedFromSavedGame",
        "bFord2ScavengerProxPlayed", "bPlayedCrazyFordIntro", "bSaveGame", "NextEncouragement",
        "NeedRankIncrement", "PsiBallColor", "bUsedSalts", "GoalBlingQueue", "rank", "maxHealth",
        "psiHealth", "maxLives", "dartLives", "arrowheads", "numUnredeemedPsitanium",
        "psiBlastMaxAmmo", "psiBlastAmmo", "confusionMaxAmmo", "confusionAmmo", "figmentPoints",
        "cardsInInv", "coresInInv", "websInInv", "cardsRedeemed", "cobwebsRedeemed",
        "totalBrainsHeld", "totalBrainsRedeemed", "numUnredeemedScavengerHuntItems",
        "numRedeemedScavengerHuntItems", "totalVaults", "baggageMatched", "PSImarkers",
        "PSIChallengeCards", "PSIChallengeCores", "cobwebs", "figmentsFromLevel", "totalFigments",
        "brainsFromLevel", "vaultCountFromLevel", "scavItemsFromLevel", "EmotionalBaggageSolved",
        "figmentPointsFromEntireLevel", "vaultsFromEntireLevel", "cobwebsFromEntireLevel",
    };
    if (k.empty() || kKeys.count(k)) return true;
    return k.find("InstaHintFord") != std::string::npos || k.find("Respawn") != std::string::npos ||
           k.find("SplineFigmentTVSize") != std::string::npos;
}

// Messages the Lua bridge relays. Mirrors __psycoop_is_synced_world_msg.
bool is_synced_world_message(const std::string& m) {
    static const std::unordered_set<std::string> kMessages = {
        "Open", "OpenDoor", "Close", "Unlock", "Activate", "Deactivate", "Switch", "Toggle",
        "LowerBridge", "RaiseBridge", "Die", "Death", "Kill", "Shatter", "Explode", "Break",
        "Destroyed", "Collected", "VaultOpened",
    };
    return kMessages.count(m) > 0;
}

// A shared inventory item may only spawn a prop or collectible class, such as
// global.collectibles.CobwebDuster: "<area>.props.<Name>" or "<area>.collectibles.<Name>".
// With no class, the receiver checks the named object's own class before adding it.
bool is_inventory_item_class(const std::string& cls) {
    if (cls.empty()) return true;
    std::string low;
    low.reserve(cls.size());
    for (unsigned char c : cls) {
        if (!std::isalnum(c) && c != '_' && c != '.') return false;
        low.push_back(static_cast<char>(std::tolower(c)));
    }
    const std::size_t first = low.find('.');
    if (first == std::string::npos || first == 0) return false;
    const std::size_t second = low.find('.', first + 1);
    if (second == std::string::npos || second + 1 >= low.size() || low.find('.', second + 1) != std::string::npos) {
        return false;
    }
    const std::string kind = low.substr(first + 1, second - first - 1);
    return kind == "props" || kind == "collectibles";
}

// Objects the bridge never relays as targets: the player, the game's globals and the mod's
// own puppets. Mirrors the checks in the bridge's SendMessage and KillScript hooks.
bool is_reserved_object_name(const std::string& name) {
    std::string low;
    low.reserve(name.size());
    for (unsigned char c : name) low.push_back(static_cast<char>(std::tolower(c)));
    return low.empty() || low == "dart" || low == "global" || low.find("psycoop") != std::string::npos;
}

// An enemy hit as the bridge sends it: a positive amount, "hl:<amount>", "psiblast" or
// "melee". Amounts above these limits never come from the game.
constexpr double kMaxEnemyHit = 1000.0;
constexpr double kMaxEnemyHealthLevels = 100.0;

bool parse_positive_amount(const std::string& text, double limit) {
    if (text.empty() || text.size() > 24) return false;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    return end && *end == '\0' && std::isfinite(v) && v > 0.0 && v <= limit;
}

bool is_valid_enemy_hit(const std::string& value, bool is_number) {
    if (is_number) return parse_positive_amount(value, kMaxEnemyHit);
    if (value == "psiblast" || value == "melee") return true;
    return value.rfind("hl:", 0) == 0 && parse_positive_amount(value.substr(3), kMaxEnemyHealthLevels);
}

// Goal names are short script identifiers, such as "FindTheBrain" or "goal.CAMA.Bridge".
bool is_goal_name(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (unsigned char c : name) {
        if (!std::isalnum(c) && c != '_' && c != '.' && c != '-') return false;
    }
    return true;
}

} // namespace

bool CoopNetworkManager::take_sender_budget(SenderBudget& b, float capacity, float per_sec) {
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (b.last_sec < 0.0) {
        b.tokens = capacity;
    } else {
        b.tokens = std::min(capacity, b.tokens + static_cast<float>(now - b.last_sec) * per_sec);
    }
    b.last_sec = now;
    if (b.tokens < 1.0f) return false;
    b.tokens -= 1.0f;
    return true;
}

// The host checks each client's world event before applying, saving or relaying it, because
// every other player's game applies what the host relays.
bool CoopNetworkManager::host_accepts_world_event(std::uint8_t sender, const WorldEvent& ev) {
    const auto& players = session_.network_players();
    const bool transient = (ev.kind == WorldEventKind::EnemyDamage || ev.kind == WorldEventKind::TeamHeal ||
                            ev.kind == WorldEventKind::ReviveAction);
    if (!take_sender_budget(transient ? combat_event_budget_[sender] : world_event_budget_[sender],
                            transient ? 64.0f : 48.0f, transient ? 32.0f : 12.0f)) {
        return false;
    }
    switch (ev.kind) {
        case WorldEventKind::SavedVar:
            return !is_local_only_save_key(ev.key);
        case WorldEventKind::EntityMessage:
            return ev.scope == players[sender].level_code && is_synced_world_message(ev.value) &&
                   !is_reserved_object_name(ev.key);
        case WorldEventKind::EntityDestroy:
            return ev.scope == players[sender].level_code && !is_reserved_object_name(ev.key);
        case WorldEventKind::EnemyDamage:
            return ev.scope == players[sender].level_code && !is_reserved_object_name(ev.key) &&
                   is_valid_enemy_hit(ev.value, ev.is_number);
        case WorldEventKind::TeamHeal:
            return ev.scope == players[sender].level_code;
        case WorldEventKind::ReviveAction: {
            if (ev.scope != players[sender].level_code) return false;
            if (ev.key == "DOWN" || ev.key == "BLEED") return true;
            if (ev.key != "UP") return false;
            // A revive names the player it brought back, who must be connected and in the
            // reviver's level.
            char* end = nullptr;
            const long tgt = std::strtol(ev.value.c_str(), &end, 10);
            if (ev.value.empty() || !end || *end != '\0' || tgt < 0 || tgt >= static_cast<long>(kMaxPlayers)) {
                return false;
            }
            const auto& target = players[static_cast<std::size_t>(tgt)];
            return target.connected && target.level_code == players[sender].level_code;
        }
        case WorldEventKind::GoalActivate:
        case WorldEventKind::GoalDeactivate: {
            if (!is_goal_name(ev.key)) return false;
            // Goals share the world-event log with everything else, so cap how many distinct goals
            // it holds; a known goal can still change state.
            constexpr std::size_t kMaxGoalKeys = 256;
            if (world_events_.count(world_event_dedup_key(ev))) return true;
            std::size_t goals = 0;
            for (const auto& [dkey, stored] : world_events_) {
                (void)dkey;
                if (stored.kind == WorldEventKind::GoalActivate || stored.kind == WorldEventKind::GoalDeactivate) ++goals;
            }
            return goals < kMaxGoalKeys;
        }
        case WorldEventKind::InventoryItem:
            return is_inventory_item_class(ev.value) && !is_reserved_object_name(ev.key);
        default:
            return true;
    }
}

bool CoopNetworkManager::sanitize_world_event(WorldEvent& ev) {
    const std::uint8_t k = static_cast<std::uint8_t>(ev.kind);
    if (k < static_cast<std::uint8_t>(WorldEventKind::SavedVar) ||
        k > static_cast<std::uint8_t>(WorldEventKind::ReviveAction)) {
        return false;
    }
    ev.scope = sanitize_printable_text(ev.scope, 32);
    ev.key = sanitize_printable_text(ev.key, 96);
    ev.value = sanitize_printable_text(ev.value, 128);
    if (ev.key.empty()) return false;
    if ((ev.kind == WorldEventKind::EntityMessage || ev.kind == WorldEventKind::EnemyDamage ||
         ev.kind == WorldEventKind::TeamHeal) &&
        (ev.scope.empty() || ev.value.empty())) {
        return false;
    }
    if ((ev.kind == WorldEventKind::EntityDestroy || ev.kind == WorldEventKind::ReviveAction) &&
        ev.scope.empty()) {
        return false;
    }
    return true;
}

bool CoopNetworkManager::publish_world_event(const WorldEvent& raw_ev) {
    WorldEvent ev = raw_ev;
    if (!sanitize_world_event(ev)) {
        return false;
    }
    if (ev.kind == WorldEventKind::ReviveAction && ev.value.empty()) {
        ev.value = std::to_string(static_cast<int>(local_global_index_));
    }
    if (role_ == NetworkRole::Host && ev.kind == WorldEventKind::ReviveAction) {
        if (ev.key == "DOWN") {
            session_.player_sync_table(local_global_index_).set("isDowned", true);
            ++down_count_[local_global_index_];
        } else if (ev.key == "UP") {
            const int tgt_slot = std::atoi(ev.value.c_str());
            if (tgt_slot >= 0 && tgt_slot < static_cast<int>(kMaxPlayers)) {
                session_.player_sync_table(static_cast<std::uint8_t>(tgt_slot)).set("isDowned", false);
            }
            session_.player_sync_table(local_global_index_).set("isDowned", false);
        } else if (ev.key == "BLEED") {
            session_.player_sync_table(local_global_index_).set("isDowned", false);
        }
    }
    const bool transient_combat = (ev.kind == WorldEventKind::EnemyDamage ||
                                   ev.kind == WorldEventKind::TeamHeal ||
                                   ev.kind == WorldEventKind::ReviveAction);
    if (!transient_combat) {
        const std::string dkey = world_event_dedup_key(ev);
        auto it = world_events_.find(dkey);
        const bool repeatable_msg = (ev.kind == WorldEventKind::EntityMessage);
        if (!repeatable_msg && it != world_events_.end() &&
            it->second.kind == ev.kind &&
            it->second.scope == ev.scope &&
            it->second.key == ev.key &&
            it->second.value == ev.value &&
            it->second.is_number == ev.is_number) {
            return false;
        }
        if (it == world_events_.end()) {
            if (world_events_.size() >= CoopSaveStore::kMaxWorldEvents) {
                return false;
            }
            world_event_order_.push_back(dkey);
        }
        world_events_[dkey] = ev;
        if (role_ == NetworkRole::Host) {
            session_.global_sync_table().set("coopEvents", static_cast<std::int64_t>(world_events_.size()));
        }
    }

    if (!connected_) {
        return true;
    }

    PacketWriter w;
    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WorldEvent, local_global_index_, 0});
    w.write_u8(static_cast<std::uint8_t>(ev.kind));
    w.write_string(ev.scope);
    w.write_string(ev.key);
    w.write_string(ev.value);
    w.write_bool(ev.is_number);
    w.finalize_header();

    if (role_ == NetworkRole::Host) {
        if (transient_combat) {
            broadcast_same_level_from_host(w.bytes(), ev.scope, local_global_index_);
        } else {
            broadcast_from_host(w.bytes());
        }
    } else if (role_ == NetworkRole::Client) {
        send_packet_to_host(w.bytes());
    }
    return true;
}

void CoopNetworkManager::send_world_events_to_peer(std::uint8_t target_index) {
    if (role_ != NetworkRole::Host || target_index == 0 || target_index >= kMaxPlayers) {
        return;
    }
    for (const auto& dkey : world_event_order_) {
        auto it = world_events_.find(dkey);
        if (it == world_events_.end()) continue;
        const WorldEvent& ev = it->second;
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WorldEvent, 0, 0});
        w.write_u8(static_cast<std::uint8_t>(ev.kind));
        w.write_string(ev.scope);
        w.write_string(ev.key);
        w.write_string(ev.value);
        w.write_bool(ev.is_number);
        w.finalize_header();
        send_packet_to_peer(target_index, w.bytes());
    }
}

void CoopNetworkManager::send_level_entities_to_peer(std::uint8_t target_index, const std::string& level_code) {
    if (role_ != NetworkRole::Host || target_index == 0 || target_index >= kMaxPlayers || level_code.empty()) {
        return;
    }
    for (const auto& ent : entity_store_.list_for_level(level_code)) {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::EntitySnapshot, 0, 0});
        w.write_entity_state(ent);
        w.finalize_header();
        send_packet_to_peer(target_index, w.bytes());
    }
}

void CoopNetworkManager::flush_dirty_sync_tables() {
    auto send_changes = [this](std::uint8_t table_id, const std::vector<SyncChange>& changes) {
        for (const auto& change : changes) {
            PacketWriter w;
            w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::SyncTableDelta, local_global_index_, 0});
            w.write_u8(table_id);
            w.write_sync_change(change);
            w.finalize_header();

            if (role_ == NetworkRole::Host) {
                broadcast_from_host(w.bytes());
            } else if (role_ == NetworkRole::Client) {
                send_packet_to_host(w.bytes());
            }
        }
    };

    auto global_changes = session_.global_sync_table().drain_dirty();
    // Host is authoritative for gGlobalSyncTable and any player's sync table
    if (role_ == NetworkRole::Host) {
        send_changes(kGlobalSyncTableId, global_changes);
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            send_changes(i, session_.player_sync_table(i).drain_dirty());
        }
    } else {
        send_changes(local_global_index_, session_.player_sync_table(local_global_index_).drain_dirty());
    }
}

void CoopNetworkManager::check_peer_timeouts(EngineAdapter& adapter) {
    const auto& players = session_.network_players();
    for (std::uint8_t i = 1; i < kMaxPlayers; ++i) {
        if (players[i].connected && (elapsed_sec_ - peer_last_heard_sec_[i]) >= peer_timeout_sec_) {
            disconnect_peer(i, adapter, true);
        }
    }
}

void CoopNetworkManager::disconnect_peer(std::uint8_t peer_index, EngineAdapter& adapter, bool notify_others) {
    if (peer_index >= kMaxPlayers) return;
    auto& np = session_.network_players()[peer_index];
    if (!np.connected) return;
    // The next player in this slot starts with a full budget.
    world_event_budget_[peer_index] = {};
    combat_event_budget_[peer_index] = {};
    collect_budget_[peer_index] = {};
    flood_budget_[peer_index] = {};
    channels_[peer_index].reset();
    legacy_pending_[peer_index].clear();
    legacy_overflow_[peer_index] = false;

    const std::string departing_name = np.display_name.empty() ? ("Player " + std::to_string(peer_index)) : np.display_name;
    const bool was_in_my_map = !last_local_level_.empty() && np.level_code == last_local_level_;
    np.connected = false;
    np.level_code.clear();
    np.is_area_host = false;
    np.ping_ms = 0;
    interpolators_[peer_index].reset();
    latest_states_[peer_index] = PlayerState{};
    peer_endpoints_[peer_index] = Endpoint{};
    peer_client_nonces_[peer_index] = 0;
    peer_chat_window_start_sec_[peer_index] = 0.0;
    peer_chat_window_count_[peer_index] = 0;
    peer_ping_window_start_sec_[peer_index] = 0.0;
    peer_ping_window_count_[peer_index] = 0;
    session_.player_sync_table(peer_index).clear_entries();
    if (role_ == NetworkRole::Host) {
        session_.global_sync_table().set("portal_" + std::to_string(peer_index), std::string(""));
    }

    if (spawned_puppets_[peer_index]) {
        adapter.despawn_remote_puppet(peer_index);
        spawned_puppets_[peer_index] = false;
    }

    session_.recompute_area_hosts();
    adapter.play_sound_cue("JournalDown");
    adapter.show_hud_message(was_in_my_map
                                 ? ("[multiplayer] " + departing_name + " left your map (disconnected).")
                                 : ("[multiplayer] " + departing_name + " disconnected."));

    if (notify_others && role_ == NetworkRole::Host) {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PeerDisconnect, 0, 0});
        w.write_u8(peer_index);
        w.finalize_header();
        broadcast_from_host(w.bytes(), peer_index);
    }
}

void CoopNetworkManager::broadcast_from_host(const std::vector<std::uint8_t>& bytes, std::uint8_t exclude_index) {
    const auto& players = session_.network_players();
    for (std::size_t i = 1; i < kMaxPlayers; ++i) {
        if (!players[i].connected || i == exclude_index) continue;
        send_packet_to_peer(static_cast<std::uint8_t>(i), bytes);
    }
}

void CoopNetworkManager::broadcast_same_level_from_host(const std::vector<std::uint8_t>& bytes,
                                                        const std::string& level_code,
                                                        std::uint8_t exclude_index) {
    const auto& players = session_.network_players();
    // Someone else goes first each time, so the same player isn't always the one the relay limit cuts off.
    broadcast_start_ = static_cast<std::uint8_t>((broadcast_start_ + 1) % (kMaxPlayers - 1));
    for (std::size_t k = 0; k + 1 < kMaxPlayers; ++k) {
        const std::size_t i = 1 + (broadcast_start_ + k) % (kMaxPlayers - 1);
        if (!players[i].connected || i == exclude_index || players[i].level_code != level_code) continue;
        send_packet_to_peer(static_cast<std::uint8_t>(i), bytes);
    }
}

PsyNet::Sent CoopNetworkManager::send_now_to_host(const std::vector<std::uint8_t>& bytes, bool allow_relay) {
    if (!relay_enabled_) {
        transport_.send_to(host_endpoint_, bytes);
        return PsyNet::Sent::Direct;
    }
    const auto sent = psynet_.send(host_endpoint_, bytes, allow_relay);
    if (sent == PsyNet::Sent::Relay) relay_send_tokens_ = std::max(-60.0f, relay_send_tokens_ - 1.0f);
    return sent;
}

PsyNet::Sent CoopNetworkManager::send_now_to_peer(std::uint8_t peer_index, const std::vector<std::uint8_t>& bytes, bool allow_relay) {
    if (peer_index >= kMaxPlayers) return PsyNet::Sent::Direct;
    const Endpoint& to = peer_endpoints_[peer_index];
    if (!relay_enabled_) {
        transport_.send_to(to, bytes);
        return PsyNet::Sent::Direct;
    }
    const auto sent = psynet_.send(to, bytes, allow_relay);
    if (sent == PsyNet::Sent::Relay) relay_send_tokens_ = std::max(-60.0f, relay_send_tokens_ - 1.0f);
    return sent;
}

void CoopNetworkManager::send_packet_to_host(const std::vector<std::uint8_t>& bytes) {
    const bool hello = bytes.size() > 3 && bytes[3] == static_cast<std::uint8_t>(PacketType::HandshakeHello);
    if (channels_[0].active() && !hello) channels_[0].queue(bytes);
    else send_now_to_host(bytes);
}

void CoopNetworkManager::send_packet_to_peer(std::uint8_t peer_index, const std::vector<std::uint8_t>& bytes) {
    if (peer_index >= kMaxPlayers) return;
    if (channels_[peer_index].active()) {
        channels_[peer_index].queue(bytes);
        return;
    }
    if (!relay_enabled_) {
        send_now_to_peer(peer_index, bytes);
        return;
    }
    if (bytes.size() < 7 || legacy_overflow_[peer_index]) return;
    const auto type = static_cast<PacketType>(bytes[3]);
    auto& pending = legacy_pending_[peer_index];
    // Older peers still receive individual datagrams. Keep control messages in order
    // when the relay is busy and skip replaceable updates until there's room again.
    constexpr float kRelayReserve = 10.0f;
    if (!PeerChannel::is_reliable(type)) {
        if (pending.empty() && relay_send_tokens_ >= kRelayReserve) send_now_to_peer(peer_index, bytes);
    } else if (pending.empty() && relay_send_tokens_ >= 1.0f) {
        send_now_to_peer(peer_index, bytes);
    } else if (pending.size() < PeerChannel::kMaxQueued) {
        pending.push_back(bytes);
    } else {
        legacy_overflow_[peer_index] = true;
    }
}

// Sends what each channel has waiting, 30 times a second. The relay drops packets over 400 a
// second from one address, so a big lobby takes turns instead of losing them.
void CoopNetworkManager::flush_channels(EngineAdapter& adapter, float dt) {
    constexpr float kRelayPacketsPerSec = 330.0f;
    constexpr int kMaxDatagramsPerFlush = 4;
    relay_send_tokens_ = std::min(40.0f, relay_send_tokens_ + dt * kRelayPacketsPerSec);
    const auto& players = session_.network_players();
    // False when the relay budget ran out first.
    auto flush = [&](std::uint8_t slot) {
        auto& channel = channels_[slot];
        auto& pending = legacy_pending_[slot];
        if (!channel.active()) {
            for (int n = 0; n < kMaxDatagramsPerFlush && !pending.empty(); ++n) {
                if (relay_send_tokens_ < 1.0f) return false;
                send_now_to_peer(slot, pending.front());
                pending.pop_front();
            }
            return true;
        }
        if (!channel.flush_due(elapsed_sec_)) return true;
        const bool host = (role_ == NetworkRole::Host);
        bool relayed = relay_enabled_ && !psynet_.is_direct(host ? peer_endpoints_[slot] : host_endpoint_);
        for (int n = 0; n < kMaxDatagramsPerFlush; ++n) {
            if (relayed && relay_send_tokens_ < 1.0f) return false;
            const auto bundle = channel.build(elapsed_sec_, local_global_index_, players[slot].ping_ms / 1000.0);
            if (bundle.empty()) break;
            // A direct connection that just failed falls back to the relay, if there's room. If not,
            // the channel sends again what has to arrive.
            const bool room = relay_send_tokens_ >= 1.0f;
            const auto sent = host ? send_now_to_peer(slot, bundle, room) : send_now_to_host(bundle, room);
            if (sent == PsyNet::Sent::Held) return false;
            relayed = sent == PsyNet::Sent::Relay;
        }
        channel.flushed(elapsed_sec_);
        return true;
    };
    if (role_ == NetworkRole::Client) {
        flush(0);
        return;
    }
    const std::size_t start = flush_start_;
    for (std::size_t k = 0; k + 1 < kMaxPlayers; ++k) {
        const auto slot = static_cast<std::uint8_t>(1 + (start - 1 + k) % (kMaxPlayers - 1));
        if (!players[slot].connected) continue;
        if (channels_[slot].overflowed() || legacy_overflow_[slot]) {
            disconnect_peer(slot, adapter, true);   // this connection is no longer keeping up
            continue;
        }
        if (!flush(slot)) {
            flush_start_ = slot;   // next time, whoever missed out goes first
            return;
        }
    }
}

bool CoopNetworkManager::within_flood_limit(std::uint8_t sender, FloodKind kind) {
    struct Limit { float burst, per_sec; };
    static constexpr Limit kLimits[kFloodKinds] = {
        {10.0f, 2.0f},    // Hello from someone already in the lobby
        {12.0f, 2.0f},    // level changes
        {8.0f, 1.0f},     // character changes
        {20.0f, 4.0f},    // progression
        {8.0f, 1.0f},     // portals and checkpoints
        {120.0f, 40.0f},  // sync table changes
        {120.0f, 75.0f},  // positions (normally 30 a second)
        {180.0f, 120.0f}, // NPC batches
        {120.0f, 60.0f},  // entity states
    };
    if (role_ != NetworkRole::Host || sender == local_global_index_ || sender >= kMaxPlayers) return true;
    return take_sender_budget(flood_budget_[sender][kind], kLimits[kind].burst, kLimits[kind].per_sec);
}

// Two players can't share a name, so nobody can pass for the host or a friend in chat.
std::string CoopNetworkManager::unique_player_name(const std::string& name, std::uint8_t slot) const {
    const auto& players = session_.network_players();
    auto same = [](const std::string& a, const std::string& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
            return std::tolower(x) == std::tolower(y);
        });
    };
    std::string candidate = name;
    for (int n = 2;; ++n) {
        bool taken = false;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (i != slot && players[i].connected && same(players[i].display_name, candidate)) taken = true;
        }
        if (!taken) return candidate;
        const std::string suffix = " (" + std::to_string(n) + ")";
        std::string base = name.substr(0, 32 - suffix.size());
        while (!base.empty() && !valid_public_name(base, 32)) base.pop_back();   // don't cut a character in half
        candidate = base + suffix;
    }
}

// A player who took over the room is still waiting to be given its code
bool CoopNetworkManager::waiting_for_code() const {
    return took_over_ && !relay_registered_ && takeover_wait_sec_ < kTakeoverRegisterSec;
}

void CoopNetworkManager::tick_relay_room(EngineAdapter& adapter, float dt_seconds) {
    if (role_ == NetworkRole::Host && relay_enabled_) {
        relay_heartbeat_accum_ += std::max(0.0f, dt_seconds);
        if (!relay_answered_ && relay_unanswered_sec_ >= 0.0f) {
            relay_unanswered_sec_ += std::max(0.0f, dt_seconds);
            if (relay_unanswered_sec_ >= kRelayAnswerSec) {
                relay_unanswered_sec_ = -1.0f;
                adapter.show_hud_message("[multiplayer] PsyNet at " + relay_host_name_ + ":" +
                                         std::to_string(relay_endpoint_.port) +
                                         " isn't answering, so nobody can join online. Check PsyNet Server in Options.");
            }
        }
        if (relay_heartbeat_accum_ >= (waiting_for_code() ? 2.0f : kRelayHeartbeatPeriodSec)) {
            relay_heartbeat_accum_ = 0.0f;
            send_relay_register();
        }
    }
}

void CoopNetworkManager::tick_lan_beacon(float dt_seconds) {
    if (lan_broadcast_enabled_ && !relay_enabled_) {
        lan_beacon_accum_ += dt_seconds;
        if (lan_beacon_accum_ >= kLanBeaconPeriodSec) {
            lan_beacon_accum_ = 0.0f;
            DiscoveredLobby beacon;
            beacon.game_port = transport_.local_port();
            beacon.host_name = local_name_;
            beacon.host_level = last_local_level_.empty() ? "MENU" : last_local_level_;
            // A dedicated server holds a slot but isn't a player, same as the relay listing
            const bool dedicated = dedicated_server();
            beacon.max_players = static_cast<std::uint8_t>(kMaxPlayers - (dedicated ? 1 : 0));
            beacon.has_password = !password_hash_.empty();
            beacon.server_name = server_name_.empty() ? (local_name_ + "'s Lobby") : server_name_;
            std::uint8_t count = 0;
            for (const auto& p : session_.network_players()) {
                if (p.connected) ++count;
            }
            beacon.player_count = (dedicated && count > 0) ? static_cast<std::uint8_t>(count - 1) : count;
            if (auto gm = session_.global_sync_table().get("gamemode");
                gm && std::holds_alternative<std::string>(*gm)) {
                beacon.gamemode = std::get<std::string>(*gm);
            } else {
                beacon.gamemode = "coop";
            }
            lan_discovery_.broadcast_lobby(beacon);
        }
    }
}

namespace {
// Stands in for the game while it isn't drawing, when its scripts can't be used. Keeps the messages for later.
class QuietAdapter final : public EngineAdapter {
public:
    explicit QuietAdapter(std::vector<std::string>& messages) : messages_(messages) {}
    bool initialize() override { return true; }
    void shutdown() override {}
    bool is_lua_ready() const override { return false; }
    std::string get_current_level_code() const override { return {}; }
    PlayerState read_local_player_state() const override { return {}; }
    bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return false; }
    void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
    void despawn_remote_puppet(std::uint8_t) override {}
    void apply_saved_progression(const SavedProgression&) override {}
    bool execute_game_lua(const std::string&) override { return false; }
    void show_hud_message(const std::string& message) override { messages_.push_back(message); }

private:
    std::vector<std::string>& messages_;
};
} // namespace

void CoopNetworkManager::tick_without_game(float dt_seconds) {
    if (role_ == NetworkRole::Disconnected) return;
    const float dt = std::max(0.0f, dt_seconds);
    elapsed_sec_ += dt;
    QuietAdapter quiet(pending_local_hud_);

    // Players can join, and the ones already here aren't timed out. Everything else they send is
    // dropped: what has to arrive is sent again until the game draws and answers it.
    const auto receive = [&](const ReceivedDatagram& dgram) {
        PacketReader r(dgram.payload.data(), dgram.payload.size());
        const PacketHeader hdr = r.read_header();
        if (!r.ok()) return;
        if (role_ == NetworkRole::Client) {
            if (connected_ && dgram.from == host_endpoint_) peer_last_heard_sec_[0] = elapsed_sec_;
        } else if (hdr.type == PacketType::HandshakeHello) {
            handle_datagram(dgram, quiet);
        } else if (hdr.sender_global_index > 0 && hdr.sender_global_index < kMaxPlayers &&
                   peer_endpoints_[hdr.sender_global_index] == dgram.from) {
            peer_last_heard_sec_[hdr.sender_global_index] = elapsed_sec_;
        }
    };
    ReceivedDatagram dgram;
    for (int received = 0; received < 2048 && transport_.poll_receive(dgram); ++received) {
        if (!relay_enabled_) {
            receive(dgram);
        } else if (dgram.from == relay_endpoint_) {
            if (dgram.payload.size() >= 10 && std::memcmp(dgram.payload.data(), "PSYRELAY1|", 10) == 0) {
                // For a client these can end the session, which needs the game
                if (role_ == NetworkRole::Host) {
                    handle_relay_control(std::string(dgram.payload.begin(), dgram.payload.end()), quiet);
                }
            } else {
                psynet_.input(dgram.payload);
            }
        }
    }
    if (relay_enabled_) {
        psynet_.tick();
        while (psynet_.poll(dgram)) receive(dgram);
    }
    tick_relay_room(quiet, dt);
    if (role_ == NetworkRole::Host) tick_lan_beacon(dt);
    if (role_ == NetworkRole::Host || connected_) {
        keepalive_accum_ += dt;
        if (keepalive_accum_ >= kKeepAlivePeriodSec) {
            keepalive_accum_ = 0.0f;
            send_keepalive();
        }
        flush_channels(quiet, dt);
    }
}

void CoopNetworkManager::send_relay_register() {
    if (!relay_enabled_ || relay_room_code_.empty()) return;
    int count = 0;
    for (const auto& p : session_.network_players()) {
        if (p.connected) ++count;
    }
    std::string mode = gamemode_;
    if (auto gm = session_.global_sync_table().get("gamemode"); gm && std::holds_alternative<std::string>(*gm)) {
        mode = std::get<std::string>(*gm);
    }
    std::string safe_host_name = sanitize_printable_text(local_name_, 32);
    for (char& c : safe_host_name) {
        if (c == '|') c = '-';
    }
    if (safe_host_name.empty()) safe_host_name = "Host";
    const std::string lvl = last_local_level_.empty() ? (start_level_.empty() ? "CAMA" : start_level_) : last_local_level_;
    const std::string sname = server_name_.empty() ? (safe_host_name + "'s Lobby") : server_name_;
    std::ostringstream oss;
    // A dedicated server holds a slot but isn't a player, so the list shows players only
    const int listed_players = dedicated_server() ? std::max(0, count - 1) : std::max(1, count);
    const int listed_max = static_cast<int>(kMaxPlayers) - (dedicated_server() ? 1 : 0);
    oss << "PSYRELAY1|REGISTER3|" << relay_room_code_ << "|" << listed_players << "|"
        << listed_max << "|" << mode << "|" << lvl << "|" << safe_host_name << "|"
        << (public_listing_ ? "1" : "0") << "|" << (password_hash_.empty() ? "0" : "1") << "|" << sname
        << "|psychonauts|" << static_cast<unsigned>(kProtocolVersion);
    const std::string msg = oss.str();
    transport_.send_to(relay_endpoint_, std::vector<std::uint8_t>(msg.begin(), msg.end()));
    relay_asked_ = std::chrono::steady_clock::now();
}

void CoopNetworkManager::send_relay_join() {
    if (!relay_enabled_ || relay_room_code_.empty()) return;
    psynet_.request();
}

void CoopNetworkManager::handle_relay_control(const std::string& text, EngineAdapter& adapter) {
    std::vector<std::string> parts;
    std::size_t s = 0;
    while (s <= text.size()) {
        const std::size_t bar = text.find('|', s);
        if (bar == std::string::npos) {
            parts.push_back(text.substr(s));
            break;
        }
        parts.push_back(text.substr(s, bar - s));
        s = bar + 1;
    }
    if (parts.size() < 2 || parts[0] != "PSYRELAY1") return;
    const std::string& cmd = parts[1];
    relay_answered_ = true;
    if (cmd == "REGISTERED" && role_ == NetworkRole::Host && parts.size() >= 3) {
        if (relay_asked_) {
            // Lets the online list show how far this room is. Servers before 2.3 ignore it.
            const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - *relay_asked_);
            relay_asked_.reset();
            const std::string ping = "PSYRELAY1|HOST_PING|" + relay_room_code_ + "|" +
                                     std::to_string(std::clamp<long long>(took.count(), 1, 5000));
            transport_.send_to(relay_endpoint_, std::vector<std::uint8_t>(ping.begin(), ping.end()));
        }
        if (!relay_registered_) {
            relay_registered_ = true;
            adapter.show_hud_message("[multiplayer] PsyNet online room ready: " + parts[2] +
#ifdef __APPLE__
                                     ". Press OPT+2 to invite friends.");
#else
                                     ". Press F2 to invite friends.");
#endif
        }
    } else if (cmd == "NOTFOUND" && role_ == NetworkRole::Client && !connected_) {
        if (!host_reconnecting_) {
            const std::string room = relay_room_code_;
            last_disconnect_reason_ = "PsyNet room not found: " + room;
            cleanup_to_main_menu(adapter,
                                 "[multiplayer] PsyNet room not found: " + room + " - returning to Main Menu",
                                 "AlertDefault");
            return;
        }
        if (!relay_notfound_warned_) {
            relay_notfound_warned_ = true;
            adapter.show_hud_message("[multiplayer] Waiting for PsyNet room " + relay_room_code_ + " to return...");
        }
    } else if (cmd == "ROOM_BUSY" && role_ == NetworkRole::Client && !connected_) {
        // A place opens a few seconds after one of them leaves, so keep asking
        if (!room_busy_) {
            adapter.show_hud_message("[multiplayer] This room is full for your internet connection. Waiting for a place...");
        }
        room_busy_ = true;
    } else if (cmd == "TAKEN" && role_ == NetworkRole::Host) {
        relay_registered_ = false;   // the code is someone else's now, so nothing may invite to it
        if (took_over_ && takeover_wait_sec_ < kTakeoverRegisterSec) return;   // the last host's room hasn't expired yet
        adapter.show_hud_message("[multiplayer] PsyNet room code already in use: " + relay_room_code_);
    } else if (cmd == "INVALID_ROOM") {
        if (role_ == NetworkRole::Host) relay_registered_ = false;
        adapter.show_hud_message("[multiplayer] The relay rejected the room settings. Check that multiplayer is current.");
    } else if (cmd == "UNSUPPORTED_GAME") {
        if (role_ == NetworkRole::Host) relay_registered_ = false;
        adapter.show_hud_message("[multiplayer] This PsyNet server doesn't host Psychonauts rooms.");
    } else if (cmd == "INVALID_NAME") {
        if (role_ == NetworkRole::Host) relay_registered_ = false;
        adapter.show_hud_message("[multiplayer] Invalid lobby or player name. Check length and unsupported characters.");
    } else if (cmd == "BLOCKED_NAME") {
        if (role_ == NetworkRole::Host) relay_registered_ = false;
        adapter.show_hud_message("[multiplayer] PsyNet rejected room or player name (blocked word).");
    } else if (cmd == "FULL" || cmd == "RATE_LIMIT") {
        adapter.show_hud_message("[multiplayer] PsyNet relay busy (" + cmd + ") - try again shortly.");
    }
}

// Keeps a peer's progression inside what the game can hold. Everyone merges it with max/OR into
// their own save, so an impossible value would stick for the whole lobby.
void CoopNetworkManager::clamp_saved_progression(SavedProgression& p) {
    p.unlocked_powers &= kPsiAll;
    p.psi_rank = std::clamp<std::uint16_t>(p.psi_rank, 1, 101);
    p.arrowheads = std::min<std::uint16_t>(p.arrowheads, 9999);
    p.psi_cards = std::min<std::uint16_t>(p.psi_cards, 999);
    p.psi_cores = std::min<std::uint16_t>(p.psi_cores, 999);
    p.cobwebs = std::min<std::uint16_t>(p.cobwebs, 999);
    p.collected_brains_mask &= (1u << 19) - 1u;  // 19 camper brains
    p.scavenger_items_mask &= (1u << 16) - 1u;   // 16 scavenger hunt items
}

void CoopNetworkManager::merge_saved(SavedProgression& dst, const SavedProgression& src) {
    dst.unlocked_powers |= src.unlocked_powers;
    dst.unlocked_minds_mask |= src.unlocked_minds_mask;
    dst.collected_brains_mask |= src.collected_brains_mask;
    dst.scavenger_items_mask |= src.scavenger_items_mask;
    dst.psi_rank = std::max(dst.psi_rank, src.psi_rank);
    dst.arrowheads = std::max(dst.arrowheads, src.arrowheads);
    dst.psi_cards = std::max(dst.psi_cards, src.psi_cards);
    dst.psi_cores = std::max(dst.psi_cores, src.psi_cores);
    dst.cobwebs = std::max(dst.cobwebs, src.cobwebs);
}

void CoopNetworkManager::handle_datagram(const ReceivedDatagram& dgram, EngineAdapter& adapter) {
    PacketReader r(dgram.payload.data(), dgram.payload.size());
    PacketHeader hdr = r.read_header();
    if (!r.ok()) {
        return;
    }

    // Strict source-endpoint authentication:
    // - Online endpoints are unique link IDs assigned after the encrypted handshake.
    // - Hosts ONLY accept non-HandshakeHello packets from the connected peer whose
    //   peer_endpoints_[sender_global_index] matches dgram.from.
    auto& players = session_.network_players();
    if (role_ == NetworkRole::Client) {
        const bool multi_nic_welcome = (!relay_enabled_ && !connected_ &&
                                        (hdr.type == PacketType::HandshakeWelcome ||
                                         hdr.type == PacketType::HandshakeReject) &&
                                        hdr.sender_global_index == 0 &&
                                        dgram.from.port == host_endpoint_.port);
        const bool ok_src = (dgram.from == host_endpoint_) || multi_nic_welcome;
        if (!ok_src) {
            return;
        }
        if (multi_nic_welcome && !(dgram.from == host_endpoint_)) {
            // Multi-homed Host (e.g. Wi-Fi + Ethernet on same LAN) replied from its primary NIC IP
            host_endpoint_ = dgram.from;
        }
        peer_last_heard_sec_[0] = elapsed_sec_;
    } else if (role_ == NetworkRole::Host) {
        if (hdr.type != PacketType::HandshakeHello) {
            if (hdr.sender_global_index == 0 || hdr.sender_global_index >= kMaxPlayers) {
                return;
            }
            if (!players[hdr.sender_global_index].connected) {
                return;
            }
            const bool ok_src = (peer_endpoints_[hdr.sender_global_index] == dgram.from);
            if (!ok_src) {
                return;
            }
            peer_last_heard_sec_[hdr.sender_global_index] = elapsed_sec_;
        }
    } else {
        return;
    }

    switch (hdr.type) {
        case PacketType::Bundle: {
            const std::uint8_t slot = (role_ == NetworkRole::Host) ? hdr.sender_global_index : 0;
            if (role_ == NetworkRole::Client && !connected_) return;
            const std::uint32_t epoch = channels_[slot].epoch();
            for (auto& message : channels_[slot].receive(dgram.payload.data() + 7, hdr.payload_size)) {
                handle_datagram(ReceivedDatagram{dgram.from, std::move(message)}, adapter);
                // Handling a message can end the session or this connection.
                if (role_ == NetworkRole::Disconnected || channels_[slot].epoch() != epoch) return;
            }
            break;
        }

        case PacketType::KeepAlive: {
            if (r.remaining() >= 5 && hdr.sender_global_index < kMaxPlayers) {
                const std::uint8_t is_pong = r.read_u8();
                const std::uint32_t ts_ms = r.read_u32();
                if (!r.ok()) return;
                if (is_pong == 0) {
                    PacketWriter w;
                    w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::KeepAlive, local_global_index_, 0});
                    w.write_u8(1); // pong reply
                    w.write_u32(ts_ms);
                    if (role_ == NetworkRole::Host) {
                        w.write_u8(hdr.sender_global_index);
                    }
                    w.finalize_header();
                    if (role_ == NetworkRole::Host) {
                        send_packet_to_peer(hdr.sender_global_index, w.bytes());
                    } else if (role_ == NetworkRole::Client) {
                        send_packet_to_host(w.bytes());
                    }
                } else {
                    if (role_ == NetworkRole::Client && r.remaining() >= 1) {
                        const std::uint8_t target_idx = r.read_u8();
                        if (!r.ok() || target_idx != local_global_index_) return;
                    }
                    const std::uint32_t now_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(elapsed_sec_ * 1000.0));
                    if (now_ms >= ts_ms) {
                        const std::uint32_t rtt = std::min<std::uint32_t>(9999u, std::max<std::uint32_t>(1u, now_ms - ts_ms));
                        auto& prev = players[hdr.sender_global_index].ping_ms;
                        prev = (prev == 0) ? static_cast<std::uint16_t>(rtt)
                                           : static_cast<std::uint16_t>((prev * 3u + rtt) / 4u);
                        if (role_ == NetworkRole::Client) {
                            players[local_global_index_].ping_ms = prev;
                        }
                    }
                }
            }
            break;
        }

        case PacketType::PeerDisconnect: {
            const std::uint8_t peer_idx = r.read_u8();
            if (!r.ok() || peer_idx >= kMaxPlayers) return;
            std::string reason;
            if (r.remaining() >= 2) {
                reason = sanitize_printable_text(r.read_string(), 96);
            }
            if (role_ == NetworkRole::Client && hdr.sender_global_index == 0 && peer_idx == 0) {
                // The host left. Someone else takes over if the host allowed it.
                if (reason.empty() && move_to_next_host(adapter)) return;
                last_disconnect_reason_ = reason.empty() ? "Host ended the multiplayer session" : reason;
                cleanup_to_main_menu(adapter,
                                     "[multiplayer] " + last_disconnect_reason_ + " - returning to Main Menu",
                                     "AlertDefault");
                return;
            }
            if (role_ == NetworkRole::Client && hdr.sender_global_index == 0 && peer_idx == local_global_index_) {
                // Host kicked or banned this client -> clean return to Main Menu with reason!
                last_disconnect_reason_ = reason.empty() ? "Removed from lobby by Host" : reason;
                cleanup_to_main_menu(adapter,
                                     "[multiplayer] " + last_disconnect_reason_ + " - returning to Main Menu",
                                     "AlertDefault");
                return;
            }
            if (peer_idx == 0) return;
            if (role_ == NetworkRole::Host) {
                // Clients may only disconnect themselves (never Host or another peer)
                if (peer_idx != hdr.sender_global_index) return;
            } else if (hdr.sender_global_index != 0) {
                return;
            }
            disconnect_peer(peer_idx, adapter, role_ == NetworkRole::Host);
            break;
        }

        case PacketType::HandshakeReject: {
            if (role_ != NetworkRole::Client || connected_) return;
            const std::string reason = sanitize_printable_text(r.read_string(), 96);
            if (!r.ok()) return;
            if (relay_enabled_ && r.remaining() >= 4 && local_client_nonce_ != 0) {
                const std::uint32_t target_nonce = r.read_u32();
                if (r.ok() && target_nonce != 0 && target_nonce != local_client_nonce_) return;
            }
            const std::string msg = reason.empty() ? "Connection rejected by host" : reason;
            last_disconnect_reason_ = msg;
            std::string low = msg;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const bool is_pw_reject = (low.find("password") != std::string::npos) &&
                                      (low.find("too many") == std::string::npos);
            const bool saved_skip_intro = skip_intro_;
            cleanup_to_main_menu(adapter, "[multiplayer] Join rejected: " + msg, "AlertDefault");
            if (is_pw_reject) {
                password_prompt_needed_ = true;
                password_prompt_reason_ = msg;
                retry_skip_intro_ = saved_skip_intro;
            }
            return;
        }

        case PacketType::HandshakeHello: {
            if (role_ != NetworkRole::Host) return;
            const std::string raw_name = r.read_string();
            const std::string raw_level = r.read_string();
            const CharacterId character = static_cast<CharacterId>(r.read_u16());
            if (!r.ok()) return;
            // Optional password hash + client session nonce (backward-compatible with older clients)
            std::string supplied_pw_hash;
            if (r.remaining() >= 2) {
                supplied_pw_hash = r.read_string();
            }
            std::uint32_t client_nonce = 0;
            if (r.remaining() >= 4) {
                client_nonce = r.read_u32();
            }
            const std::uint8_t features = r.remaining() >= 1 ? r.read_u8() : std::uint8_t{0};
            for (std::uint8_t i = 1; i < kMaxPlayers; ++i) {
                if (players[i].connected && peer_endpoints_[i] == dgram.from && !within_flood_limit(i, kFloodHello)) return;
            }
            auto send_reject = [&](const std::string& reason) {
                PacketWriter rw;
                rw.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::HandshakeReject, 0, 0});
                rw.write_string(reason);
                rw.write_u32(client_nonce);
                rw.finalize_header();
                if (relay_enabled_) {
                    psynet_.send(dgram.from, rw.bytes());
                } else {
                    transport_.send_to(dgram.from, rw.bytes());
                }
            };
            // Versions up to 2.0 don't send theirs, and they show the reason too
            if (const std::uint16_t version = r.remaining() >= 2 ? r.read_u16() : std::uint16_t{1}; version != kProtocolVersion) {
                send_reject(version_mismatch(version, kProtocolVersion));
                return;
            }
            if (!password_hash_.empty()) {
                // Under PsyNet 2 (relay_enabled_), dgram.from.ip is the 16-byte peer link.id
                // bound to the encrypted channel rather than attacker-controlled client_nonce.
                const std::string src_key = relay_enabled_
                    ? ("psynet:" + dgram.from.ip)
                    : dgram.from.ip;
                if (auth_failures_.size() > 256 && auth_failures_.find(src_key) == auth_failures_.end()) {
                    auth_failures_.clear();
                }
                auto& win = auth_failures_[src_key];
                if (win.count == 0 || (elapsed_sec_ - win.window_start_sec) > 30.0f) {
                    win.count = 0;
                    win.window_start_sec = elapsed_sec_;
                }
                if (win.count >= 5) {
                    send_reject("Too many failed password attempts - wait 30s");
                    return;
                }
                // Reconnecting gives a guesser a new id, so wrong passwords also count together.
                if (elapsed_sec_ - wrong_passwords_.window_start_sec > 60.0) wrong_passwords_ = {0, elapsed_sec_};
                if (wrong_passwords_.count >= 60) {
                    send_reject("Too many failed password attempts - wait a minute");
                    return;
                }
                if (!constant_time_equals(password_hash_, supplied_pw_hash)) {
                    ++win.count;
                    if (!supplied_pw_hash.empty()) ++wrong_passwords_.count;
                    if (supplied_pw_hash.empty()) {
                        send_reject("Password required to join this server");
                    } else {
                        send_reject("Incorrect server password");
                    }
                    return;
                }
                win.count = 0;
            }
            if (!valid_public_name(raw_name, 32)) {
                send_reject("Player name has unsupported characters or exceeds 32 UTF-8 bytes");
                return;
            }
            const std::string name = raw_name;
            const std::string safe_name = name.empty() ? "Player" : name;
            const std::string level = is_safe_level_name(raw_level) ? raw_level : std::string{};

            static const ContentWordFilter name_filter;
            if (name_filter.contains_blocked(safe_name)) {
                send_reject("Player name contains blocked language");
                return;
            }

            // Enforce Host session banlist and Lobby Lock before allocating a slot
            if (!banned_peers_.empty()) {
                std::string ban_key;
                if (relay_enabled_) {
                    ban_key = "relay:";
                    for (unsigned char c : safe_name) ban_key.push_back(static_cast<char>(std::tolower(c)));
                } else {
                    ban_key = dgram.from.ip;
                }
                if (banned_peers_.find(ban_key) != banned_peers_.end()) {
                    send_reject("Banned from this lobby");
                    return;
                }
            }
            if (lobby_locked_) {
                bool already_in = false;
                for (std::uint8_t i = 1; i < kMaxPlayers; ++i) {
                    if (!players[i].connected) continue;
                    if (peer_endpoints_[i] == dgram.from) {
                        already_in = true;
                        break;
                    }
                }
                if (!already_in) {
                    send_reject("Lobby is locked by Host");
                    return;
                }
            }

            std::uint8_t assigned = 0xFF;
            for (std::uint8_t i = 1; i < kMaxPlayers; ++i) {
                if (!players[i].connected) continue;
                if (peer_endpoints_[i] == dgram.from) {
                    assigned = i;
                    break;
                }

            }
            if (assigned == 0xFF) {
                for (std::uint8_t i = 1; i < kMaxPlayers; ++i) {
                    if (!players[i].connected) {
                        assigned = i;
                        break;
                    }
                }
            }
            if (assigned == 0xFF) {
                send_reject("Lobby is full");
                return;
            }

            const bool is_new_join = !players[assigned].connected;
            if (is_new_join) {
                session_.player_sync_table(assigned).clear_entries();
                latest_states_[assigned] = PlayerState{};
                interpolators_[assigned].reset();
                players[assigned].ping_ms = 0;
            }
            players[assigned].connected = true;
            players[assigned].global_index = assigned;
            // Asking again is how a joiner copes with a lost Welcome; it isn't a way to be renamed.
            const bool same_connection = !is_new_join && client_nonce != 0 && client_nonce == peer_client_nonces_[assigned];
            if (!same_connection) {
                players[assigned].display_name = unique_player_name(safe_name, assigned);
                peer_requested_names_[assigned] = safe_name;
                channels_[assigned].reset((features & kNetFeatureChannel) ? client_nonce : 0);
                legacy_pending_[assigned].clear();
                legacy_overflow_[assigned] = false;
            }
            if (is_new_join || !level.empty()) {
                players[assigned].level_code = level;
            }
            players[assigned].character = character;
            players[assigned].is_server_host = false;
            if (relay_enabled_) psynet_.accept(dgram.from);
            peer_endpoints_[assigned] = dgram.from;
            peer_client_nonces_[assigned] = client_nonce;
            peer_last_heard_sec_[assigned] = elapsed_sec_;
            session_.recompute_area_hosts();
            if (is_new_join) {
                adapter.play_sound_cue("PopUpWindow");
                adapter.show_hud_message("[multiplayer] " + players[assigned].display_name + " joined the game!");
            }

            for (std::uint8_t target = 1; target < kMaxPlayers; ++target) {
                if (!players[target].connected || (same_connection && target != assigned)) continue;
                PacketWriter w;
                w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::HandshakeWelcome, 0, 0});
                w.write_u8(target);
                w.write_saved(saved_);
                std::uint8_t count = 0;
                for (const auto& p : players) {
                    if (p.connected) ++count;
                }
                w.write_u8(count);
                for (const auto& p : players) {
                    if (!p.connected) continue;
                    w.write_u8(p.global_index);
                    w.write_bool(p.is_server_host);
                    w.write_u16(static_cast<std::uint16_t>(p.character));
                    w.write_string(p.display_name);
                    w.write_string(p.level_code);
                }
                w.write_u32(peer_client_nonces_[target]);
                w.write_u8(channels_[target].active() ? kNetFeatureChannel : std::uint8_t{0});
                w.write_u16(kProtocolVersion);
                w.finalize_header();
                // The Welcome that answers a Hello opens the channel, so it can't go through it.
                if (target == assigned) send_now_to_peer(target, w.bytes());
                else send_packet_to_peer(target, w.bytes());
            }
            if (same_connection && channels_[assigned].active()) break;   // the rest is already on its way

            // Catch up late-joining client with full SyncTable state, world events, and collected level entities
            send_sync_snapshot_to_peer(assigned);
            send_world_events_to_peer(assigned);
            if (!level.empty()) {
                send_level_entities_to_peer(assigned, level);
            }
            // Sent after all of that, so the joiner knows it has the whole story
            session_.player_sync_table(assigned).set("storySent", static_cast<std::int64_t>(client_nonce));
            break;
        }

        case PacketType::HandshakeWelcome: {
            if (role_ != NetworkRole::Client) return;
            const std::uint8_t assigned = r.read_u8();
            const SavedProgression host_saved = r.read_saved();
            const std::uint8_t count = r.read_u8();
            if (!r.ok() || assigned == 0 || assigned >= kMaxPlayers || count > kMaxPlayers) return;

            struct ParsedRosterEntry {
                std::uint8_t idx = 0;
                bool is_host = false;
                CharacterId character = CharacterId::Raz;
                std::string name;
                std::string level;
            };
            std::vector<ParsedRosterEntry> parsed;
            parsed.reserve(count);
            for (std::uint8_t k = 0; k < count; ++k) {
                ParsedRosterEntry entry{};
                entry.idx = r.read_u8();
                entry.is_host = r.read_bool();
                entry.character = static_cast<CharacterId>(r.read_u16());
                entry.name = r.read_string();
                entry.level = r.read_string();
                if (!r.ok() || entry.idx >= kMaxPlayers) return;
                // The host checks these too, but not every host is running this code.
                if (!valid_public_name(entry.name, 32)) entry.name = "Player " + std::to_string(entry.idx);
                if (!is_safe_level_name(entry.level)) entry.level.clear();
                parsed.push_back(std::move(entry));
            }

            std::uint32_t target_nonce = 0;
            if (r.remaining() >= 4) {
                target_nonce = r.read_u32();
                if (!r.ok()) return;
            }
            const std::uint8_t features = r.remaining() >= 1 ? r.read_u8() : std::uint8_t{0};

            const std::uint16_t host_version = r.remaining() >= 2 ? r.read_u16() : std::uint16_t{1};

            const bool was_connected = connected_;
            // Over relay, never adopt another peer's slot assignment during initial handshake!
            if (relay_enabled_ && target_nonce != 0 && local_client_nonce_ != 0 && target_nonce != local_client_nonce_) {
                if (!was_connected) {
                    return;
                }
            }
            if (!was_connected && host_version != kProtocolVersion) {
                // Versions up to 2.0 let anyone in, so leave again
                PacketWriter bye;
                bye.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PeerDisconnect, assigned, 0});
                bye.write_u8(assigned);
                bye.finalize_header();
                for (int rep = 0; rep < 3; ++rep) send_now_to_host(bye.bytes());
                last_disconnect_reason_ = version_mismatch(kProtocolVersion, host_version);
                cleanup_to_main_menu(adapter, "[multiplayer] Can't join: " + last_disconnect_reason_, "AlertDefault");
                return;
            }
            if (!was_connected) {
                const bool bundled = (features & kNetFeatureChannel) && target_nonce != 0 && target_nonce == local_client_nonce_;
                channels_[0].reset(bundled ? local_client_nonce_ : 0);
                // Reset SyncTable/EntityStore revisions so reconnecting to a restarted Host works cleanly
                session_.global_sync_table().clear();
                for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                    session_.player_sync_table(i).clear();
                }
                entity_store_.clear();
                world_events_.clear();
                world_event_order_.clear();
                unlock_all_powers_ = false;
                pending_mid_round_notice_ = true;
            }

            std::array<bool, kMaxPlayers> prev_connected{};
            for (std::size_t i = 0; i < kMaxPlayers; ++i) {
                prev_connected[i] = players[i].connected;
            }

            // Over relay, ignore slot reassignment from a HandshakeWelcome targeted at another client
            if (relay_enabled_ && was_connected &&
                ((target_nonce != 0 && local_client_nonce_ != 0 && target_nonce != local_client_nonce_) ||
                 assigned != local_global_index_)) {
                // Still update roster below without overwriting our own local_global_index_
            } else {
                local_global_index_ = assigned;
            }
            if (relay_enabled_) psynet_.accept(host_endpoint_);
            connected_ = true;
            host_reconnecting_ = false;
            following_host_ = false;
            relay_notfound_warned_ = false;
            room_busy_ = false;
            host_reconnect_elapsed_sec_ = 0.0f;
            last_disconnect_reason_.clear();
            peer_last_heard_sec_[0] = elapsed_sec_;
            merge_saved(saved_, host_saved);
            adapter.apply_saved_progression(saved_);

            for (auto& p : players) {
                p.connected = false;
            }
            for (const auto& entry : parsed) {
                players[entry.idx].connected = true;
                players[entry.idx].global_index = entry.idx;
                players[entry.idx].is_server_host = entry.is_host;
                // The host may not have heard about a switch made a moment ago.
                players[entry.idx].character =
                    (entry.idx == local_global_index_) ? local_character_ : entry.character;
                players[entry.idx].display_name = entry.name;
                players[entry.idx].level_code = entry.level;
            }
            if (!last_local_level_.empty() && players[local_global_index_].connected) {
                players[local_global_index_].level_code = last_local_level_;
            }
            session_.recompute_area_hosts();

            if (was_connected) {
                for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                    if (i == local_global_index_) continue;
                    if (players[i].connected && !prev_connected[i]) {
                        adapter.play_sound_cue("PopUpWindow");
                        adapter.show_hud_message("[multiplayer] " + players[i].display_name + " joined the game!");
                    } else if (!players[i].connected && prev_connected[i] && spawned_puppets_[i]) {
                        adapter.despawn_remote_puppet(i);
                        spawned_puppets_[i] = false;
                        interpolators_[i].reset();
                    }
                }
            }

            if (!players[0].level_code.empty() && !is_intro_or_menu_level(players[0].level_code)) {
                start_level_ = players[0].level_code; // tick() takes this player there
            }
            if (!was_connected && relay_enabled_) {
                session_.player_sync_table(local_global_index_).set("hostKey", psynet_.prepare_host_key());
            }
            if (!was_connected) {
                adapter.play_sound_cue("PopUpWindow");
                adapter.show_hud_message("[multiplayer] Connected to lobby! (" + std::to_string(count) + " players)");
            }
            break;
        }

        case PacketType::PlayerLevelChange: {
            const std::string raw_level = r.read_string();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (!raw_level.empty() && !is_safe_level_name(raw_level)) return;
            if (!within_flood_limit(hdr.sender_global_index, kFloodLevel)) return;
            const std::string& level = raw_level;
            const std::string prev_level = players[hdr.sender_global_index].level_code;
            const bool changed = (prev_level != level);
            players[hdr.sender_global_index].level_code = level;
            if (changed && hdr.sender_global_index != local_global_index_) {
                interpolators_[hdr.sender_global_index].reset();
                latest_states_[hdr.sender_global_index] = PlayerState{};
            }
            session_.recompute_area_hosts();

            if (changed && hdr.sender_global_index != local_global_index_) {
                const std::string& pname = players[hdr.sender_global_index].display_name;
                const bool has_local_map = !last_local_level_.empty() && !is_intro_or_menu_level(last_local_level_);
                if (has_local_map && level == last_local_level_) {
                    adapter.play_sound_cue("PopUpWindow");
                    adapter.show_hud_message("[multiplayer] " + pname + " joined your map (" +
                                             WorldRegistry::friendly_name(level) + ")!");
                } else if (has_local_map && prev_level == last_local_level_) {
                    adapter.play_sound_cue("MenuLetterToggle");
                    if (!level.empty() && !is_intro_or_menu_level(level)) {
                        adapter.show_hud_message("[multiplayer] " + pname + " left your map -> " +
                                                 WorldRegistry::friendly_name(level));
                    } else {
                        adapter.show_hud_message("[multiplayer] " + pname + " left your map.");
                    }
                } else if (!level.empty() && !is_intro_or_menu_level(level)) {
                    adapter.show_hud_message("[multiplayer] " + pname + " entered " +
                                             WorldRegistry::friendly_name(level));
                }
            }
            if (role_ == NetworkRole::Client && hdr.sender_global_index == 0 &&
                !level.empty() && !is_intro_or_menu_level(level)) {
                start_level_ = level; // tick() takes this player there
            }
            if (role_ == NetworkRole::Host) {
                if (changed) {
                    session_.player_sync_table(hdr.sender_global_index).set("isDowned", false);
                }
                broadcast_from_host(dgram.payload, hdr.sender_global_index);
                if (changed && !level.empty()) {
                    send_level_entities_to_peer(hdr.sender_global_index, level);
                }
            }
            break;
        }

        case PacketType::PlayerCharacter: {
            const CharacterId character = static_cast<CharacterId>(r.read_u16());
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (!within_flood_limit(hdr.sender_global_index, kFloodCharacter)) return;
            const bool changed = (players[hdr.sender_global_index].character != character);
            players[hdr.sender_global_index].character = character;
            if (spawned_puppets_[hdr.sender_global_index] && spawned_puppet_chars_[hdr.sender_global_index] != character) {
                adapter.despawn_remote_puppet(hdr.sender_global_index);
                puppet_low_hp_[hdr.sender_global_index] = false;
                spawned_puppets_[hdr.sender_global_index] =
                    adapter.ensure_remote_puppet(hdr.sender_global_index, character);
                if (spawned_puppets_[hdr.sender_global_index]) {
                    spawned_puppet_chars_[hdr.sender_global_index] = character;
                    adapter.set_remote_puppet_name(hdr.sender_global_index,
                                                   players[hdr.sender_global_index].display_name);
                }
            }
            if (changed && hdr.sender_global_index != local_global_index_) {
                const auto& cdef = CharacterRegistry::find_by_id(character);
                adapter.play_puppet_voice(hdr.sender_global_index, cdef.joined_spawn_cues());
                adapter.show_hud_message("[multiplayer] " + players[hdr.sender_global_index].display_name +
                                         " switched to " + cdef.display_name);
            }
            if (role_ == NetworkRole::Host) {
                broadcast_from_host(dgram.payload, hdr.sender_global_index);
            }
            break;
        }

        case PacketType::PlayerSnapshot: {
            const PlayerState state = r.read_player_state();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (!is_sane_world_vec3(state.position) || !is_sane_world_vec3(state.velocity) ||
                !is_finite_vec3(state.rotation_deg) || !std::isfinite(state.anim_frame) ||
                state.anim_name.size() > 160) {
                return;
            }
            if (!within_flood_limit(hdr.sender_global_index, kFloodSnapshot)) return;
            if (hdr.sender_global_index != local_global_index_) {
                players[hdr.sender_global_index].character = state.character;
                interpolators_[hdr.sender_global_index].push_snapshot(state);
                latest_states_[hdr.sender_global_index] = state;
                if (state.health > 0 && state.health <= 3 &&
                    low_hp_alert_cooldown_[hdr.sender_global_index] <= 0.0f &&
                    players[hdr.sender_global_index].level_code == last_local_level_) {
                    low_hp_alert_cooldown_[hdr.sender_global_index] = 20.0f;
                    adapter.play_sound_cue("AlertDefault");
                    adapter.show_hud_message("[multiplayer] " + players[hdr.sender_global_index].display_name +
                                             " is low on mental health (" + std::to_string(state.health) + " HP)! (F7 to teleport)");
                }
            }
            if (role_ == NetworkRole::Host) {
                const std::string& sender_level = players[hdr.sender_global_index].level_code;
                if (!sender_level.empty()) {
                    broadcast_same_level_from_host(dgram.payload, sender_level, hdr.sender_global_index);
                }
            }
            break;
        }

        case PacketType::SavedDelta: {
            SavedProgression incoming = r.read_saved();
            if (!r.ok()) return;
            if (!within_flood_limit(hdr.sender_global_index, kFloodSaved)) return;
            clamp_saved_progression(incoming);
            const SavedProgression before = saved_;
            merge_saved(saved_, incoming);
            adapter.apply_saved_progression(saved_);
            if (hdr.sender_global_index < kMaxPlayers &&
                hdr.sender_global_index != local_global_index_ &&
                !last_local_level_.empty() && !is_intro_or_menu_level(last_local_level_)) {
                const std::string& who = players[hdr.sender_global_index].display_name.empty()
                                             ? std::string("Teammate")
                                             : players[hdr.sender_global_index].display_name;
                announce_progression_milestones(before, saved_, who, adapter);
            }
            if (role_ == NetworkRole::Host) {
                // Return the merged unlocks to the sender too. Two players may have
                // acquired different powers since the last update.
                PacketWriter relay;
                relay.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::SavedDelta, hdr.sender_global_index, 0});
                SavedProgression merged = saved_;
                clamp_saved_progression(merged);
                relay.write_saved(merged);
                relay.finalize_header();
                broadcast_from_host(relay.bytes(), adds_progress(merged, incoming) ? 0xFF : hdr.sender_global_index);
                if (before.unlocked_powers != saved_.unlocked_powers && !coop_save_slot_.empty()) {
                    save_coop_progress(nullptr, true);
                }
            }
            break;
        }

        case PacketType::EntitySnapshot: {
            const EntityState entity = r.read_entity_state();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (!is_safe_level_name(entity.level_code) || !is_sane_world_vec3(entity.position) ||
                !is_finite_vec3(entity.rotation_deg) || entity.entity_name.size() > 96) return;
            if ((entity.flags & kEntityCollected) == 0 && !within_flood_limit(hdr.sender_global_index, kFloodEntity)) return;
            // Accept updates if sender is in that level, OR if Host is replaying cached level collectibles
            const bool from_host_replay = (role_ == NetworkRole::Client && hdr.sender_global_index == 0);
            if (!from_host_replay && players[hdr.sender_global_index].level_code != entity.level_code) return;
            // Enforce Area-Host authority on non-collectible entity updates
            if (role_ == NetworkRole::Host && (entity.flags & kEntityCollected) == 0 &&
                !players[hdr.sender_global_index].is_area_host) {
                return;
            }
            const EntityState* prev = entity_store_.find(entity.level_code, entity.entity_id);
            const bool was_collected = prev && (prev->flags & kEntityCollected);
            if (role_ == NetworkRole::Host && hdr.sender_global_index != local_global_index_ &&
                (entity.flags & kEntityCollected)) {
                // A collected item is named, and its id is that name's hash, as publish_collected_entity
                // sends it. Re-sending an item already collected scores nothing and isn't relayed.
                if (entity.entity_name.empty() || entity.entity_id != hash_entity_name(entity.entity_name) ||
                    is_reserved_object_name(entity.entity_name) || was_collected || !take_sender_budget(collect_budget_[hdr.sender_global_index], 32.0f, 8.0f)) {
                    return;
                }
            }
            const bool applied = entity_store_.apply(entity);
            if (applied && !was_collected && (entity.flags & kEntityCollected) && !entity.entity_name.empty()) {
                if (role_ == NetworkRole::Host) {
                    pending_collected_records_.push_back(
                        CollectedRecord{hdr.sender_global_index, entity.level_code, entity.entity_name});
                }
                if (entity.level_code == last_local_level_) {
                    adapter.mark_remote_entity_collected(entity.entity_name);
                    if (!from_host_replay) {
                        adapter.play_sound_cue("ItemPickUp");
                    }
                }
            }
            if (role_ == NetworkRole::Host) {
                broadcast_same_level_from_host(dgram.payload, entity.level_code, hdr.sender_global_index);
            }
            break;
        }

        case PacketType::WorldEvent: {
            WorldEvent ev{};
            ev.kind = static_cast<WorldEventKind>(r.read_u8());
            ev.scope = r.read_string();
            ev.key = r.read_string();
            ev.value = r.read_string();
            ev.is_number = r.read_bool();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (!sanitize_world_event(ev)) return;
            if (role_ == NetworkRole::Host && hdr.sender_global_index != local_global_index_ &&
                !host_accepts_world_event(hdr.sender_global_index, ev)) {
                return;
            }

            const bool transient_combat = (ev.kind == WorldEventKind::EnemyDamage ||
                                           ev.kind == WorldEventKind::TeamHeal ||
                                           ev.kind == WorldEventKind::ReviveAction);
            if (!transient_combat) {
                const std::string dkey = world_event_dedup_key(ev);
                auto it = world_events_.find(dkey);
                const bool repeatable_msg = (ev.kind == WorldEventKind::EntityMessage);
                const bool is_dup = (!repeatable_msg && it != world_events_.end() &&
                                     it->second.kind == ev.kind &&
                                     it->second.scope == ev.scope &&
                                     it->second.key == ev.key &&
                                     it->second.value == ev.value &&
                                     it->second.is_number == ev.is_number);
                if (is_dup) return;
                if (it == world_events_.end()) {
                    if (world_events_.size() >= CoopSaveStore::kMaxWorldEvents) return;
                    world_event_order_.push_back(dkey);
                }
                world_events_[dkey] = ev;
            }

            if (role_ == NetworkRole::Host && ev.kind == WorldEventKind::ReviveAction) {
                if (ev.key == "DOWN") {
                    session_.player_sync_table(hdr.sender_global_index).set("isDowned", true);
                    ++down_count_[hdr.sender_global_index];
                } else if (ev.key == "UP") {
                    const int tgt_slot = std::atoi(ev.value.c_str());
                    if (tgt_slot >= 0 && tgt_slot < static_cast<int>(kMaxPlayers)) {
                        session_.player_sync_table(static_cast<std::uint8_t>(tgt_slot)).set("isDowned", false);
                    }
                    session_.player_sync_table(hdr.sender_global_index).set("isDowned", false);
                } else if (ev.key == "BLEED") {
                    session_.player_sync_table(hdr.sender_global_index).set("isDowned", false);
                }
            }

            const bool level_scoped = (ev.kind == WorldEventKind::EntityMessage ||
                                       ev.kind == WorldEventKind::EntityDestroy ||
                                       ev.kind == WorldEventKind::EnemyDamage ||
                                       ev.kind == WorldEventKind::TeamHeal ||
                                       ev.kind == WorldEventKind::ReviveAction);
            if (hdr.sender_global_index != local_global_index_ &&
                (!level_scoped || ev.scope == last_local_level_)) {
                if (ev.kind == WorldEventKind::EnemyDamage) {
                    adapter.note_remote_enemy_attacker(hdr.sender_global_index, ev.key);
                }
                if (ev.kind == WorldEventKind::ReviveAction && ev.key == "DOWN") {
                    const std::string dn = players[hdr.sender_global_index].display_name;
                    adapter.play_sound_cue("AlertDefault");
                    adapter.show_hud_message("[multiplayer] " + dn + " is DOWNED! Walk close to revive them!");
                } else if (ev.kind == WorldEventKind::ReviveAction && ev.key == "UP") {
                    const std::string rn = players[hdr.sender_global_index].display_name;
                    adapter.show_hud_message("[multiplayer] " + rn + " performed a Psychic Revive!");
                }
                adapter.apply_remote_world_event(ev);
            }
            if (hdr.sender_global_index != local_global_index_) {
                if (ev.kind == WorldEventKind::GoalActivate) {
                    adapter.play_sound_cue("GoalAppear");
                    adapter.show_hud_message("[multiplayer] Objective: " + ev.key);
                } else if (ev.kind == WorldEventKind::GoalDeactivate) {
                    adapter.play_sound_cue("GoalScratch");
                    adapter.show_hud_message("[multiplayer] Completed: " + ev.key);
                } else if (ev.kind == WorldEventKind::EntityMessage && ev.scope == last_local_level_) {
                    adapter.play_sound_cue("Find_PSI");
                    adapter.show_hud_message("[multiplayer] World: " + ev.key + " -> " + ev.value);
                } else if (ev.kind == WorldEventKind::InventoryItem) {
                    adapter.play_sound_cue("ItemPickUp");
                    adapter.show_hud_message("[multiplayer] Shared item: " + ev.key);
                }
            }
            if (role_ == NetworkRole::Host) {
                if (transient_combat) {
                    broadcast_same_level_from_host(dgram.payload, ev.scope, hdr.sender_global_index);
                } else {
                    session_.global_sync_table().set("coopEvents", static_cast<std::int64_t>(world_events_.size()));
                    broadcast_from_host(dgram.payload, hdr.sender_global_index);
                }
            }
            break;
        }

        case PacketType::NpcStateBatch: {
            const std::string level_code = r.read_string();
            const std::uint8_t count = r.read_u8();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers || count == 0 || count > 24) return;
            if (!is_safe_level_name(level_code)) return;
            if (!players[hdr.sender_global_index].connected ||
                !players[hdr.sender_global_index].is_area_host ||
                players[hdr.sender_global_index].level_code != level_code) {
                return;
            }
            std::vector<NpcSyncEntry> batch;
            batch.reserve(count);
            for (std::uint8_t k = 0; k < count; ++k) {
                NpcSyncEntry entry = r.read_npc_sync_entry();
                if (!r.ok()) return;
                if (entry.entity_name.empty() || entry.entity_name.size() > 80) continue;
                if (!is_sane_world_vec3(entry.position) || !std::isfinite(entry.yaw)) continue;
                if (entry.anim_name.size() > 128) entry.anim_name.resize(128);
                batch.push_back(std::move(entry));
            }
            if (!within_flood_limit(hdr.sender_global_index, kFloodNpc)) return;
            if (!batch.empty() && hdr.sender_global_index != local_global_index_ &&
                level_code == last_local_level_ && !players[local_global_index_].is_area_host) {
                adapter.apply_remote_npc_states(batch);
            }
            if (role_ == NetworkRole::Host) {
                broadcast_same_level_from_host(dgram.payload, level_code, hdr.sender_global_index);
            }
            break;
        }

        case PacketType::SyncTableDelta: {
            const std::uint8_t table_id = r.read_u8();
            const SyncChange change = r.read_sync_change();
            if (!r.ok()) return;

            if (role_ == NetworkRole::Host) {
                // Enforce Host authority: clients may only mutate their own non-gamemode player sync keys
                if (table_id != hdr.sender_global_index) return;
                if (change.key == "isSeeker" || change.key == "isCaught" || change.key == "team" || change.key == "score" ||
                    change.key == "wins" || change.key == "tags" || change.key == "items" ||
                    change.key == "checkpoint" || change.key == "streak" || change.key == "isDowned" ||
                    change.key == "joinedLate" || change.key == "brStormHits" || change.key == "hitsLeft" ||
                    change.key == "huntMask") {
                    return;
                }
                if (!within_flood_limit(hdr.sender_global_index, kFloodSync)) return;
                // Mods can add keys, so any name is fine, but not endlessly many. A revision far
                // ahead of the table's would stop the host's own changes from ever counting.
                const auto& own = session_.player_sync_table(table_id);
                constexpr std::size_t kMaxPlayerKeys = 96;
                if (change.key.empty() || change.key.size() > 64 || change.revision > own.revision() + 1000000 ||
                    (own.size() >= kMaxPlayerKeys && !own.get(change.key).has_value())) {
                    return;
                }
            }

            if (table_id == kGlobalSyncTableId) {
                session_.global_sync_table().apply_remote(change);
                if (role_ == NetworkRole::Client) {
                    if (change.key == "hub_warp_portal" && std::holds_alternative<bool>(change.value)) {
                        hub_warp_portal_ = std::get<bool>(change.value);
                        adapter.set_hub_portal_enabled(hub_warp_portal_);
                    } else if (change.key == "free_roam_override" && std::holds_alternative<bool>(change.value)) {
                        free_roam_override_ = std::get<bool>(change.value);
                    }
                }
                if (role_ == NetworkRole::Client && pending_mid_round_notice_ &&
                    (change.key == "roundState" || change.key == "gamemode")) {
                    std::string active_mode_label;
                    if (is_teleport_blocked_by_mode(&active_mode_label)) {
                        pending_mid_round_notice_ = false;
                        adapter.show_hud_message("[multiplayer] Mid-round join (" + active_mode_label +
                                                 "): follow the top-right HUD & radar objectives!");
                    }
                }
            } else if (table_id < kMaxPlayers) {
                session_.player_sync_table(table_id).apply_remote(change);
            }

            if (role_ == NetworkRole::Host) {
                broadcast_from_host(dgram.payload, hdr.sender_global_index);
            }
            break;
        }

        case PacketType::ChatMessage: {
            const std::string raw_text = r.read_string();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (hdr.sender_global_index == local_global_index_) return;
            if (role_ == NetworkRole::Host) {
                const auto idx = hdr.sender_global_index;
                if (peer_chat_window_count_[idx] == 0 ||
                    (elapsed_sec_ - peer_chat_window_start_sec_[idx]) >= 3.0f) {
                    peer_chat_window_start_sec_[idx] = elapsed_sec_;
                    peer_chat_window_count_[idx] = 1;
                } else {
                    ++peer_chat_window_count_[idx];
                    if (peer_chat_window_count_[idx] > 8) {
                        ++chat_rate_limited_drops_;
                        return;
                    }
                }
            }
            std::uint8_t whisper_target = 0xFF;
            if (r.remaining() >= 1) {
                whisper_target = r.read_u8();
                if (!r.ok()) return;
            }
            const std::string text = sanitize_printable_text(raw_text, 256);
            if (text.empty()) return;
            const std::string sender_name = players[hdr.sender_global_index].display_name;

            if (whisper_target != 0xFF) {
                if (whisper_target >= kMaxPlayers || !players[whisper_target].connected) return;
                if (role_ == NetworkRole::Host && whisper_target != local_global_index_) {
                    // Private peer-to-peer whisper: forward ONLY to target peer, never broadcast!
                    send_packet_to_peer(whisper_target, dgram.payload);
                    return;
                }
                if (whisper_target != local_global_index_) return;
                push_chat_entry(hdr.sender_global_index, "From " + sender_name, text);
                adapter.play_sound_cue("MenuPopup");
                adapter.show_hud_message("[Whisper from " + sender_name + "] " + text);
                return;
            }

            push_chat_entry(hdr.sender_global_index, sender_name, text);
            const int emote_slot = match_emote_wheel_slot(text);
            const bool is_emote = (emote_slot >= 0);
            if (is_emote) {
                if (players[hdr.sender_global_index].level_code == last_local_level_) {
                    const auto& sender_cdef = CharacterRegistry::find_by_id(players[hdr.sender_global_index].character);
                    const auto voice = CharacterRegistry::select_emote_voice(sender_cdef, emote_slot);
                    preload_voice_bank(adapter, voice.bank);
                    adapter.play_puppet_voice(hdr.sender_global_index, voice.cue);
                    const std::string remote_anim = CharacterRegistry::select_emote_anim(sender_cdef, emote_slot);
                    std::string safe_anim;
                    safe_anim.reserve(remote_anim.size());
                    for (unsigned char ch : remote_anim) {
                        if (ch >= 0x20 && ch <= 0x7E && ch != '\'' && ch != '\\') safe_anim.push_back(static_cast<char>(ch));
                    }
                    // Animate remote teammate's puppet with their exact character emote anim + sparkle aura
                    if (!safe_anim.empty()) {
                        adapter.execute_game_lua("if __psycoop_remote_emote_fx then __psycoop_remote_emote_fx(" +
                                                 std::to_string(hdr.sender_global_index) + ", '" + safe_anim + "', " +
                                                 std::to_string(emote_anim_ticks(remote_anim)) + ") end");
                    } else {
                        adapter.execute_game_lua("if __psycoop_remote_emote_fx then __psycoop_remote_emote_fx(" +
                                                 std::to_string(hdr.sender_global_index) + ") end");
                    }
                    // Co-op Psychic Rally: nearby teammate's Cheer emote heals local player (+2 Mental Health)
                    std::string active_mode;
                    if (auto mv = session_.global_sync_table().get("gamemode");
                        mv && std::holds_alternative<std::string>(*mv)) {
                        active_mode = std::get<std::string>(*mv);
                    }
                    const bool is_coop = active_mode.empty() || active_mode == "coop" ||
                                         active_mode == "boss_rush" || active_mode == "bossrush";
                    if (is_coop && (emote_slot == 0 || emote_slot == 1) && coop_rally_cooldown_sec_ <= 0.0f &&
                        has_player_state(local_global_index_) &&
                        has_player_state(hdr.sender_global_index) &&
                        vec3_dist(latest_states_[local_global_index_].position,
                                  latest_states_[hdr.sender_global_index].position) <= 400.0f) {
                        coop_rally_cooldown_sec_ = 5.0f;
                        adapter.play_sound_cue("RankUpPsi");
                        adapter.execute_game_lua("if __psycoop_coop_rally_heal then __psycoop_coop_rally_heal() end");
                        adapter.show_hud_message("[multiplayer] " + sender_name +
                                                 "'s Psychic Rally restored +2 Mental Health!");
                    }
                }
            } else {
                // Crisp subtle UI chime for player chat messages across all levels
                adapter.play_sound_cue("MenuLetterToggle");
            }
            adapter.show_hud_message("[" + sender_name + "] " + text);
            // Show brief 3D floating speech/emote callout above the speaker's puppet if in the same level
            if (players[hdr.sender_global_index].level_code == last_local_level_ &&
                spawned_puppets_[hdr.sender_global_index]) {
                std::string callout = sanitize_printable_text(text, 40);
                if (text.size() > 40 && callout.size() >= 3) {
                    callout = callout.substr(0, 37) + "...";
                }
                std::string esc;
                for (char c : callout) {
                    if (c == '\'' || c == '\\' || c == '"') esc.push_back('\\');
                    esc.push_back(c);
                }
                adapter.execute_game_lua("if __psycoop_set_puppet_callout then __psycoop_set_puppet_callout(" +
                                         std::to_string(hdr.sender_global_index) + ", '" + esc + "', 150) end");
            }
            if (role_ == NetworkRole::Host) {
                broadcast_from_host(dgram.payload, hdr.sender_global_index);
            }
            break;
        }

        case PacketType::WarpCommand: {
            // Only the authoritative Host (index 0) may issue WarpCommand to Clients
            if (role_ != NetworkRole::Client || hdr.sender_global_index != 0) return;
            const std::string level = r.read_string();
            if (!r.ok() || !is_safe_level_name(level)) return;
            bool has_pos = false;
            Vec3 dest{};
            std::uint8_t target_idx = 0xFF;
            if (r.remaining() >= 13) {
                has_pos = r.read_bool();
                dest = r.read_vec3();
                if (!r.ok() || !is_sane_world_vec3(dest)) has_pos = false;
                if (r.remaining() >= 1) {
                    target_idx = r.read_u8();
                    if (!r.ok()) return;
                }
            }
            if (target_idx != 0xFF && target_idx != local_global_index_) {
                return;
            }
            adapter.play_sound_cue("CensorPortalSwoosh");
            if (has_pos && level == last_local_level_) {
                adapter.teleport_local_player(dest);
                adapter.show_hud_message(is_teleport_blocked_by_mode() ? "[multiplayer] Moved to your starting place!"
                                                                       : "[multiplayer] Summoned beside Host!");
            } else {
                pending_cu_entry_ = false;
                pending_cu_attempts_ = 0;
                if (has_pos) {
                    pending_arrival_target_ = 0;
                    pending_arrival_level_ = level;
                    pending_arrival_timeout_sec_ = 12.0f;
                }
                warp_and_track_level(adapter, level);
            }
            break;
        }

        case PacketType::PlayerPing: {
            const std::string level = r.read_string();
            const Vec3 pos = r.read_vec3();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (!is_safe_level_name(level) || !is_sane_world_vec3(pos)) return;
            if (!players[hdr.sender_global_index].connected) return;
            if (role_ == NetworkRole::Host && hdr.sender_global_index != local_global_index_) {
                const auto idx = hdr.sender_global_index;
                if (peer_ping_window_count_[idx] == 0 ||
                    (elapsed_sec_ - peer_ping_window_start_sec_[idx]) >= 3.0f) {
                    peer_ping_window_start_sec_[idx] = elapsed_sec_;
                    peer_ping_window_count_[idx] = 1;
                } else {
                    ++peer_ping_window_count_[idx];
                    if (peer_ping_window_count_[idx] > 4) {
                        ++ping_rate_limited_drops_;
                        return;
                    }
                }
            }
            ActivePing ping{};
            ping.sender_index = hdr.sender_global_index;
            ping.sender_name = players[hdr.sender_global_index].display_name;
            ping.level_code = level;
            ping.position = pos;
            ping.remaining_sec = 8.0f;
            active_pings_.erase(
                std::remove_if(active_pings_.begin(), active_pings_.end(),
                               [&](const ActivePing& p) { return p.sender_index == ping.sender_index; }),
                active_pings_.end());
            active_pings_.push_back(ping);
            if (level == last_local_level_ && hdr.sender_global_index != local_global_index_) {
                std::string safe_label;
                for (char c : sanitize_printable_text(ping.sender_name, 24)) {
                    if (c == '\'' || c == '\\' || c == '"') safe_label.push_back('\\');
                    safe_label.push_back(c);
                }
                char lua_buf[512];
                std::snprintf(lua_buf, sizeof(lua_buf),
                              "if __psycoop_show_ping then __psycoop_show_ping(%u, %.2f, %.2f, %.2f, '%s') end",
                              static_cast<unsigned>(ping.sender_index),
                              pos.x, pos.y, pos.z, safe_label.c_str());
                adapter.execute_game_lua(lua_buf);
                const auto& sender_cdef = CharacterRegistry::find_by_id(players[hdr.sender_global_index].character);
                adapter.play_random_sound_cue(sender_cdef.sfx_ping.empty() ? "Find_PSI" : sender_cdef.sfx_ping);
                adapter.show_hud_message("[multiplayer] " + ping.sender_name + " pinged a location! (Check radar)");
            }
            if (role_ == NetworkRole::Host) {
                broadcast_same_level_from_host(dgram.payload, level, hdr.sender_global_index);
            }
            break;
        }

        case PacketType::PortalAction: {
            if (role_ != NetworkRole::Host) return;
            const std::uint8_t open_flag = r.read_u8();
            const std::string src_level = r.read_string();
            const std::string dst_level = r.read_string();
            const Vec3 pos = r.read_vec3();
            if (!r.ok() || hdr.sender_global_index >= kMaxPlayers) return;
            if (!players[hdr.sender_global_index].connected) return;
            if (!within_flood_limit(hdr.sender_global_index, kFloodPortal)) return;
            const std::string key = "portal_" + std::to_string(hdr.sender_global_index);
            if (open_flag == 0) {
                session_.global_sync_table().set(key, std::string(""));
                break;
            }
            if (open_flag == 3) {
                session_.global_sync_table().set("cpLevel", std::string(""));
                session_.global_sync_table().set("cpOwner", std::string(""));
                send_chat(players[hdr.sender_global_index].display_name + " cleared the Team Checkpoint.");
                break;
            }
            if (open_flag == 2) {
                if (is_teleport_blocked_by_mode()) return;
                if (!is_safe_level_name(src_level) || is_intro_or_menu_level(src_level) || !is_sane_world_vec3(pos)) {
                    return;
                }
                const std::string owner = players[hdr.sender_global_index].display_name;
                auto& g = session_.global_sync_table();
                g.set("cpLevel", src_level);
                g.set("cpOwner", owner);
                g.set("cpX", static_cast<double>(pos.x));
                g.set("cpY", static_cast<double>(pos.y));
                g.set("cpZ", static_cast<double>(pos.z));
                send_chat(owner + " placed a Team Checkpoint in " + WorldRegistry::short_label(src_level) + "! Use /returncp or F2 to warp back.");
                break;
            }
            if (!is_safe_level_name(src_level) || !is_safe_level_name(dst_level) ||
                is_intro_or_menu_level(src_level) || !is_sane_world_vec3(pos)) {
                return;
            }
            if (!locked_map().empty()) return;
            if (dst_level != "CAMA") {
                if (is_teleport_blocked_by_mode()) return;
                if (is_coop_gated() && !hub_warp_portal_ && !(dst_level == "CU" && unlock_all_items_)) return;
                if (dst_level != "CU" && !WorldRegistry::resolve_level_code(dst_level).has_value()) return;
            }
            WorldPortal p{};
            p.owner_index = hdr.sender_global_index;
            p.owner_name = players[hdr.sender_global_index].display_name;
            p.source_level = src_level;
            p.dest_level = dst_level;
            p.position = pos;
            p.active = true;
            session_.global_sync_table().set(key, serialize_world_portal(p));
            const std::string kind = (dst_level == "CAMA") ? "Town Portal" : (dst_level == "CU" ? "Collective Unconscious Door" : "Psychic Portal");
            const std::string friendly = (dst_level == "CU")
                                             ? std::string("Collective Unconscious (Mental Doors)")
                                             : WorldRegistry::friendly_name(dst_level);
            send_chat(p.owner_name + " opened a " + kind + " -> " +
                      friendly + "! Walk up and press [E] to enter.");
            break;
        }

        default:
            break;
    }
}

} // namespace psycoop
