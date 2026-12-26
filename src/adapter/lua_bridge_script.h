#pragma once

// Shared Lua 4.0 helper script, HUD status-line formatter, and gamemode hook
// used identically by Linux (LD_PRELOAD), macOS (DYLD_INSERT_LIBRARIES), and
// Windows (dinput8.dll) adapters.

#include "adapter/shared_tweaks_lua.h"
#include "mods/character_registry.h"
#include "mods/gamemode_manager.h"
#include "mods/world_registry.h"
#include "net/network_manager.h"
#include "ui/mode_hud_types.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace psycoop {

inline float sanitize_net_float(float v) {
    if (!std::isfinite(v)) return 0.0f;
    return std::clamp(v, -1000000.0f, 1000000.0f);
}

inline std::string escape_lua_single_quoted_str(const std::string& s, std::size_t max_len = 200) {
    std::string out;
    out.reserve(std::min(s.size(), max_len) + 8);
    std::size_t count = 0;
    for (unsigned char uc : s) {
        if (count >= max_len) break;
        if (uc == '\0') continue;
        if (uc == '\n' || uc == '\r' || uc == '\t') {
            out.push_back(' ');
            ++count;
            continue;
        }
        if (uc < 0x20 || uc == 0x7F) continue; // Strip ASCII control characters
        const char c = static_cast<char>(uc);
        if (c == '\\' || c == '\'') out.push_back('\\');
        out.push_back(c);
        ++count;
    }
    return out;
}

inline bool is_valid_level_code(const std::string& code) {
    if (code.empty() || code.size() > 16) return false;
    for (unsigned char c : code) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

// GetCurrentAnimName(Global.player) returns bare filenames like "listen.jan" or "run.jan",
// whereas hooked LoadAnim/LoadBlendAnim/LoadPriorityAnim captures full paths like
// "Anims/DartNew/Melee/Chop1.jan#14" (with optional #seq tag to retrigger consecutive punches).
// Strictly validates characters and rejects path traversal ("..").
inline std::string normalize_raz_anim_path(const std::string& raw_anim) {
    if (raw_anim.empty() || raw_anim.size() > 140) return {};
    if (raw_anim.find("..") != std::string::npos) return {};
    std::string path_part = raw_anim;
    std::string seq_suffix;
    const std::size_t hash_pos = raw_anim.find('#');
    if (hash_pos != std::string::npos) {
        path_part = raw_anim.substr(0, hash_pos);
        const std::string digits = raw_anim.substr(hash_pos + 1);
        if (!digits.empty() && digits.size() <= 10) {
            bool all_digits = true;
            for (unsigned char d : digits) {
                if (d < '0' || d > '9') { all_digits = false; break; }
            }
            if (all_digits) {
                seq_suffix = "#" + digits;
            }
        }
    }
    if (path_part.empty()) return {};
    std::string clean;
    clean.reserve(path_part.size());
    for (unsigned char c : path_part) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                        c == '.' || c == '/' || c == '\\';
        if (!ok) return {};
        clean.push_back(c == '\\' ? '/' : static_cast<char>(c));
    }
    if (clean.find('/') != std::string::npos) {
        return escape_lua_single_quoted_str(clean + seq_suffix, 160);
    }
    return escape_lua_single_quoted_str("anims/dartnew/" + clean + seq_suffix, 160);
}

inline GameMode parse_gamemode_name(const std::string& name) {
    return GameModeManager::mode_from_name(name).value_or(GameMode::Coop);
}

inline std::string format_mmss(std::int64_t total_sec) {
    if (total_sec < 0) total_sec = 0;
    const std::int64_t m = total_sec / 60;
    const std::int64_t s = total_sec % 60;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld",
                  static_cast<long long>(m), static_cast<long long>(s));
    return std::string(buf);
}

inline std::int64_t read_sync_int(const SyncTable& tbl, const std::string& key, std::int64_t fallback = 0) {
    if (auto v = tbl.get(key); v && std::holds_alternative<std::int64_t>(*v)) {
        return std::get<std::int64_t>(*v);
    }
    return fallback;
}

inline std::string read_sync_str(const SyncTable& tbl, const std::string& key) {
    if (auto v = tbl.get(key); v && std::holds_alternative<std::string>(*v)) {
        return std::get<std::string>(*v);
    }
    return {};
}

inline bool read_sync_bool(const SyncTable& tbl, const std::string& key) {
    if (auto v = tbl.get(key); v && std::holds_alternative<bool>(*v)) {
        return std::get<bool>(*v);
    }
    return false;
}

inline double read_sync_double(const SyncTable& tbl, const std::string& key, double fallback = 0.0) {
    if (auto v = tbl.get(key)) {
        if (std::holds_alternative<double>(*v)) return std::get<double>(*v);
        if (std::holds_alternative<std::int64_t>(*v)) return static_cast<double>(std::get<std::int64_t>(*v));
    }
    return fallback;
}

inline std::string build_coop_status_line(const CoopNetworkManager& net, const GameModeManager& gm) {
    if (net.role() == NetworkRole::Disconnected) {
        return "BRAIN TUMBLER v" BRAIN_TUMBLER_VERSION " | STANDBY";
    }
    int count = 0;
    for (const auto& p : net.session().network_players()) {
        if (p.connected) ++count;
    }
    const auto& me = net.session().network_players()[net.local_global_index()];
    const std::string lvl = me.level_code.empty() ? "MENU" : me.level_code;

    std::string mode_suffix;
    const auto& gst = net.session().global_sync_table();
    const std::string mode = read_sync_str(gst, "gamemode");
    if (mode == "hide_and_seek" || mode == "hideseek") {
        const RoundState rs = gm.round_state(net);
        const std::string t = " " + format_mmss(read_sync_int(gst, "timer"));
        if (rs == RoundState::Hiding) mode_suffix = " | H&S:HIDE" + t;
        else if (rs == RoundState::Active) mode_suffix = " | H&S:SEEK" + t;
        else if (rs == RoundState::Ended) mode_suffix = " | H&S:OVER";
        else mode_suffix = " | H&S:WAIT";
    } else if (mode == "figment_hunt" || mode == "hunt") {
        const RoundState rs = gm.round_state(net);
        if (rs == RoundState::Active) {
            mode_suffix = " | HUNT " + format_mmss(read_sync_int(gst, "timer"));
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | HUNT:OVER";
        } else {
            mode_suffix = " | HUNT:WAIT";
        }
    } else if (mode == "king_of_the_mind" || mode == "koth") {
        const RoundState rs = gm.round_state(net);
        if (rs == RoundState::Active) {
            mode_suffix = " | KOTH " + format_mmss(read_sync_int(gst, "timer"));
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | KOTH:OVER";
        } else {
            mode_suffix = " | KOTH:WAIT";
        }
    } else if (mode == "mental_race" || mode == "race") {
        const RoundState rs = gm.round_state(net);
        const std::int64_t my_cp = read_sync_int(net.session().player_sync_table(net.local_global_index()), "checkpoint");
        const std::int64_t total_cp = read_sync_int(gst, "raceCount", GameModeManager::kRaceCheckpointCount);
        if (rs == RoundState::Active) {
            mode_suffix = " | RACE " + format_mmss(read_sync_int(gst, "timer")) +
                          " CP:" + std::to_string(my_cp) + "/" + std::to_string(total_cp);
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | RACE:OVER";
        } else {
            mode_suffix = " | RACE:WAIT";
        }
    } else if (mode == "boss_rush" || mode == "bossrush" || mode == "boss") {
        const RoundState rs = gm.round_state(net);
        const std::int64_t bstage = read_sync_int(gst, "bossStage", 0);
        const std::int64_t btot = read_sync_int(gst, "bossStageTotal", GameModeManager::kBossRushStageCount);
        if (rs == RoundState::Active) {
            mode_suffix = " | BOSS " + std::to_string(bstage) + "/" + std::to_string(btot) +
                          " " + format_mmss(read_sync_int(gst, "timer"));
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | BOSS:CLEAR!";
        } else {
            mode_suffix = " | BOSS RUSH:WAIT";
        }
    } else if (mode == "keep_away" || mode == "keepaway" || mode == "crown" || mode == "psychic_crown") {
        const RoundState rs = gm.round_state(net);
        const std::string holder = read_sync_str(gst, "crownHolder");
        if (rs == RoundState::Active) {
            mode_suffix = " | CROWN " + format_mmss(read_sync_int(gst, "timer")) +
                          (holder.empty() ? " [FREE]" : (" [" + holder + " " + std::to_string(read_sync_int(gst, "crownValue", 25)) + "PT]"));
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | CROWN:OVER";
        } else {
            mode_suffix = " | CROWN:WAIT";
        }
    } else if (mode == "floor_is_lava" || mode == "floorislava" || mode == "lava") {
        const RoundState rs = gm.round_state(net);
        const std::int64_t wave = read_sync_int(gst, "lavaWave", 1);
        if (rs == RoundState::Active) {
            mode_suffix = " | LAVA W" + std::to_string(wave) + " " + format_mmss(read_sync_int(gst, "timer"));
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | LAVA:OVER";
        } else {
            mode_suffix = " | LAVA:WAIT";
        }
    } else if (mode == "freeze_tag" || mode == "freezetag" || mode == "freeze") {
        const RoundState rs = gm.round_state(net);
        if (rs == RoundState::Active) {
            mode_suffix = " | FREEZE " + format_mmss(read_sync_int(gst, "timer"));
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | FREEZE:OVER";
        } else {
            mode_suffix = " | FREEZE:WAIT";
        }
    } else if (mode == "hot_potato" || mode == "hotpotato" || mode == "potato" || mode == "bomb") {
        const RoundState rs = gm.round_state(net);
        const std::int64_t fuse = read_sync_int(gst, "potatoFuse", 0);
        if (rs == RoundState::Active) {
            mode_suffix = " | BOMB " + std::to_string(fuse) + "s";
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | BOMB:OVER";
        } else {
            mode_suffix = " | BOMB:WAIT";
        }
    } else if (mode == "capture_brain" || mode == "scavenger_hunt") {
        const RoundState rs = gm.round_state(net);
        const std::string tag = mode == "capture_brain" ? "BRAIN" : "HUNT";
        mode_suffix = " | " + tag + (rs == RoundState::Active ? " " + format_mmss(read_sync_int(gst, "timer"))
                                     : rs == RoundState::Ended ? ":OVER" : ":WAIT");
    } else if (mode == "battle_royale" || mode == "battleroyale" || mode == "br" || mode == "royale") {
        const RoundState rs = gm.round_state(net);
        const std::int64_t alive = read_sync_int(gst, "brAliveCount", 0);
        if (rs == RoundState::Hiding) {
            mode_suffix = " | BR SKY-DROP " + std::to_string(read_sync_int(gst, "timer")) + "s";
        } else if (rs == RoundState::Active) {
            mode_suffix = " | BR " + std::to_string(alive) + " ALIVE " + format_mmss(read_sync_int(gst, "timer"));
        } else if (rs == RoundState::Ended) {
            mode_suffix = " | BR:VICTORY";
        } else {
            mode_suffix = " | BR:WAIT";
        }
    } else if (mode == "freeroam" || mode == "free_roam" || mode == "hangout" || mode == "chill") {
        mode_suffix = " | FREE-ROAM";
    } else if (mode.rfind("mod_", 0) == 0) {
        const RoundState rs = gm.round_state(net);
        const std::int64_t left = read_sync_int(gst, "timer");
        mode_suffix = " | " + gm.mode_label(net) + (rs == RoundState::Active ? (left > 0 ? " " + format_mmss(left) : "")
                                                    : rs == RoundState::Ended ? ":OVER" : ":WAIT");
    } else {
        mode_suffix = " | CO-OP";
    }
    const std::string pl_mode = read_sync_str(gst, "playlistMode");
    if (!pl_mode.empty()) {
        mode_suffix += (pl_mode == "CHAOS") ? " | PLAYLIST+CHAOS" : " | PLAYLIST";
    }

#ifdef __APPLE__
    const std::string leave_hint = net.compact_hud() ? "" : " | OPT+DEL=LEAVE MP";
#else
    const std::string leave_hint = net.compact_hud() ? "" : " | F12=LEAVE MP";
#endif
    if (net.role() == NetworkRole::Host) {
        std::string room_tag = net.relay_enabled() ? (" | ROOM:" + net.room_code()) : "";
        return "BRAIN TUMBLER | HOST UDP:" + std::to_string(net.local_port()) + room_tag +
               " | " + std::to_string(count) + "/16 | " + lvl + mode_suffix + leave_hint;
    }
    if (!net.is_connected()) {
        std::string via = net.relay_enabled() ? (" ROOM:" + net.room_code()) : "";
        return "BRAIN TUMBLER | CONNECTING" + via + "... | " + lvl + leave_hint;
    }
    return "BRAIN TUMBLER | ONLINE | " + std::to_string(count) + "/16 | " + lvl + mode_suffix + leave_hint;
}

// Where this player should go in Capture the Brain and Scavenger Hunt. At most two, drawn on the radar
// and as thought bubbles in the world.
struct ModeObjective {
    Vec3 pos{};
    std::string label;
    float r = 1.0f, g = 0.85f, b = 0.15f;
};

inline std::vector<ModeObjective> mode_objectives(const CoopNetworkManager& net, const GameModeManager& gm) {
    std::vector<ModeObjective> out;
    if (gm.round_state(net) != RoundState::Active) return out;
    const auto& gst = net.session().global_sync_table();
    const std::uint8_t me = net.local_global_index();
    const std::string level = net.session().network_players()[me].level_code;
    const GameMode mode = gm.current_mode(net);
    if (mode == GameMode::ScavengerHunt) {
        const int map = GameModeManager::hunt_map_of(level);
        const auto spots = GameModeManager::hunt_spots(net, map);
        const std::int64_t mask = read_sync_int(net.session().player_sync_table(me), "huntMask");
        for (std::size_t i = 0; i < spots.size(); ++i) {
            if (mask & (std::int64_t{1} << (map * GameModeManager::kHuntItemsPerMap + static_cast<int>(i)))) continue;
            out.push_back({spots[i], "ITEM", 1.0f, 0.85f, 0.15f});
        }
        return out;
    }
    const int team = GameModeManager::team_of(net, me);
    if (mode != GameMode::CaptureBrain || team == 0 ||
        !WorldRegistry::same_map(read_sync_str(gst, "arenaLevel"), level)) {
        return out;
    }
    const auto place = [&](int side, const char* what) {
        const std::string key = "brain" + std::to_string(side) + what;
        return Vec3{static_cast<float>(read_sync_double(gst, key + "X")), static_cast<float>(read_sync_double(gst, key + "Y")),
                    static_cast<float>(read_sync_double(gst, key + "Z"))};
    };
    const auto add = [&](int side, const Vec3& at, const std::string& label) {
        out.push_back({at, label, side == 1 ? 1.0f : 0.30f, side == 1 ? 0.35f : 0.60f, side == 1 ? 0.30f : 1.0f});
    };
    const auto carrier_at = [&](int side) {
        const std::int64_t who = read_sync_int(gst, "brain" + std::to_string(side) + "Carrier", -1);
        const bool known = who >= 0 && who < static_cast<std::int64_t>(kMaxPlayers) && net.has_player_state(static_cast<std::uint8_t>(who));
        return known ? net.latest_player_state(static_cast<std::uint8_t>(who)).position : place(side, "");
    };
    const int other = 3 - team;
    const std::int64_t mine = read_sync_int(gst, "brain" + std::to_string(team) + "Carrier", -1);
    const std::int64_t theirs = read_sync_int(gst, "brain" + std::to_string(other) + "Carrier", -1);
    if (theirs == me) add(team, place(team, "Jar"), "YOUR JAR");
    else if (theirs < 0) add(other, place(other, ""), "TAKE THIS BRAIN");
    if (mine >= 0) add(team, carrier_at(team), "STOP THE THIEF");
    else if (!read_sync_bool(gst, "brain" + std::to_string(team) + "Home")) add(team, place(team, ""), "SAVE YOUR BRAIN");
    return out;
}

inline void populate_teammate_radar(ModeHudPanel& panel,
                                    const CoopNetworkManager& net,
                                    const GameModeManager& gm) {
    const auto& players = net.session().network_players();
    const std::uint8_t me_idx = net.local_global_index();
    const GameMode mode = gm.current_mode(net);
    const RoundState rs = gm.round_state(net);
    const auto& gst = net.session().global_sync_table();
    if (mode != GameMode::Coop && mode != GameMode::FreeRoam) {
        if (rs == RoundState::Ended) {
            const std::string podium = read_sync_str(gst, "podiumSummary");
            if (!podium.empty()) {
                panel.role_banner = podium;
            }
        }
        if (rs == RoundState::Waiting || rs == RoundState::Ended) {
            int rdy = 0;
            int tot = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (!players[i].connected) continue;
                ++tot;
                if (read_sync_bool(net.session().player_sync_table(i), "ready")) ++rdy;
            }
            if (tot >= 2 && rdy > 0) {
                panel.subtitle += "  |  READY " + std::to_string(rdy) + "/" + std::to_string(tot);
            }
        }
        if (GameModeManager::teams_on(net) && rs == RoundState::Active) {
            const std::int64_t red = GameModeManager::team_score(net, 1), blue = GameModeManager::team_score(net, 2);
            const std::int64_t goal = read_sync_int(gst, "scoreGoal");
            const int mine = GameModeManager::team_of(net, me_idx);
            panel.subtitle += "  |  RED " + std::to_string(red) + " - " + std::to_string(blue) + " BLUE";
            if (mine != 0) panel.title += std::string("  ") + GameModeManager::team_name(mine) + " TEAM";
            if (goal > 0) {
                panel.progress_fraction = std::min(1.0f, static_cast<float>(std::max(red, blue)) / static_cast<float>(goal));
                panel.progress_label = std::string(red >= blue ? "RED " : "BLUE ") + std::to_string(std::max(red, blue)) + "/" + std::to_string(goal);
            }
        }
        if (mode == GameMode::BattleRoyale) {
            panel.hotkey_strip = (rs == RoundState::Hiding)
                ? ("[WASD] STEER SKY-DROP  [RMB/E/Q] BLAST/LEV/SHIELD  |  " + panel.hotkey_strip)
                : ("[RMB/E/Q] BLAST/LEV/SHIELD  [LMB] FIGHT  |  " + panel.hotkey_strip);
        } else if (mode == GameMode::FloorIsLava) {
            panel.hotkey_strip = "[RMB] LEVITATE HIGH  [SPACE] JUMP  [E] SHIELD  |  " + panel.hotkey_strip;
        } else if (mode == GameMode::HideAndSeek) {
            const bool is_s = read_sync_bool(net.session().player_sync_table(me_idx), "isSeeker");
            panel.hotkey_strip = is_s
                ? ("[RMB] CLAIRVOYANCE  [E] LEVITATE  [TOUCH] CATCH  |  " + panel.hotkey_strip)
                : ("[RMB] INVISIBILITY  [E] LEVITATE  [Q] CONFUSE  |  " + panel.hotkey_strip);
        } else if (mode == GameMode::PsychicCrown) {
            panel.hotkey_strip = "[LMB] ATTACK  [TOUCH] TAKE THE CROWN  |  " + panel.hotkey_strip;
        } else if (mode == GameMode::FreezeTag || mode == GameMode::HotPotato) {
            panel.hotkey_strip = "[RMB/E/Q] MODE POWERS  [TOUCH] TAG/PASS  |  " + panel.hotkey_strip;
        } else if (mode == GameMode::MentalRace || mode == GameMode::KingOfTheMind || mode == GameMode::FigmentHunt ||
                   mode == GameMode::CaptureBrain || mode == GameMode::ScavengerHunt) {
            panel.hotkey_strip = "[RMB] LEVITATE/SHIELD  [E] BLAST  FOLLOW 3D BEACON  |  " + panel.hotkey_strip;
        }
    } else if (mode == GameMode::FreeRoam) {
        panel.hotkey_strip = "[RMB/E/Q] LEV/BLAST/TK  [B] EMOTE  /townportal  |  " + panel.hotkey_strip;
    }
    const bool story_waiting = net.story_waiting();
    int story_ready = 0, story_players = 0;
    if (story_waiting) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!players[i].connected) continue;
            ++story_players;
            if (read_sync_bool(net.session().player_sync_table(i), "ready")) ++story_ready;
        }
        panel.subtitle = "WAITING TO START  |  READY " + std::to_string(story_ready) + "/" + std::to_string(story_players);
    }
    const int cd_sec_early = net.countdown_seconds_left();
    if (cd_sec_early > 0) {
        panel.accent = ModeHudAccent::Gold;
        panel.center_alert = "PSYCHIC COUNTDOWN: " + std::to_string(cd_sec_early) + "...";
    } else if (cd_sec_early == 0) {
        panel.accent = ModeHudAccent::Lime;
        panel.center_alert = "GO!! GO!! GO!!";
    } else if (story_waiting) {
        const bool me_rdy = read_sync_bool(net.session().player_sync_table(me_idx), "ready");
        const std::string count = std::to_string(story_ready) + "/" + std::to_string(story_players);
        panel.accent = me_rdy ? ModeHudAccent::Lime : ModeHudAccent::Gold;
#ifdef __APPLE__
        const std::string how = "OPT+2";
#else
        const std::string how = "F2";
#endif
        panel.center_alert = me_rdy ? "YOU'RE READY (" + count + "). WAITING FOR THE OTHERS"
                                    : "THE STORY STARTS WHEN EVERYONE IS READY (" + count + ") - Type /ready or open " + how;
    } else if (read_sync_bool(gst, "readyCheckActive") &&
               (panel.center_alert.empty() || rs == RoundState::Ended)) {
        const std::int64_t rcnt = read_sync_int(gst, "readyCheckReady", 0);
        const std::int64_t rtot = std::max<std::int64_t>(1, read_sync_int(gst, "readyCheckTotal", 1));
        const std::int64_t rsec = read_sync_int(gst, "readyCheckSec", 0);
        const bool me_rdy = read_sync_bool(net.session().player_sync_table(me_idx), "ready");
        panel.accent = me_rdy ? ModeHudAccent::Lime : ModeHudAccent::Gold;
        panel.center_alert = me_rdy
                                 ? ("READY CHECK: YOU ARE READY! (" + std::to_string(rcnt) + "/" +
                                    std::to_string(rtot) + ", " + std::to_string(rsec) + "s)")
                                 : ("READY CHECK (" + std::to_string(rcnt) + "/" + std::to_string(rtot) +
#ifdef __APPLE__
                                    ") - Type /ready or open OPT+2! (" + std::to_string(rsec) + "s)");
#else
                                    ") - Type /ready or open F2! (" + std::to_string(rsec) + "s)");
#endif
    } else if (read_sync_bool(gst, "voteActive") &&
               (panel.center_alert.empty() || rs == RoundState::Ended)) {
        const std::string vlbl = read_sync_str(gst, "voteLabel");
        const std::int64_t vyes = read_sync_int(gst, "voteYes", 1);
        const std::int64_t vneed = std::max<std::int64_t>(1, read_sync_int(gst, "voteNeeded", 1));
        const std::int64_t vsec = read_sync_int(gst, "voteSec", 0);
        panel.accent = ModeHudAccent::Gold;
        panel.center_alert = "VOTE: " + vlbl + " (" + std::to_string(vyes) + "/" +
                             std::to_string(vneed) + " YES, " + std::to_string(vsec) + "s) - /yes or /no";
    } else if (read_sync_int(gst, "duelState", 0) == 1 &&
               read_sync_int(gst, "duelP2", -1) == static_cast<std::int64_t>(me_idx) &&
               (panel.center_alert.empty() || rs == RoundState::Ended)) {
        const std::string p1n = read_sync_str(gst, "duelP1Name");
        const std::int64_t dsec = read_sync_int(gst, "duelSec", 0);
        panel.accent = ModeHudAccent::Gold;
        panel.center_alert = "DUEL CHALLENGE from " + p1n + "! /accept or /decline (" + std::to_string(dsec) + "s)";
    } else if (read_sync_int(gst, "duelState", 0) == 2 &&
               (read_sync_int(gst, "duelP1", -1) == static_cast<std::int64_t>(me_idx) ||
                read_sync_int(gst, "duelP2", -1) == static_cast<std::int64_t>(me_idx)) &&
               (panel.center_alert.empty() || rs == RoundState::Ended)) {
        const std::string p1n = read_sync_str(gst, "duelP1Name");
        const std::string p2n = read_sync_str(gst, "duelP2Name");
        const std::int64_t dsec = read_sync_int(gst, "duelSec", 0);
        panel.accent = ModeHudAccent::Red;
        panel.center_alert = "PSYCHIC DUEL: " + p1n + " vs " + p2n + " (" + std::to_string(dsec) + "s)";
    }
    const std::string& my_lvl = players[me_idx].level_code;
    if (my_lvl.empty() || my_lvl == "STMU" || my_lvl == "MENU" || my_lvl == "INIT") {
        return;
    }

    const bool hide_opponents = (mode == GameMode::HideAndSeek) &&
                                (rs == RoundState::Hiding || rs == RoundState::Active);
    const bool me_seeker = read_sync_bool(net.session().player_sync_table(me_idx), "isSeeker");

    const PlayerState& my_state = net.latest_player_state(me_idx);
    // Psychonauts yaw is in degrees around Y; rotate world (dx, dz) into local forward/right radar space
    constexpr float kDegToRad = 0.0174532925f;
    const float yaw_rad = my_state.rotation_deg.y * kDegToRad;
    const float sin_y = std::sin(yaw_rad);
    const float cos_y = std::cos(yaw_rad);
    constexpr float kRadarRange = 2400.0f; // ~24m radius before clamping to edge

    auto project_point = [&](const Vec3& pos, float& out_rx, float& out_ry, float& out_dist_m) {
        const float dx = pos.x - my_state.position.x;
        const float dz = pos.z - my_state.position.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        out_dist_m = dist / 100.0f;
        // Forward vector in Psychonauts: (sin(yaw), cos(yaw)), Right: (cos(yaw), -sin(yaw))
        const float fwd = dx * sin_y + dz * cos_y;
        const float right = dx * cos_y - dz * sin_y;
        float nx = right / kRadarRange;
        float ny = fwd / kRadarRange;
        const float mag = std::sqrt(nx * nx + ny * ny);
        if (mag > 0.92f) {
            nx = (nx / mag) * 0.92f;
            ny = (ny / mag) * 0.92f;
        }
        out_rx = nx;
        out_ry = ny;
    };

    float nearest_m = 9999.0f;
    std::string nearest_name;
    const bool teams = GameModeManager::teams_on(net);
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (i == me_idx || !players[i].connected) continue;
        if (players[i].level_code != my_lvl) continue;
        const bool p_seeker = read_sync_bool(net.session().player_sync_table(i), "isSeeker");
        if (hide_opponents && (p_seeker != me_seeker)) continue;

        const PlayerState& ps = net.latest_player_state(i);
        const auto& cdef = CharacterRegistry::find_by_id(players[i].character);
        const bool p_caught = read_sync_bool(net.session().player_sync_table(i), "isCaught");
        RadarBlip blip{};
        project_point(ps.position, blip.rel_x, blip.rel_y, blip.dist_meters);
        blip.is_seeker = (mode == GameMode::HideAndSeek || mode == GameMode::FreezeTag || mode == GameMode::HotPotato) && p_seeker;
        if (blip.is_seeker) {
            blip.r = 1.0f; blip.g = 0.22f; blip.b = 0.22f;
        } else if (mode == GameMode::FreezeTag && p_caught) {
            blip.is_ping = true;
            blip.r = 0.20f; blip.g = 0.92f; blip.b = 1.0f;
        } else if (teams) {
            const bool red = GameModeManager::team_of(net, i) == 1;
            blip.r = red ? 1.0f : 0.30f; blip.g = red ? 0.35f : 0.60f; blip.b = red ? 0.30f : 1.0f;
        } else {
            blip.r = cdef.tint_r; blip.g = cdef.tint_g; blip.b = cdef.tint_b;
        }
        if (mode == GameMode::HotPotato && p_seeker) {
            blip.label = "BOMB:" + players[i].display_name;
        } else if (mode == GameMode::FreezeTag && p_caught) {
            blip.label = "THAW:" + players[i].display_name;
        } else {
            blip.label = players[i].display_name;
        }
        if (blip.dist_meters < nearest_m) {
            nearest_m = blip.dist_meters;
            nearest_name = blip.label;
        }
        panel.radar_blips.push_back(std::move(blip));
    }

    std::string objective_footer;
    const std::string arena_lvl = read_sync_str(gst, "arenaLevel");
    const bool in_menu_lvl = (my_lvl.empty() || my_lvl == "STMU" || my_lvl == "MENU" || my_lvl == "INIT" || my_lvl == "ST00");
    const bool in_arena_lvl = !in_menu_lvl && (arena_lvl.empty() || arena_lvl == my_lvl);
    if (mode == GameMode::KingOfTheMind && rs == RoundState::Active && in_arena_lvl) {
        Vec3 beacon{
            static_cast<float>(read_sync_double(gst, "kothX")),
            static_cast<float>(read_sync_double(gst, "kothY")),
            static_cast<float>(read_sync_double(gst, "kothZ")),
        };
        RadarBlip blip{};
        project_point(beacon, blip.rel_x, blip.rel_y, blip.dist_meters);
        blip.is_ping = true;
        blip.r = 1.0f; blip.g = 0.85f; blip.b = 0.15f;
        blip.label = "KING";
        char obuf[64];
        std::snprintf(obuf, sizeof(obuf), "BEACON %.0fm", blip.dist_meters);
        objective_footer = obuf;
        panel.radar_blips.push_back(std::move(blip));
    } else if (mode == GameMode::PsychicCrown && rs == RoundState::Active && in_arena_lvl) {
        const std::int64_t holder_idx = read_sync_int(gst, "crownHolderIdx", -1);
        const bool i_hold_crown = (holder_idx == static_cast<std::int64_t>(me_idx));
        if (!i_hold_crown) {
            Vec3 crown_pos{
                static_cast<float>(read_sync_double(gst, "crownX")),
                static_cast<float>(read_sync_double(gst, "crownY")),
                static_cast<float>(read_sync_double(gst, "crownZ")),
            };
            if (holder_idx >= 0 && holder_idx < static_cast<std::int64_t>(kMaxPlayers) &&
                net.has_player_state(static_cast<std::uint8_t>(holder_idx))) {
                crown_pos = net.latest_player_state(static_cast<std::uint8_t>(holder_idx)).position;
            }
            RadarBlip blip{};
            project_point(crown_pos, blip.rel_x, blip.rel_y, blip.dist_meters);
            blip.is_ping = true;
            blip.r = 1.0f; blip.g = 0.85f; blip.b = 0.12f;
            blip.label = "CROWN";
            char obuf[64];
            std::snprintf(obuf, sizeof(obuf), "CROWN %.0fm", blip.dist_meters);
            objective_footer = obuf;
            panel.radar_blips.push_back(std::move(blip));
        } else {
            objective_footer = "HOLDING CROWN!";
        }
    } else if (mode == GameMode::MentalRace && rs == RoundState::Active && in_arena_lvl) {
        const std::int64_t cp = read_sync_int(net.session().player_sync_table(me_idx), "checkpoint");
        const std::int64_t total_cp = read_sync_int(gst, "raceCount", GameModeManager::kRaceCheckpointCount);
        if (cp >= 0 && cp < total_cp) {
            const std::string pfx = "raceCp" + std::to_string(cp % GameModeManager::kRaceCheckpointCount);
            Vec3 cp_pos{
                static_cast<float>(read_sync_double(gst, pfx + "X")),
                static_cast<float>(read_sync_double(gst, pfx + "Y")),
                static_cast<float>(read_sync_double(gst, pfx + "Z")),
            };
            RadarBlip blip{};
            project_point(cp_pos, blip.rel_x, blip.rel_y, blip.dist_meters);
            blip.is_ping = true;
            blip.r = 0.25f; blip.g = 0.95f; blip.b = 1.0f;
            blip.label = "CP" + std::to_string(cp + 1);
            char obuf[64];
            std::snprintf(obuf, sizeof(obuf), "CP %lld/%lld %.0fm",
                          static_cast<long long>(cp + 1), static_cast<long long>(total_cp),
                          blip.dist_meters);
            objective_footer = obuf;
            panel.radar_blips.push_back(std::move(blip));
        }
    } else if (mode == GameMode::BattleRoyale &&
               (rs == RoundState::Hiding || rs == RoundState::Active) && in_arena_lvl) {
        Vec3 zone_pos{
            static_cast<float>(read_sync_double(gst, "brZoneX")),
            static_cast<float>(read_sync_double(gst, "brZoneY")),
            static_cast<float>(read_sync_double(gst, "brZoneZ")),
        };
        RadarBlip blip{};
        project_point(zone_pos, blip.rel_x, blip.rel_y, blip.dist_meters);
        blip.is_ping = true;
        blip.r = 1.0f; blip.g = 0.85f; blip.b = 0.15f;
        blip.label = "ZONE";
        char obuf[64];
        std::snprintf(obuf, sizeof(obuf), "ZONE %.0fm", blip.dist_meters);
        objective_footer = obuf;
        panel.radar_blips.push_back(std::move(blip));
    }

    for (const auto& goal : mode_objectives(net, gm)) {
        RadarBlip blip{};
        project_point(goal.pos, blip.rel_x, blip.rel_y, blip.dist_meters);
        blip.is_ping = true;
        blip.r = goal.r; blip.g = goal.g; blip.b = goal.b;
        blip.label = goal.label;
        if (objective_footer.empty()) {
            char obuf[64];
            std::snprintf(obuf, sizeof(obuf), "%s %.0fm", goal.label.c_str(), blip.dist_meters);
            objective_footer = obuf;
        }
        panel.radar_blips.push_back(std::move(blip));
    }

    for (const auto& ping : net.active_pings()) {
        if (ping.level_code != my_lvl) continue;
        RadarBlip blip{};
        project_point(ping.position, blip.rel_x, blip.rel_y, blip.dist_meters);
        blip.is_ping = true;
        blip.r = 1.0f; blip.g = 0.85f; blip.b = 0.20f;
        blip.label = "!" + ping.sender_name;
        panel.radar_blips.push_back(std::move(blip));
    }

    // Show Diablo-style player-dropped Psychic Portals in the current map on the Psychic Radar
    for (const auto& wp : net.list_world_portals_in_level(my_lvl)) {
        RadarBlip blip{};
        project_point(wp.position, blip.rel_x, blip.rel_y, blip.dist_meters);
        blip.is_ping = true;
        if (wp.dest_level == "CAMA") {
            blip.r = 0.15f; blip.g = 0.92f; blip.b = 1.0f;
            blip.label = "TP->HUB";
        } else if (wp.dest_level == "CU") {
            blip.r = 1.0f; blip.g = 0.80f; blip.b = 0.22f;
            blip.label = "P->CU";
        } else {
            blip.r = 0.88f; blip.g = 0.30f; blip.b = 1.0f;
            blip.label = "P->" + wp.dest_level;
        }
        if (blip.dist_meters <= 3.0f && objective_footer.empty()) {
            objective_footer = "PRESS E -> " + wp.dest_level;
        }
        panel.radar_blips.push_back(std::move(blip));
    }

    // Show Shared Team Psychic Checkpoint in the current map as an emerald radar blip
    if (auto cp = net.active_team_checkpoint(); cp && cp->level_code == my_lvl) {
        RadarBlip blip{};
        project_point(cp->position, blip.rel_x, blip.rel_y, blip.dist_meters);
        blip.is_ping = true;
        blip.r = 0.20f; blip.g = 1.0f; blip.b = 0.55f;
        blip.label = "CP";
        if (objective_footer.empty()) {
            char cbuf[64];
            std::snprintf(cbuf, sizeof(cbuf), "TEAM CP %.0fm", blip.dist_meters);
            objective_footer = cbuf;
        }
        panel.radar_blips.push_back(std::move(blip));
    }

    if (net.is_spectating() && panel.center_alert.empty()) {
        int spec_pos = 0;
        int spec_tot = 0;
        const std::uint8_t tgt_slot = net.spectate_target_slot();
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (i == me_idx || !players[i].connected || players[i].level_code != my_lvl) continue;
            ++spec_tot;
            if (i == tgt_slot) spec_pos = spec_tot;
        }
        const std::string idx_tag = (spec_tot >= 2 && spec_pos > 0)
                                        ? (" (" + std::to_string(spec_pos) + "/" + std::to_string(spec_tot) + ")")
                                        : "";
        panel.center_alert = net.is_glimpsing() ? "CLAIRVOYANCE: YOU SEE " + net.spectate_target_name() : "SPECTATING: " + net.spectate_target_name() + idx_tag +
                             "  (/spectate next | /spectate off)";
    }
    if (!net.show_radar()) {
        panel.show_radar = false;
        panel.radar_blips.clear();
        panel.radar_footer.clear();
    } else if (!panel.radar_blips.empty()) {
        panel.show_radar = true;
        if (!objective_footer.empty()) {
            panel.radar_footer = objective_footer;
        } else if (!nearest_name.empty()) {
            char fbuf[64];
            std::snprintf(fbuf, sizeof(fbuf), "%s %.0fm", nearest_name.c_str(), nearest_m);
            panel.radar_footer = fbuf;
        } else {
            panel.radar_footer = "PING ACTIVE";
        }
    }
}

inline constexpr std::chrono::milliseconds kDyingTime{2000};

inline bool won_round(const CoopNetworkManager& net, std::uint8_t slot) {
    return read_sync_str(net.session().global_sync_table(), "winnerSlots").find("," + std::to_string(slot) + ",") != std::string::npos;
}

// Out of the round, and not back yet. In Freeze Tag "isCaught" only means frozen.
inline bool is_ghost(const CoopNetworkManager& net, GameMode mode, RoundState rs, std::uint8_t slot) {
    if (mode == GameMode::Coop || mode == GameMode::FreeRoam || mode == GameMode::FreezeTag || slot >= kMaxPlayers) return false;
    if (!net.session().network_players()[slot].connected || !read_sync_bool(net.session().player_sync_table(slot), "isCaught")) return false;
    if (rs == RoundState::Hiding || rs == RoundState::Active) return true;
    return rs == RoundState::Ended && !won_round(net, slot) &&
           read_sync_int(net.session().global_sync_table(), "timer") > read_sync_int(net.session().global_sync_table(), "ghostsBack");
}

inline ModeHudPanel build_mode_hud_base(const CoopNetworkManager& net, const GameModeManager& gm) {
    ModeHudPanel panel{};
    if (net.is_reconnecting_to_host()) {
        panel.visible = true;
        panel.accent = ModeHudAccent::Red;
        panel.title = "HOST CONNECTION LOST";
        const int secs = static_cast<int>(net.host_reconnect_seconds_left() + 0.9f);
        panel.subtitle = "RECONNECTING... (" + std::to_string(secs) + "s BEFORE MAIN MENU)";
        panel.center_alert = "HOST DISCONNECTED - RECONNECTING (" + std::to_string(secs) + "s)";
        panel.progress_fraction = std::max(0.0f, std::min(1.0f, net.host_reconnect_seconds_left() / 8.0f));
        panel.progress_label = "RETRY " + std::to_string(secs) + "s";
        return panel;
    }
    if (!net.is_connected()) {
        return panel;
    }
    panel.photo_mode = net.photo_mode();

#ifdef __APPLE__
    constexpr const char* kStartRoundHint = "PRESS OPT+0 TO START";
    if (!net.compact_hud()) {
        panel.hotkey_strip = (net.role() == NetworkRole::Host)
                                 ? "[OPT+2] MENU  [OPT+3] CHAT  [B] EMOTES  [OPT+5] PING  [OPT+6] CHAR  [OPT+9] ROSTER  [OPT+0] ROUND  [OPT+-] MODE"
                                 : "[OPT+2] MENU  [OPT+3] CHAT  [B] EMOTES  [OPT+5] PING  [OPT+6] CHAR  [OPT+9] ROSTER  [OPT+DEL] LEAVE";
    }
#else
    constexpr const char* kStartRoundHint = "PRESS F10 TO START";
    if (!net.compact_hud()) {
        panel.hotkey_strip = (net.role() == NetworkRole::Host)
                                 ? "[F2] MENU  [F3] CHAT  [B] EMOTES  [F5] PING  [F6] CHAR  [F9] ROSTER  [F10] ROUND  [F11] MODE"
                                 : "[F2] MENU  [F3] CHAT  [B] EMOTES  [F5] PING  [F6] CHAR  [F9] ROSTER  [F12] LEAVE";
    }
#endif

    const auto& gst = net.session().global_sync_table();
    const auto& players = net.session().network_players();
    const std::uint8_t me_idx = net.local_global_index();
    const GameMode mode = gm.current_mode(net);
    const RoundState rs = gm.round_state(net);
    const std::int64_t round_num = read_sync_int(gst, "roundNumber");
    const std::int64_t timer = read_sync_int(gst, "timer");
    const std::string winner = read_sync_str(gst, "winner");

    struct ScoreRow {
        std::uint8_t idx = 0;
        std::string name;
        std::int64_t score = 0;
        std::int64_t wins = 0;
        std::int64_t items = 0;
        std::int64_t tags = 0;
        std::int64_t checkpoint = 0;
        bool seeker = false;
        std::string level;
    };
    std::vector<ScoreRow> rows;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!players[i].connected) continue;
        const auto& pst = net.session().player_sync_table(i);
        rows.push_back(ScoreRow{
            i,
            (GameModeManager::teams_on(net) && GameModeManager::team_of(net, i) != 0
                 ? std::string("[") + GameModeManager::team_name(GameModeManager::team_of(net, i)) + "] " : std::string()) +
                players[i].display_name,
            read_sync_int(pst, "score"),
            read_sync_int(pst, "wins"),
            read_sync_int(pst, "items"),
            read_sync_int(pst, "tags"),
            read_sync_int(pst, "checkpoint"),
            read_sync_bool(pst, "isSeeker"),
            players[i].level_code.empty() ? "MENU" : players[i].level_code
        });
    }

    panel.visible = true;

    if (mode == GameMode::Coop) {
        panel.accent = ModeHudAccent::Lime;
        panel.title = net.is_coop_gated() ? "CO-OP STORY" : "CO-OP OPEN WORLD";
        const auto& sp = net.saved_progression();
        const std::int64_t collected = read_sync_int(gst, "coopCollected");
        const std::int64_t events = read_sync_int(gst, "coopEvents", static_cast<std::int64_t>(net.world_event_count()));
        panel.subtitle = "RANK " + std::to_string(sp.psi_rank) +
                         " | AH:" + std::to_string(sp.arrowheads) +
                         " | ITEMS:" + std::to_string(collected) +
                         " | SYNC:" + std::to_string(events);
        const std::string boss_name = read_sync_str(gst, "bossName");
        const std::string boss_lvl = read_sync_str(gst, "bossLevel");
        const std::string my_lvl = players[me_idx].level_code;
        if (!boss_name.empty() && !my_lvl.empty() && boss_lvl == my_lvl) {
            const std::int64_t bhp = std::max<std::int64_t>(0, std::min<std::int64_t>(100, read_sync_int(gst, "bossHpPct", 100)));
            const std::string btgt = read_sync_str(gst, "bossTarget");
            panel.accent = ModeHudAccent::Red;
            panel.role_banner = "BOSS: " + boss_name +
                                (btgt.empty() ? "" : ("  |  TARGET: " + btgt));
            panel.progress_fraction = static_cast<float>(bhp) / 100.0f;
            panel.progress_label = boss_name + " " + std::to_string(bhp) + "%";
        }
        std::sort(rows.begin(), rows.end(), [](const ScoreRow& a, const ScoreRow& b) {
            if (a.items != b.items) return a.items > b.items;
            return a.idx < b.idx;
        });
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            const auto& rpst = net.session().player_sync_table(r.idx);
            std::string line = r.name + " @ " + r.level;
            if (r.items > 0) line += " (" + std::to_string(r.items) + " ITEMS)";
            if (read_sync_bool(rpst, "isDowned")) line += " [DOWNED!]";
            if (r.idx == me_idx) {
                line += " *";
                panel.local_rank_index = static_cast<int>(k);
            }
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    // Sort competitive scoreboard by score desc, then wins desc
    std::sort(rows.begin(), rows.end(), [](const ScoreRow& a, const ScoreRow& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.wins != b.wins) return a.wins > b.wins;
        return a.idx < b.idx;
    });

    const bool me_seeker = read_sync_bool(net.session().player_sync_table(me_idx), "isSeeker");
    const bool me_caught = read_sync_bool(net.session().player_sync_table(me_idx), "isCaught");
    // Someone who joined mid-round wasn't eliminated.
    const bool me_late = read_sync_bool(net.session().player_sync_table(me_idx), "joinedLate");
    const auto out_banner = [me_late, timer](const char* eliminated) {
        if (!me_late) return std::string(eliminated);
        // Not every mode has a clock, and a round can end early
        return "YOU PLAY NEXT ROUND" + (timer > 0 ? ", IN " + format_mmss(timer) + " OR LESS" : std::string()) +
               ". WATCH FROM THE F2 MENU";
    };

    if (mode == GameMode::HideAndSeek) {
        panel.title = "HIDE & SEEK" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        int hiders_left = 0;
        for (const auto& r : rows) {
            if (!r.seeker && !read_sync_bool(net.session().player_sync_table(r.idx), "isCaught")) {
                ++hiders_left;
            }
        }
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Cyan;
            panel.subtitle = "WAITING FOR 2+ PLAYERS IN ARENA";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Hiding) {
            panel.accent = me_seeker ? ModeHudAccent::Red : ModeHudAccent::Cyan;
            panel.subtitle = "HIDING: " + format_mmss(timer) + "  |  HIDERS: " + std::to_string(hiders_left);
            panel.role_banner = me_seeker ? (read_sync_bool(gst, "seekerCensors") ? "ROLE: CENSOR (FROZEN)" : "ROLE: SEEKER (FROZEN)") : "ROLE: HIDER (RUN & HIDE!)";
            panel.center_alert = me_seeker
                                     ? ("SEEKER FROZEN! HIDERS SCATTERING (" + std::to_string(timer) + "s)")
                                     : ("HIDE NOW! SEEKER RELEASED IN " + std::to_string(timer) + "s");
            panel.progress_fraction = std::max(0.0f, std::min(1.0f, static_cast<float>(timer) / 20.0f));
            panel.progress_label = "HIDE " + format_mmss(timer);
        } else if (rs == RoundState::Active) {
            panel.accent = me_seeker ? ModeHudAccent::Red : (me_caught ? ModeHudAccent::Gold : ModeHudAccent::Cyan);
            panel.subtitle = "SEEK: " + format_mmss(timer) + "  |  HIDERS LEFT: " + std::to_string(hiders_left);
            panel.role_banner = me_seeker
                                    ? (read_sync_bool(gst, "seekerCensors") ? "ROLE: CENSOR - FIND HIDERS (+100)" : "ROLE: SEEKER - FIND HIDERS (+100)")
                                    : (me_caught ? out_banner("CAUGHT! FLY AROUND AS A FIGMENT, OR /spectate")
                                                 : std::string("ROLE: HIDER - SURVIVE (+250)"));
            panel.progress_fraction = std::max(0.0f, std::min(1.0f, static_cast<float>(timer) / 180.0f));
            panel.progress_label = "SEEK " + format_mmss(timer);
            if (hiders_left == 1 && rows.size() >= 3 && !me_caught) {
                panel.center_alert = me_seeker ? "ONE HIDER LEFT!" : "YOU'RE THE LAST HIDER! HOLD OUT!";
            }
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "ROUND OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "WINNERS: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = (winner.empty() ? "ROUND OVER" : (winner + " WIN!")) +
                                 "  NEXT ROUND IN " + std::to_string(timer) + "s";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            const bool r_caught = read_sync_bool(net.session().player_sync_table(r.idx), "isCaught");
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "PTS " + std::to_string(r.wins) + "W";
            line += r.seeker ? " [SEEK]" : (r_caught ? " [CAUGHT]" : " [HIDE]");
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::FigmentHunt) {
        const std::int64_t goal = read_sync_int(gst, "scoreGoal", 200);
        panel.title = "FIGMENT HUNT" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        panel.accent = ModeHudAccent::Gold;
        if (rs == RoundState::Waiting) {
            panel.subtitle = "WAITING FOR 2+ PLAYERS IN LEVEL";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Active) {
            panel.subtitle = "TIME: " + format_mmss(timer) + "  |  GOAL: " + std::to_string(goal) + " PTS";
            panel.role_banner = "FIGMENT +10 | CARD/VAULT/BAGGAGE +25";
            if (read_sync_bool(gst, "raceHold")) {
                panel.role_banner = "WAIT FOR GO";
                panel.center_alert = "WAITING FOR EVERYONE TO LOAD IN";
            }
            const std::int64_t lead = rows.empty() ? 0 : rows.front().score;
            panel.progress_fraction = (goal > 0) ? std::max(0.0f, std::min(1.0f, static_cast<float>(lead) / static_cast<float>(goal))) : 0.0f;
            panel.progress_label = "LEAD " + std::to_string(lead) + "/" + std::to_string(goal);
        } else {
            panel.subtitle = "RACE OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "CHAMPION: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "FIGMENT HUNT WINNER: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "/" + std::to_string(goal) +
                               "PTS (" + std::to_string(r.items) + ") " + std::to_string(r.wins) + "W";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::KingOfTheMind) {
        const std::int64_t goal = read_sync_int(gst, "scoreGoal", 150);
        const std::int64_t rot_in = read_sync_int(gst, "kothRotateIn", 30);
        const bool contested = read_sync_bool(gst, "kothContested");
        const std::string holder = read_sync_str(gst, "kothHolder");
        panel.title = "KING OF THE MIND" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "HOLD THE GOLDEN BEACON ALONE (+10/s)  |  HITS SHOVE";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Active) {
            panel.accent = contested ? ModeHudAccent::Red : ModeHudAccent::Gold;
            const std::int64_t z_idx = read_sync_int(gst, "kothZoneIdx", 0);
            const std::int64_t z_cnt = std::max<std::int64_t>(1, read_sync_int(gst, "kothZoneCount", 5));
            panel.subtitle = "TIME: " + format_mmss(timer) + "  |  SPOT " +
                             std::to_string(z_idx + 1) + "/" + std::to_string(z_cnt) +
                             "  |  SHIFT: " + std::to_string(rot_in) + "s";
            const std::int64_t lead = rows.empty() ? 0 : rows.front().score;
            panel.progress_fraction = (goal > 0) ? std::max(0.0f, std::min(1.0f, static_cast<float>(lead) / static_cast<float>(goal))) : 0.0f;
            panel.progress_label = "KING " + std::to_string(lead) + "/" + std::to_string(goal);
            if (contested) {
                panel.role_banner = "NOBODY SCORES WHILE IT'S SHARED";
                panel.center_alert = "BEACON CONTESTED! HIT THEM TO SHOVE THEM OUT!";
            } else if (!holder.empty()) {
                panel.role_banner = "KING IN ZONE: " + holder + " (+10 PTS/s)";
            } else {
                panel.role_banner = "FOLLOW GOLDEN RADAR BEACON (+10/s)";
            }
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "MATCH OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "KING: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "KING OF THE MIND: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "/" + std::to_string(goal) +
                               "PTS " + std::to_string(r.wins) + "W";
            if (!contested && !holder.empty() && holder == r.name) line += " [KING]";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::MentalRace) {
        const std::int64_t total_cp = read_sync_int(gst, "raceCount", GameModeManager::kRaceCheckpointCount);
        const std::int64_t my_cp = read_sync_int(net.session().player_sync_table(me_idx), "checkpoint");
        panel.title = "MENTAL RACE" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        panel.accent = (rs == RoundState::Ended) ? ModeHudAccent::Gold : ModeHudAccent::Cyan;
        if (rs == RoundState::Waiting) {
            panel.subtitle = "5-CHECKPOINT CIRCUIT RACE";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Active) {
            panel.subtitle = "TIME: " + format_mmss(timer) + "  |  CP: " +
                             std::to_string(my_cp) + "/" + std::to_string(total_cp);
            if (total_cp > GameModeManager::kRaceCheckpointCount) {
                const std::int64_t laps = total_cp / GameModeManager::kRaceCheckpointCount;
                panel.subtitle += "  |  LAP " + std::to_string(std::min(laps, my_cp / GameModeManager::kRaceCheckpointCount + 1)) +
                                  "/" + std::to_string(laps);
            }
            panel.role_banner = "HIT NEXT CYAN BEACON (+25 | FINISH +100)";
            if (read_sync_bool(gst, "raceHold")) {
                panel.role_banner = "AT THE START LINE: WAIT FOR GO";
                panel.center_alert = "WAITING FOR EVERYONE TO LOAD IN";
            } else if (const std::string first = read_sync_str(gst, "raceFirst"); !first.empty()) {
                const std::int64_t place = read_sync_int(net.session().player_sync_table(me_idx), "racePlace");
                panel.accent = ModeHudAccent::Gold;
                panel.role_banner = place > 0 ? "YOU FINISHED IN PLACE " + std::to_string(place) + "!"
                                              : first + " FINISHED FIRST! KEEP GOING FOR A PLACE";
            }
            panel.progress_fraction = (total_cp > 0) ? std::max(0.0f, std::min(1.0f, static_cast<float>(my_cp) / static_cast<float>(total_cp))) : 0.0f;
            panel.progress_label = "CP " + std::to_string(my_cp) + "/" + std::to_string(total_cp);
        } else {
            panel.subtitle = "RACE OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "WINNER: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "RACE WINNER: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        std::sort(rows.begin(), rows.end(), [](const ScoreRow& a, const ScoreRow& b) {
            if (a.checkpoint != b.checkpoint) return a.checkpoint > b.checkpoint;
            if (a.score != b.score) return a.score > b.score;
            return a.idx < b.idx;
        });
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            std::string line = std::to_string(k + 1) + ". " + r.name + "  CP " +
                               std::to_string(r.checkpoint) + "/" + std::to_string(total_cp) +
                               "  " + std::to_string(r.score) + "PTS " + std::to_string(r.wins) + "W";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::BossRush) {
        const std::int64_t stage = read_sync_int(gst, "bossStage", 0);
        const std::int64_t total_stages = read_sync_int(gst, "bossStageTotal", GameModeManager::kBossRushStageCount);
        const std::string stage_name = read_sync_str(gst, "bossStageName");
        const std::string boss_name = read_sync_str(gst, "bossName");
        const std::string boss_lvl = read_sync_str(gst, "bossLevel");
        const std::string my_lvl = players[me_idx].level_code;
        panel.title = "BOSS RUSH" + (stage > 0 ? ("  STAGE " + std::to_string(stage) + "/" + std::to_string(total_stages)) : "");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Red;
            panel.subtitle = "BOSS AFTER BOSS, TOGETHER  |  ALL POWERS ON";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START BOSS RUSH";
        } else if (rs == RoundState::Active) {
            panel.accent = ModeHudAccent::Red;
            panel.subtitle = "TIME: " + format_mmss(timer) + "  |  BOSS: " +
                             (stage_name.empty() ? "ARENA" : stage_name);
            if (const std::int64_t lives = read_sync_int(gst, "bossLives", -1); lives > 0) {
                panel.subtitle += "  |  LIVES: " + std::to_string(lives);
            }
            if (!boss_name.empty() && !my_lvl.empty() && boss_lvl == my_lvl) {
                const std::int64_t bhp = std::max<std::int64_t>(0, std::min<std::int64_t>(100, read_sync_int(gst, "bossHpPct", 100)));
                const std::string btgt = read_sync_str(gst, "bossTarget");
                panel.role_banner = "BOSS: " + boss_name +
                                    (btgt.empty() ? "" : ("  |  TARGET: " + btgt));
                panel.progress_fraction = static_cast<float>(bhp) / 100.0f;
                panel.progress_label = boss_name + " " + std::to_string(bhp) + "%";
            } else {
                panel.role_banner = "STAGE " + std::to_string(stage) + "/" + std::to_string(total_stages) +
                                    ": " + (stage_name.empty() ? "DEFEAT BOSS" : stage_name);
                panel.progress_fraction = (total_stages > 0)
                                              ? std::max(0.0f, std::min(1.0f, static_cast<float>(std::max<std::int64_t>(0, stage - 1)) / static_cast<float>(total_stages)))
                                              : 0.0f;
                panel.progress_label = "CLEARED " + std::to_string(std::max<std::int64_t>(0, stage - 1)) + "/" + std::to_string(total_stages);
            }
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "GAUNTLET CLEARED!  |  RESET IN " + std::to_string(timer) + "s";
            panel.role_banner = "VICTORY: " + (winner.empty() ? "TEAM" : winner);
            panel.center_alert = "BOSS RUSH CLEARED! " + (winner.empty() ? "" : winner);
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            const auto& rpst = net.session().player_sync_table(r.idx);
            std::string line = r.name + " @ " + r.level + "  " + std::to_string(r.score) + "PTS";
            if (read_sync_bool(rpst, "isDowned")) line += " [DOWNED!]";
            if (r.idx == me_idx) {
                line += " *";
                panel.local_rank_index = static_cast<int>(k);
            }
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::PsychicCrown) {
        const std::int64_t goal = read_sync_int(gst, "scoreGoal", 150);
        const std::string holder = read_sync_str(gst, "crownHolder");
        const std::int64_t holder_idx = read_sync_int(gst, "crownHolderIdx", -1);
        const std::int64_t cd = read_sync_int(gst, "crownCooldown", 0);
        const std::string worth = std::to_string(read_sync_int(gst, "crownValue", 25));
        const bool i_hold = (holder_idx == static_cast<std::int64_t>(me_idx));
        panel.title = "PSYCHIC CROWN" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "HOLD THE GOLDEN CROWN (+5/s)  |  TOUCH OR KNOCK OUT TO TAKE IT";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Active) {
            panel.accent = i_hold ? ModeHudAccent::Gold
                                  : (holder_idx >= 0 ? ModeHudAccent::Cyan : ModeHudAccent::Gold);
            panel.subtitle = "TIME: " + format_mmss(timer) + "  |  HOLDER: " +
                             (holder.empty() ? "UNCLAIMED" : holder + "  |  WORTH " + worth);
            if (cd > 0 && holder_idx >= 0) {
                panel.subtitle += " (SHIELD " + std::to_string(cd) + "s)";
            }
            const std::int64_t lead = rows.empty() ? 0 : rows.front().score;
            panel.progress_fraction = (goal > 0) ? std::max(0.0f, std::min(1.0f, static_cast<float>(lead) / static_cast<float>(goal))) : 0.0f;
            panel.progress_label = "CROWN " + std::to_string(lead) + "/" + std::to_string(goal);
            if (i_hold) {
                panel.role_banner = "YOU HOLD THE CROWN! GET AWAY (+5 PTS/s)";
                panel.center_alert = (cd > 0)
                                         ? ("CROWN CLAIMED! STEAL SHIELD " + std::to_string(cd) + "s")
                                         : "YOU HOLD THE GOLDEN CROWN! KEEP RUNNING!";
            } else {
                std::string dist_tag;
                if (net.has_player_state(me_idx)) {
                    const PlayerState& my_ps = net.latest_player_state(me_idx);
                    Vec3 cpos{
                        static_cast<float>(read_sync_double(gst, "crownX")),
                        static_cast<float>(read_sync_double(gst, "crownY")),
                        static_cast<float>(read_sync_double(gst, "crownZ")),
                    };
                    if (holder_idx >= 0 && holder_idx < static_cast<std::int64_t>(kMaxPlayers) &&
                        net.has_player_state(static_cast<std::uint8_t>(holder_idx))) {
                        cpos = net.latest_player_state(static_cast<std::uint8_t>(holder_idx)).position;
                    }
                    const float cdx = cpos.x - my_ps.position.x;
                    const float cdy = cpos.y - my_ps.position.y;
                    const float cdz = cpos.z - my_ps.position.z;
                    const int dist_m = static_cast<int>(std::sqrt(cdx * cdx + cdy * cdy + cdz * cdz) / 100.0f + 0.5f);
                    dist_tag = " (" + std::to_string(dist_m) + "m)";
                }
                if (!holder.empty()) {
                    panel.role_banner = "TOUCH OR KNOCK OUT " + holder + dist_tag + " (+" + worth + ")!";
                } else {
                    panel.role_banner = "RACE TO THE GOLDEN CROWN" + dist_tag + "!";
                    panel.center_alert = "PSYCHIC CROWN UNCLAIMED! GRAB IT FIRST!";
                }
            }
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "MATCH OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "CROWN CHAMPION: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "PSYCHIC CROWN WINNER: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "/" + std::to_string(goal) +
                               "PTS " + std::to_string(r.wins) + "W";
            if (holder_idx == static_cast<std::int64_t>(r.idx)) line += " [CROWN]";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::FloorIsLava) {
        const std::int64_t wave = std::max<std::int64_t>(1, read_sync_int(gst, "lavaWave", 1));
        const bool lava_on = read_sync_bool(gst, "lavaActive");
        const std::int64_t phase_sec = read_sync_int(gst, "lavaPhaseSec", 0);
        const float lava_y = static_cast<float>(read_sync_double(gst, "lavaY", 55.0));
        int alive_cnt = 0;
        for (const auto& r : rows) {
            if (!read_sync_bool(net.session().player_sync_table(r.idx), "isCaught")) ++alive_cnt;
        }
        panel.title = "FLOOR IS LAVA" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Red;
            panel.subtitle = "CLIMB HIGH BEFORE LAVA ERUPTS (+30/WAVE)";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Active) {
            const bool have_y = net.has_player_state(me_idx);
            const float my_y = have_y ? net.latest_player_state(me_idx).position.y : lava_y;
            const float alt_m = (my_y - lava_y) / 100.0f;
            const bool below_lava = (have_y && !me_caught && alt_m < 0.0f);
            panel.accent = (lava_on || below_lava) ? ModeHudAccent::Red : (me_caught ? ModeHudAccent::Gold : ModeHudAccent::Cyan);
            panel.subtitle = "WAVE " + std::to_string(wave) + "  |  " +
                             (lava_on ? ("LAVA ACTIVE: " + std::to_string(phase_sec) + "s!")
                                      : ("LAVA IN " + std::to_string(phase_sec) + "s")) +
                             "  |  ALIVE: " + std::to_string(alive_cnt);
            char abuf[96];
            if (read_sync_bool(gst, "raceHold")) {
                panel.role_banner = "EVERYONE STARTS AT THE LOWEST PLACE";
                panel.center_alert = "GET READY TO CLIMB";
                panel.progress_label = "WAIT FOR GO";
                return panel;
            }
            if (me_caught) {
                panel.role_banner = out_banner("OUT! FLY AROUND AS A FIGMENT, OR /spectate");
            } else if (!have_y) {
                panel.role_banner = "LOADING ARENA - GET READY TO CLIMB!";
            } else {
                std::snprintf(abuf, sizeof(abuf), "ALTITUDE: %+.1fm (%s)",
                              alt_m, below_lava ? "DANGER - CLIMB!" : "SAFE ABOVE LAVA");
                panel.role_banner = abuf;
            }
            if (lava_on && !me_caught) {
                panel.center_alert = below_lava
                                         ? "PSYCHIC LAVA ACTIVE! CLIMB HIGHER NOW!"
                                         : ("LAVA WAVE " + std::to_string(wave) + " ACTIVE! HOLD HIGH GROUND (" + std::to_string(phase_sec) + "s)");
            } else if (!lava_on && below_lava && phase_sec <= 3) {
                panel.center_alert = "LAVA ERUPTS IN " + std::to_string(phase_sec) + "s! GET OFF THE FLOOR!";
            }
            panel.progress_fraction = std::max(0.0f, std::min(1.0f, static_cast<float>(phase_sec) / (lava_on ? 5.0f : 6.0f)));
            panel.progress_label = lava_on ? ("LAVA " + std::to_string(phase_sec) + "s")
                                           : ("CLIMB " + std::to_string(phase_sec) + "s");
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "MATCH OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "WINNER: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "FLOOR IS LAVA WINNER: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            const bool r_out = read_sync_bool(net.session().player_sync_table(r.idx), "isCaught");
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "PTS " + std::to_string(r.wins) + "W";
            line += r_out ? " [OUT]" : " [ALIVE]";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::FreezeTag) {
        int unfrozen_cnt = 0;
        int frozen_cnt = 0;
        for (const auto& r : rows) {
            if (r.seeker) continue;
            if (read_sync_bool(net.session().player_sync_table(r.idx), "isCaught")) ++frozen_cnt;
            else ++unfrozen_cnt;
        }
        panel.title = "PSYCHIC FREEZE TAG" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Cyan;
            panel.subtitle = "TAGGERS FREEZE RUNNERS | TOUCH ALLIES TO THAW (+25)";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Active) {
            panel.accent = me_seeker ? ModeHudAccent::Red : (me_caught ? ModeHudAccent::Cyan : ModeHudAccent::Lime);
            panel.subtitle = "TIME " + format_mmss(timer) + "  |  FREE: " + std::to_string(unfrozen_cnt) +
                             "  |  FROZEN: " + std::to_string(frozen_cnt);
            panel.progress_fraction = std::clamp(static_cast<float>(timer) / 150.0f, 0.0f, 1.0f);
            panel.progress_label = "TIME " + format_mmss(timer);
            const std::int64_t head_start = read_sync_int(gst, "headStart");
            if (head_start > 0) {
                panel.role_banner = me_seeker ? "YOU ARE A TAGGER! THE RUNNERS GET A HEAD START"
                                              : "RUN! THE TAGGERS ARE LOOSE SOON";
                panel.center_alert = (me_seeker ? "YOU CAN CHASE IN " : "RUN! TAGGERS IN ") + std::to_string(head_start) + "s";
            } else if (me_seeker) {
                panel.role_banner = "YOU ARE A TAGGER! FREEZE ALL RUNNERS (+25)!";
            } else if (me_caught) {
                panel.role_banner = "YOU ARE FROZEN IN STASIS! WAIT FOR AN ALLY TO THAW YOU!";
                panel.center_alert = "FROZEN! CALL FOR A TEAMMATE TO TOUCH & THAW YOU!";
            } else {
                panel.role_banner = (frozen_cnt > 0)
                                        ? ("RUNNER: THAW " + std::to_string(frozen_cnt) + " FROZEN ALLY ON CYAN RADAR (+25)!")
                                        : "RUNNER: EVADE TAGGERS UNTIL TIME EXPIRES!";
            }
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "MATCH OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "WINNER: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "FREEZE TAG WINNER: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            const bool r_frozen = read_sync_bool(net.session().player_sync_table(r.idx), "isCaught");
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "PTS " + std::to_string(r.wins) + "W";
            if (r.seeker) line += " [TAGGER]";
            else if (r_frozen) line += " [FROZEN]";
            else line += " [FREE]";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::HotPotato) {
        const std::int64_t fuse = read_sync_int(gst, "potatoFuse", 0);
        const std::int64_t wave = std::max<std::int64_t>(1, read_sync_int(gst, "potatoWave", 1));
        const std::int64_t shield = read_sync_int(gst, "potatoShield", 0);
        const std::string holder = read_sync_str(gst, "potatoHolder");
        int alive_cnt = 0;
        for (const auto& r : rows) {
            if (!read_sync_bool(net.session().player_sync_table(r.idx), "isCaught")) ++alive_cnt;
        }
        panel.title = "PSYCHIC HOT POTATO" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Red;
            panel.subtitle = "PASS THE PSYCHIC BOMB BEFORE IT DETONATES!";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Active) {
            panel.accent = me_seeker ? ModeHudAccent::Red : (me_caught ? ModeHudAccent::Gold : ModeHudAccent::Cyan);
            panel.subtitle = "WAVE " + std::to_string(wave) + "  |  FUSE: " + std::to_string(fuse) +
                             "s  |  ALIVE: " + std::to_string(alive_cnt);
            panel.progress_fraction = std::max(0.0f, std::min(1.0f, static_cast<float>(fuse) / 15.0f));
            panel.progress_label = "FUSE " + std::to_string(fuse) + "s";
            if (me_caught) {
                panel.role_banner = out_banner("DETONATED! FLY AROUND AS A FIGMENT, OR /spectate");
            } else if (me_seeker) {
                panel.role_banner = (shield > 0)
                                        ? ("YOU GOT THE BOMB! PASS READY IN " + std::to_string(shield) + "s!")
                                        : "YOU HOLD THE PSYCHIC BOMB! TOUCH SOMEONE TO PASS (+20)!";
                panel.center_alert = "PSYCHIC BOMB: " + std::to_string(fuse) + "s! PASS IT NOW!";
            } else {
                panel.role_banner = "AVOID " + (holder.empty() ? std::string("BOMB HOLDER") : holder) +
                                    " (FUSE: " + std::to_string(fuse) + "s)!";
            }
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "MATCH OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "WINNER: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "HOT POTATO WINNER: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            const bool r_out = read_sync_bool(net.session().player_sync_table(r.idx), "isCaught");
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "PTS " + std::to_string(r.wins) + "W";
            if (r.seeker) line += " [BOMB]";
            else if (r_out) line += " [OUT]";
            else line += " [ALIVE]";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::FreeRoam) {
        panel.title = "FREE-ROAM HANGOUT";
        panel.accent = ModeHudAccent::Cyan;
        panel.subtitle = "ALL 8 PSI POWERS, ITEMS & 48 MAPS UNLOCKED";
        panel.role_banner = "CHILL SANDBOX: [B] EMOTE  |  /townportal  |  /photo  |  /loadout";
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            std::string line = std::to_string(k + 1) + ". " + r.name + "  (" +
                               WorldRegistry::friendly_name(players[r.idx].level_code) + ")";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::CaptureBrain || mode == GameMode::ScavengerHunt) {
        const auto& mine = net.session().player_sync_table(me_idx);
        const std::int64_t goal = read_sync_int(gst, "scoreGoal");
        const std::string start_hint = net.role() == NetworkRole::Host ? kStartRoundHint : "WAIT FOR HOST TO START";
        const char* name = mode == GameMode::CaptureBrain ? "CAPTURE THE BRAIN" : "SCAVENGER HUNT";
        const auto found = [&](std::uint8_t player, int map) {
            const std::int64_t mask = read_sync_int(net.session().player_sync_table(player), "huntMask");
            int n = 0;
            for (int i = 0; i < GameModeManager::kHuntItemsPerMap; ++i) n += (mask >> (map * GameModeManager::kHuntItemsPerMap + i)) & 1;
            return n;
        };
        panel.title = name + (round_num > 0 ? ("  R" + std::to_string(round_num)) : std::string());
        panel.accent = ModeHudAccent::Gold;
        if (rs == RoundState::Waiting) {
            panel.subtitle = mode == GameMode::CaptureBrain ? "STEAL THEIR BRAIN AND BRING IT TO YOUR JAR"
                                                           : "FIND EVERY ITEM AROUND CAMP FIRST";
            panel.role_banner = start_hint;
        } else if (rs == RoundState::Active) {
            panel.subtitle = "TIME: " + format_mmss(timer);
            if (mode == GameMode::ScavengerHunt) {
                const std::int64_t have = read_sync_int(mine, "score");
                panel.progress_fraction = goal > 0 ? std::clamp(static_cast<float>(have) / static_cast<float>(goal), 0.0f, 1.0f) : 0.0f;
                panel.progress_label = "ITEMS " + std::to_string(have) + "/" + std::to_string(goal);
                panel.subtitle += "  |  " + panel.progress_label;
                const int here = GameModeManager::hunt_map_of(players[me_idx].level_code);
                std::string left;
                for (int map = 0; map < GameModeManager::kHuntMapCount; ++map) {
                    if (map == here || found(me_idx, map) >= GameModeManager::kHuntItemsPerMap) continue;
                    left += (left.empty() ? "" : ", ") + std::string(GameModeManager::hunt_map_list()[static_cast<std::size_t>(map)].name);
                }
                const int here_left = here < 0 ? 0 : GameModeManager::kHuntItemsPerMap - found(me_idx, here);
                if (read_sync_bool(gst, "raceHold")) panel.center_alert = "WAITING FOR EVERYONE TO LOAD IN";
                panel.role_banner = here_left > 0 ? std::to_string(here_left) + (here_left == 1 ? " ITEM" : " ITEMS") + " LEFT ON THIS MAP"
                                                  : "NEXT: " + (left.empty() ? std::string("DONE") : left);
            } else {
                const int team = GameModeManager::team_of(net, me_idx);
                const std::int64_t own = read_sync_int(gst, "brain" + std::to_string(team) + "Carrier", -1);
                const std::int64_t theirs = read_sync_int(gst, "brain" + std::to_string(3 - team) + "Carrier", -1);
                panel.accent = team == 1 ? ModeHudAccent::Red : ModeHudAccent::Cyan;
                if (read_sync_bool(gst, "overtime")) panel.subtitle += "  |  TIE: NEXT BRAIN WINS";
                if (theirs == static_cast<std::int64_t>(me_idx)) {
                    panel.role_banner = "YOU HAVE THEIR BRAIN! RUN TO YOUR JAR";
                    panel.center_alert = panel.role_banner;
                } else if (own >= 0 && own < static_cast<std::int64_t>(kMaxPlayers)) {
                    panel.role_banner = "STOP " + players[static_cast<std::size_t>(own)].display_name + "! THEY HAVE YOUR BRAIN";
                } else if (theirs >= 0 && theirs < static_cast<std::int64_t>(kMaxPlayers)) {
                    panel.role_banner = "PROTECT " + players[static_cast<std::size_t>(theirs)].display_name + ". THEY HAVE THEIR BRAIN";
                } else {
                    panel.role_banner = "TAKE THEIR BRAIN, OR GUARD YOURS";
                }
            }
        } else {
            const std::string who = winner.empty() ? "DONE" : winner;
            panel.subtitle = "ROUND OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "WINNER: " + who;
            if (mode == GameMode::ScavengerHunt) panel.role_banner += "  |  TIME: " + format_mmss(read_sync_int(gst, "huntTime"));
            panel.center_alert = std::string(name) + " WINNER: " + who;
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            std::string line = std::to_string(k + 1) + ". " + r.name + "  ";
            if (mode == GameMode::ScavengerHunt) line += std::to_string(r.score) + "/" + std::to_string(goal);
            else line += std::to_string(r.score) + (r.score == 1 ? " BRAIN" : " BRAINS");
            line += "  " + std::to_string(r.wins) + "W";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::BattleRoyale) {
        const std::int64_t alive = read_sync_int(gst, "brAliveCount", static_cast<std::int64_t>(rows.size()));
        const std::int64_t hits = read_sync_int(gst, "brHits");   // 0 plays with health
        const bool teams = GameModeManager::teams_on(net);
        const double zrad = read_sync_double(gst, "brZoneRadius", 2800.0);
        const double zx = read_sync_double(gst, "brZoneX", 0.0);
        const double zz = read_sync_double(gst, "brZoneZ", 0.0);
        panel.title = "PSYCHIC BATTLE ROYALE" + (round_num > 0 ? ("  R" + std::to_string(round_num)) : "");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "SKY-DROP INTO THE MAP & OUTLAST THE SHRINKING STORM";
            panel.role_banner = (net.role() == NetworkRole::Host)
                                    ? kStartRoundHint
                                    : "WAIT FOR HOST TO LAUNCH SKY-DROP";
        } else if (rs == RoundState::Hiding) {
            panel.accent = ModeHudAccent::Cyan;
            panel.subtitle = "SKY DROP: " + std::to_string(timer) + "s  |  " + std::to_string(alive) + " DROPPING";
            panel.role_banner = "STEER WITH [WASD] TOWARD GOLDEN SAFE ZONE - PVP ON LANDING!";
            panel.center_alert = "SKY DROP! GLIDE INTO THE MAP (" + std::to_string(timer) + "s)";
            panel.progress_fraction = std::clamp(static_cast<float>(timer) / 12.0f, 0.0f, 1.0f);
            panel.progress_label = "DROP " + std::to_string(timer) + "s";
        } else if (rs == RoundState::Active) {
            bool outside_storm = false;
            int dist_m = 0;
            if (net.has_player_state(me_idx)) {
                const auto& ps = net.latest_player_state(me_idx);
                const double dx = ps.position.x - zx;
                const double dz = ps.position.z - zz;
                const double dist = std::sqrt(dx * dx + dz * dz);
                dist_m = static_cast<int>(dist / 100.0);
                outside_storm = (dist > zrad);
            }
            const int rad_m = std::max(1, static_cast<int>(zrad / 100.0));
            panel.accent = me_caught ? ModeHudAccent::Red : (outside_storm ? ModeHudAccent::Red : ModeHudAccent::Gold);
            std::string standing = "ALIVE: " + std::to_string(alive);
            if (teams) {
                std::array<int, 3> left{};
                for (const auto& r : rows) {
                    if (!read_sync_bool(net.session().player_sync_table(r.idx), "isCaught")) ++left[static_cast<std::size_t>(GameModeManager::team_of(net, r.idx))];
                }
                standing = "ALIVE: RED " + std::to_string(left[1]) + ", BLUE " + std::to_string(left[2]);
            }
            panel.subtitle = standing + "  |  ZONE: " + std::to_string(rad_m) +
                             "m  |  TIME " + format_mmss(timer);
            const double zstart = read_sync_double(gst, "brZoneStart", 2800.0);
            const double zend = read_sync_double(gst, "brZoneEnd", 260.0);
            panel.progress_fraction = std::clamp(static_cast<float>((zrad - zend) / std::max(1.0, zstart - zend)), 0.0f, 1.0f);
            panel.progress_label = "SAFE ZONE " + std::to_string(rad_m) + "m";
            if (me_caught) {
                panel.role_banner = out_banner("OUT! FLY AROUND AS A FIGMENT, OR /spectate");
            } else if (outside_storm) {
                panel.role_banner = "OUTSIDE STORM (" + std::to_string(dist_m) + "m)! RUN TO GOLDEN BEACON!";
                panel.center_alert = "WARNING: PSYCHIC STORM! GET INSIDE THE SAFE ZONE!";
            } else if (hits > 0) {
                const std::int64_t left = read_sync_int(net.session().player_sync_table(me_idx), "hitsLeft", hits);
                panel.role_banner = std::to_string(left) + (left == 1 ? " HIT LEFT. DON'T GET HIT!" : " HITS LEFT") + "  [LMB/RMB] BATTLE RIVALS!";
            } else {
                panel.role_banner = "IN SAFE ZONE (" + std::to_string(dist_m) + "m) - [LMB/RMB] BATTLE RIVALS!";
            }
        } else {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "MATCH OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.role_banner = "VICTORY ROYALE: " + (winner.empty() ? "DONE" : winner);
            panel.center_alert = "VICTORY ROYALE: " + (winner.empty() ? "DONE" : winner) +
                                 " (" + std::to_string(timer) + "s)";
        }
        const std::size_t limit = std::min<std::size_t>(rows.size(), 5);
        for (std::size_t k = 0; k < limit; ++k) {
            const auto& r = rows[k];
            const bool r_out = read_sync_bool(net.session().player_sync_table(r.idx), "isCaught");
            std::string line = std::to_string(k + 1) + ". " + r.name + "  " +
                               std::to_string(r.score) + "PTS " + std::to_string(r.wins) + "W";
            line += r_out ? " [OUT]"
                  : hits > 0 && rs == RoundState::Active
                      ? " [" + std::to_string(read_sync_int(net.session().player_sync_table(r.idx), "hitsLeft", hits)) + " LEFT]"
                      : " [ALIVE]";
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
            panel.scoreboard_lines.push_back(line);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    if (mode == GameMode::Custom) {
        // Everything comes from the host, so players without the mod see the same as those with it.
        std::string name = gm.mode_label(net);
        for (char& c : name) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        panel.title = name + (round_num > 0 ? "  R" + std::to_string(round_num) : "");
        const std::string text = read_sync_str(gst, "modeText");
        const std::string mine = read_sync_str(net.session().player_sync_table(me_idx), "modeText");
        if (rs == RoundState::Waiting) {
            panel.accent = ModeHudAccent::Cyan;
            panel.subtitle = "WAITING TO START";
            panel.role_banner = (net.role() == NetworkRole::Host) ? kStartRoundHint : "WAIT FOR HOST TO START";
        } else if (rs == RoundState::Ended) {
            panel.accent = ModeHudAccent::Gold;
            panel.subtitle = "ROUND OVER  |  NEXT IN " + std::to_string(timer) + "s";
            panel.center_alert = winner.empty() ? "ROUND OVER" : winner + " WINS!";
        } else {
            panel.accent = me_caught ? ModeHudAccent::Gold : (me_seeker ? ModeHudAccent::Red : ModeHudAccent::Cyan);
            if (timer > 0) panel.subtitle = "TIME " + format_mmss(timer);
            if (!text.empty()) panel.subtitle += (panel.subtitle.empty() ? "" : "  |  ") + text;
            panel.role_banner = !mine.empty() ? mine
                              : me_caught ? "YOU'RE OUT! /spectate TO WATCH"
                              : me_seeker ? "YOU'RE IT!" : "";
        }
        for (std::size_t k = 0; k < std::min<std::size_t>(rows.size(), 5); ++k) {
            const auto& r = rows[k];
            const bool out = read_sync_bool(net.session().player_sync_table(r.idx), "isCaught");
            panel.scoreboard_lines.push_back(std::to_string(k + 1) + ". " + r.name + "  " + std::to_string(r.score) + "PTS " +
                                             std::to_string(r.wins) + "W" + (out ? " [OUT]" : (r.seeker ? " [IT]" : "")));
            if (r.idx == me_idx) panel.local_rank_index = static_cast<int>(k);
        }
        populate_teammate_radar(panel, net, gm);
        return panel;
    }

    return panel;
}

inline ModeHudPanel build_mode_hud_panel(const CoopNetworkManager& net, const GameModeManager& gm) {
    ModeHudPanel panel = build_mode_hud_base(net, gm);
    const GameMode mode = gm.current_mode(net);
    if (!panel.visible || !net.is_connected() || mode == GameMode::Coop || mode == GameMode::FreeRoam) return panel;
    const auto& gst = net.session().global_sync_table();
    const std::int64_t match = read_sync_int(gst, "matchWins");
    if (match > 0) panel.title += "  FIRST TO " + std::to_string(match);
    if (gm.round_state(net) != RoundState::Ended) return panel;
    if (read_sync_bool(gst, "hostStarts")) {
        if (const auto at = panel.subtitle.find("NEXT "); at != std::string::npos) panel.subtitle.replace(at, std::string::npos, "THE HOST STARTS THE NEXT");
    }
    std::istringstream highlights(read_sync_str(gst, "roundHighlights"));
    for (std::string line; std::getline(highlights, line, '|');) {
        const auto start = line.find_first_not_of(' ');
        if (start != std::string::npos) panel.scoreboard_lines.push_back(line.substr(start));
    }
    const auto choices = GameModeManager::chaos_choices(net);
    for (std::size_t i = 1; i <= choices.size(); ++i) {   // normal rules, choice 0, last
        const auto& choice = choices[i % choices.size()];
        panel.scoreboard_lines.push_back("/pick " + std::to_string(i % choices.size()) + "  " + choice.name +
                                         (choice.votes ? "  (" + std::to_string(choice.votes) + ")" : ""));
    }
    const std::uint8_t me = net.local_global_index();
    if (won_round(net, me)) {
        panel.role_banner = "YOU WON! TAKE A BOW";
    } else if (is_ghost(net, mode, RoundState::Ended, me)) {
        panel.role_banner = "BACK IN " + std::to_string(read_sync_int(gst, "timer") - read_sync_int(gst, "ghostsBack"));
    }
    const std::string champion = read_sync_str(gst, "matchChampion");
    if (!champion.empty() && !read_sync_bool(gst, "readyCheckActive") && !read_sync_bool(gst, "voteActive")) {
        panel.center_alert = champion + " WINS THE MATCH!";
    }
    return panel;
}

inline std::vector<std::string> build_coop_roster_lines(const CoopNetworkManager& net, const GameModeManager& gm) {
    std::vector<std::string> lines;
    const auto& players = net.session().network_players();
    int connected_cnt = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (players[i].connected) ++connected_cnt;
    }
    const bool locked = read_sync_bool(net.session().global_sync_table(), "lobby_locked") || net.lobby_locked();
    lines.push_back("PLAYERS & SCORES (" + std::to_string(connected_cnt) + "/16)" +
                    (locked ? " [LOBBY LOCKED]" : "") +
#ifdef __APPLE__
                    "  |  PRESS OPT+9 TO TOGGLE");
#else
                    "  |  PRESS F9 TO TOGGLE");
#endif
    const std::string chaos = read_sync_str(net.session().global_sync_table(), "chaosMutator");
    if (!chaos.empty()) lines.push_back("CHAOS: " + chaos);
    const GameMode mode = gm.current_mode(net);
    const std::uint8_t local_idx = net.local_global_index();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!players[i].connected) continue;
        const auto& p = players[i];
        const auto& pst = net.session().player_sync_table(i);
        const auto& cdef = CharacterRegistry::find_by_id(p.character);
        std::string row = "#" + std::to_string(i + 1) + " " + p.display_name +
                          " [" + cdef.short_name + "] @ " + WorldRegistry::short_label(p.level_code);
        if (i == local_idx) {
            row += " [YOU]";
        }
        const std::string merit_title = read_sync_str(pst, "meritTitle");
        if (!merit_title.empty()) {
            row += " <" + merit_title + ">";
        }
        if (mode == GameMode::Coop || mode == GameMode::FreeRoam) {
            if (mode == GameMode::Coop) {
                const std::int64_t items = read_sync_int(pst, "items");
                if (items > 0) row += " (" + std::to_string(items) + " ITEMS)";
            }
        } else {
            row += " | " + std::to_string(read_sync_int(pst, "score")) + "PTS " +
                   std::to_string(read_sync_int(pst, "wins")) + "W";
        }
        if (p.ping_ms > 0) {
            row += " | " + std::to_string(p.ping_ms) + "ms";
        }
        if (p.is_server_host) row += " [HOST]";
        else if (p.is_area_host) row += " [AREA]";
        if (read_sync_bool(pst, "ready")) row += " [RDY]";
        if (mode == GameMode::HideAndSeek && read_sync_bool(pst, "isSeeker")) row += " [SEEKER]";
        if (mode == GameMode::MentalRace) {
            const std::int64_t cp = read_sync_int(pst, "checkpoint");
            const std::int64_t total_cp = read_sync_int(net.session().global_sync_table(), "raceCount",
                                                        GameModeManager::kRaceCheckpointCount);
            row += " [CP " + std::to_string(cp) + "/" + std::to_string(total_cp) + "]";
        } else if (mode == GameMode::KingOfTheMind) {
            const std::string holder = read_sync_str(net.session().global_sync_table(), "kothHolder");
            if (!holder.empty() && holder == p.display_name) row += " [KING]";
        } else if (mode == GameMode::PsychicCrown) {
            const std::int64_t hidx = read_sync_int(net.session().global_sync_table(), "crownHolderIdx", -1);
            if (hidx == static_cast<std::int64_t>(i)) row += " [CROWN]";
        } else if (mode == GameMode::FloorIsLava) {
            row += read_sync_bool(pst, "isCaught") ? " [OUT]" : " [ALIVE]";
        } else if (mode == GameMode::FreezeTag) {
            if (read_sync_bool(pst, "isSeeker")) row += " [TAGGER]";
            else row += read_sync_bool(pst, "isCaught") ? " [FROZEN]" : " [FREE]";
        } else if (mode == GameMode::HotPotato) {
            if (read_sync_bool(pst, "isSeeker")) row += " [BOMB]";
            else row += read_sync_bool(pst, "isCaught") ? " [OUT]" : " [ALIVE]";
        } else if (mode == GameMode::BattleRoyale) {
            row += read_sync_bool(pst, "isCaught") ? " [OUT]" : " [ALIVE]";
        } else if (mode == GameMode::Coop || mode == GameMode::BossRush) {
            if (read_sync_bool(pst, "isDowned")) row += " [DOWNED!]";
        }
        lines.push_back(row);
    }
#ifdef __APPLE__
    if (net.role() == NetworkRole::Host) {
        lines.push_back("OPT+2=MENU OPT+3=CHAT OPT+4=EMOTE OPT+5=PING OPT+6=CHAR OPT+7=TP OPT+8=SUMMON OPT+0=ROUND OPT+-=MODE OPT+DEL=LEAVE");
    } else {
        lines.push_back("OPT+2=MENU OPT+3=CHAT OPT+4=EMOTE OPT+5=PING OPT+6=CHAR OPT+7=TP TAB/OPT+9=ROSTER OPT+DEL=LEAVE MP");
    }
#else
    if (net.role() == NetworkRole::Host) {
        lines.push_back("F2=MENU F3=CHAT F4=EMOTE F5=PING F6=CHAR F7=TP F8=SUMMON F9=ROSTER F10=ROUND F11=MODE F12=LEAVE");
    } else {
        lines.push_back("F2=MENU F3=CHAT F4=EMOTE F5=PING F6=CHAR F7=TP F9=ROSTER F12=LEAVE MP");
    }
#endif
    return lines;
}

struct CoopHotkeyState {
    bool prev_f4 = false;
    bool prev_f5 = false;
    bool prev_f6 = false;
    bool prev_f7 = false;
    bool prev_f8 = false;
    bool prev_f9 = false;
    bool prev_f10 = false;
    bool prev_f11 = false;
    bool prev_f12 = false;
    bool roster_pinned = false;
    float leave_confirm_sec = 0.0f;

    // Returns true if the roster overlay should currently be displayed (TAB held or F9 toggled)
    bool process(bool f6_down, bool f7_down, bool f8_down, bool f9_down, bool tab_down,
                 CoopNetworkManager& net, EngineAdapter& adapter,
                 bool f10_down = false, GameModeManager* gm = nullptr,
                 bool f12_down = false, float dt_seconds = 0.016f,
                 bool f4_down = false, bool f5_down = false, bool f11_down = false) {
        if (net.role() == NetworkRole::Disconnected) {
            roster_pinned = false;
            leave_confirm_sec = 0.0f;
            return false;
        }
        if (leave_confirm_sec > 0.0f) {
            leave_confirm_sec = std::max(0.0f, leave_confirm_sec - std::max(0.0f, dt_seconds));
        }
        if (f4_down && !prev_f4) {
            net.send_quick_emote(adapter);
            GameModeManager::award_merit(net, net.local_global_index(), MeritId::PsychicMedic, &adapter);
        }
        if (f5_down && !prev_f5) {
            net.send_ping(adapter);
        }
        if (f6_down && !prev_f6) {
            net.cycle_local_character(adapter);
        }
        if (f7_down && !prev_f7) {
            net.teleport_to_teammate(adapter);
        }
        if (f8_down && !prev_f8) {
            net.summon_all_to_local_level(adapter);
        }
        if (f9_down && !prev_f9) {
            roster_pinned = !roster_pinned;
        }
        if (f10_down && !prev_f10 && gm && net.role() == NetworkRole::Host) {
            gm->start_active_mode_round(net, &adapter);
        }
        if (f11_down && !prev_f11 && gm && net.role() == NetworkRole::Host) {
            gm->cycle_mode(net, &adapter);
        }
        if (f12_down && !prev_f12 && net.role() != NetworkRole::Disconnected) {
            if (net.role() == NetworkRole::Disconnected) {
            roster_pinned = false;
            leave_confirm_sec = 0.0f;
            return false;
        }
        if (leave_confirm_sec > 0.0f) {
                leave_confirm_sec = 0.0f;
                if (gm) gm->reset_session();
                net.leave_multiplayer(adapter);
            } else {
                leave_confirm_sec = 5.0f;
                adapter.play_sound_cue("MenuPopup");
#ifdef __APPLE__
                adapter.show_hud_message("[multiplayer] Press OPT+DEL (or F12) again within 5s to Leave Multiplayer -> Main Menu");
#else
                adapter.show_hud_message("[multiplayer] Press F12 again within 5s to Leave Multiplayer -> Main Menu");
#endif
            }
        }
        prev_f4 = f4_down;
        prev_f5 = f5_down;
        prev_f6 = f6_down;
        prev_f7 = f7_down;
        prev_f8 = f8_down;
        prev_f9 = f9_down;
        prev_f10 = f10_down;
        prev_f11 = f11_down;
        prev_f12 = f12_down;
        return roster_pinned || tab_down;
    }
};

inline std::vector<std::string> split_pipe_delimited(const std::string& csv) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start < csv.size()) {
        const std::size_t bar = csv.find('|', start);
        const std::string item = (bar == std::string::npos) ? csv.substr(start) : csv.substr(start, bar - start);
        if (!item.empty()) {
            out.push_back(item);
        }
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return out;
}

// Parses newline-delimited world event records produced by Lua:
//   "<kind>|<scope>|<key>|<value>|<is_num>"
// where kind is "S" (SavedVar), "GA" (GoalActivate), "GD" (GoalDeactivate), or "SM" (EntityMessage).
inline std::vector<WorldEvent> parse_world_events_wire(const std::string& wire) {
    std::vector<WorldEvent> out;
    std::size_t pos = 0;
    while (pos < wire.size()) {
        const std::size_t nl = wire.find('\n', pos);
        const std::string line = (nl == std::string::npos) ? wire.substr(pos) : wire.substr(pos, nl - pos);
        if (!line.empty()) {
            std::vector<std::string> parts;
            std::size_t s = 0;
            for (int field = 0; field < 4; ++field) {
                const std::size_t bar = line.find('|', s);
                if (bar == std::string::npos) break;
                parts.push_back(line.substr(s, bar - s));
                s = bar + 1;
            }
            if (parts.size() == 4) {
                parts.push_back(line.substr(s));
                WorldEvent ev{};
                if (parts[0] == "S") ev.kind = WorldEventKind::SavedVar;
                else if (parts[0] == "GA") ev.kind = WorldEventKind::GoalActivate;
                else if (parts[0] == "GD") ev.kind = WorldEventKind::GoalDeactivate;
                else if (parts[0] == "SM") ev.kind = WorldEventKind::EntityMessage;
                else if (parts[0] == "KILL") ev.kind = WorldEventKind::EntityDestroy;
                else if (parts[0] == "INV") ev.kind = WorldEventKind::InventoryItem;
                else if (parts[0] == "ED") ev.kind = WorldEventKind::EnemyDamage;
                else if (parts[0] == "TH") ev.kind = WorldEventKind::TeamHeal;
                else if (parts[0] == "REV") ev.kind = WorldEventKind::ReviveAction;
                else {
                    if (nl == std::string::npos) break;
                    pos = nl + 1;
                    continue;
                }
                ev.scope = parts[1];
                ev.key = parts[2];
                ev.value = parts[3];
                ev.is_number = (parts[4] == "1");
                if (!ev.key.empty()) {
                    out.push_back(std::move(ev));
                }
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

inline std::string format_apply_world_event_lua(const WorldEvent& ev) {
    const char* kind_code = "S";
    if (ev.kind == WorldEventKind::GoalActivate) kind_code = "GA";
    else if (ev.kind == WorldEventKind::GoalDeactivate) kind_code = "GD";
    else if (ev.kind == WorldEventKind::EntityMessage) kind_code = "SM";
    else if (ev.kind == WorldEventKind::EntityDestroy) kind_code = "KILL";
    else if (ev.kind == WorldEventKind::InventoryItem) kind_code = "INV";
    else if (ev.kind == WorldEventKind::EnemyDamage) kind_code = "ED";
    else if (ev.kind == WorldEventKind::TeamHeal) kind_code = "TH";
    else if (ev.kind == WorldEventKind::ReviveAction) kind_code = "REV";
    return std::string("__psycoop_apply_world_event('") + kind_code + "', '" +
           escape_lua_single_quoted_str(ev.scope, 32) + "', '" +
           escape_lua_single_quoted_str(ev.key, 96) + "', '" +
           escape_lua_single_quoted_str(ev.value, 128) + "', " +
           (ev.is_number ? "1" : "0") + ")";
}

// For a saved value, before the level loads
inline std::string format_stage_story_lua(const WorldEvent& ev) {
    return "__psycoop_stage_story('" + escape_lua_single_quoted_str(ev.scope, 32) + "', '" +
           escape_lua_single_quoted_str(ev.key, 96) + "', '" + escape_lua_single_quoted_str(ev.value, 128) + "', " +
           (ev.is_number ? "1" : "0") + ")";
}

// Parses newline-delimited NPC/enemy state lines produced by __psycoop_poll_npcs():
//   "<entity_name>|<x>|<y>|<z>|<ry>|<anim>"
inline std::vector<NpcSyncEntry> parse_npc_states_wire(const std::string& wire) {
    std::vector<NpcSyncEntry> out;
    std::size_t pos = 0;
    while (pos < wire.size() && out.size() < 24) {
        const std::size_t nl = wire.find('\n', pos);
        const std::string line = (nl == std::string::npos) ? wire.substr(pos) : wire.substr(pos, nl - pos);
        if (!line.empty()) {
            std::vector<std::string> parts;
            std::size_t s = 0;
            for (int field = 0; field < 5; ++field) {
                const std::size_t bar = line.find('|', s);
                if (bar == std::string::npos) break;
                parts.push_back(line.substr(s, bar - s));
                s = bar + 1;
            }
            if (parts.size() == 5) {
                parts.push_back(line.substr(s));
                if (!parts[0].empty() && parts[0].size() <= 80) {
                    NpcSyncEntry e{};
                    e.entity_name = parts[0];
                    e.position.x = std::strtof(parts[1].c_str(), nullptr);
                    e.position.y = std::strtof(parts[2].c_str(), nullptr);
                    e.position.z = std::strtof(parts[3].c_str(), nullptr);
                    e.yaw = std::strtof(parts[4].c_str(), nullptr);
                    e.anim_name = parts[5].substr(0, 120);
                    out.push_back(std::move(e));
                }
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

inline std::string format_apply_npc_state_lua(const NpcSyncEntry& e) {
    const std::string esc_name = escape_lua_single_quoted_str(e.entity_name, 80);
    const std::string esc_anim = escape_lua_single_quoted_str(e.anim_name, 120);
    char num_buf[128];
    std::snprintf(num_buf, sizeof(num_buf), "%.2f, %.2f, %.2f, %.2f",
                  sanitize_net_float(e.position.x),
                  sanitize_net_float(e.position.y),
                  sanitize_net_float(e.position.z),
                  sanitize_net_float(e.yaw));
    std::string out;
    out.reserve(esc_name.size() + esc_anim.size() + 96);
    out += "__psycoop_apply_npc_state('";
    out += esc_name;
    out += "', ";
    out += num_buf;
    out += ", '";
    out += esc_anim;
    out += "')";
    return out;
}

struct GameModeFxState {
    bool initialized = false;
    bool controls_paused = false;
    bool censor_morph_active = false;
    bool objective_beacon_active = false;
    int active_beacon_slot = 0;
    GameMode last_mode = GameMode::Coop;
    RoundState last_round_state = RoundState::Waiting;
    std::int64_t last_round_number = 0;
    std::int64_t last_timer = -1;
    std::int64_t last_local_score = 0;
    std::int64_t last_local_tags = 0;
    std::int64_t last_local_wins = 0;
    std::int64_t last_local_checkpoint = 0;
    std::int64_t last_koth_zone = -1;
    std::int64_t last_crown_holder = -1;
    std::string last_goals;                // the objective markers that are up
    std::int64_t last_sight_id = -1;
    std::string hunt_level;                // the map this player is on, and since when
    std::chrono::steady_clock::time_point hunt_level_since{};
    bool last_local_seeker = false;
    bool last_hub_portal_enabled = true;
    bool hub_portal_synced = false;
    bool last_story_follow = false;
    bool last_unlock_all_items = false;
    bool unlock_all_items_synced = false;
    bool last_unlock_cu_doors = false;
    bool unlock_cu_doors_synced = false;
    bool last_player_collision = false;
    bool player_collision_synced = false;
    bool last_friendly_fire = false;
    bool friendly_fire_synced = false;
    int last_enemy_damage_pct = 100;
    int last_enemy_health_pct = 100;
    int last_enemy_speed_pct = 100;
    bool enemy_difficulty_synced = false;
    int last_gravity_pct = 100;
    int last_player_speed_pct = 100;
    bool physics_modifiers_synced = false;
    int last_player_scale_pct = 100;
    bool player_scale_synced = false;
    bool last_one_hit_ko = false;
    bool one_hit_ko_synced = false;
    bool last_enemies_attack = true;
    bool enemies_attack_synced = false;
    bool last_attack_passive_animals = true;
    bool last_peaceful_aggressive_animals = false;
    bool wildlife_rules_synced = false;
    std::string last_shared_tweaks;
    bool shared_tweaks_synced = false;
    bool last_local_caught = false;
    int last_countdown_sec = -1;
    bool last_lava_active = false;
    std::int64_t last_lava_phase = -1;
    std::string last_lava_surface;
    std::string last_teammates = ",";
    std::string last_locked_map;
    std::int64_t last_potato_fuse = -1;
    std::string last_team_cp_sig;
    std::int64_t last_bosses_cleared = 0;
    bool last_is_area_host = false;
    bool area_host_synced = false;
    std::uint8_t last_local_slot = 0xFF;
    bool local_slot_synced = false;
    bool last_coop_revive = true;
    bool coop_revive_synced = false;
    bool last_shared_healing = true;
    bool shared_healing_synced = false;
    std::string last_synced_level;
    int resync_tick_counter = 0;
    std::string last_loadout_sig;
    bool sky_drop_active = false;
    std::int64_t br_last_storm_tick = -1;
    std::int64_t br_last_storm_total = 0;
    std::int64_t br_storm_round = -1;
    std::chrono::steady_clock::time_point br_last_storm_hit{};
    std::array<std::string, kMaxPlayers> last_world_portal_sig{};
    std::array<std::chrono::steady_clock::time_point, kMaxPlayers> out_since{};
    std::array<int, kMaxPlayers> ghost_sent{};   // 0 playing, 1 out, 2 out and hidden from this player
    int last_elim_rule = 0;
    int last_no_talk = 0;
    int last_push_only = 0;
    std::int64_t ended_round = -1;
    std::chrono::steady_clock::time_point ended_since{};
    std::int64_t cheered_round = -1;
    std::chrono::steady_clock::time_point cheer_since{};
    int cheer_step = 0;                          // 1 cheer next, 2 dance next
    Vec3 cheer_pos{};
};

// Death, ghosts and the winner's celebration. All of it follows from what the host already shares.
inline void tick_round_ghosts(CoopNetworkManager& net, EngineAdapter& adapter, GameModeFxState& fx,
                              GameMode mode, RoundState rs, std::int64_t round_num, bool resend) {
    const auto now = std::chrono::steady_clock::now();
    const std::uint8_t me = net.local_global_index();
    const auto& players = net.session().network_players();
    if (rs != RoundState::Ended) {
        fx.ended_round = -1;
    } else if (fx.ended_round != round_num) {
        fx.ended_round = round_num;
        fx.ended_since = now;
    }
    // A host that stopped counting shouldn't keep anyone out
    const bool overdue = rs == RoundState::Ended && now - fx.ended_since > std::chrono::seconds(12);

    // What running out of health does: 0 the game's own way, or a teammate's rescue, 1 out of the round,
    // 2 it can't happen, 3 back after a few seconds
    const bool rounds = mode != GameMode::Coop && mode != GameMode::FreeRoam && mode != GameMode::BossRush;
    const int rule = !rounds ? 0
                   : rs == RoundState::Ended ? 2
                   : mode == GameMode::BattleRoyale && rs == RoundState::Active ? 1 : 3;

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const bool coming_back = i != me && rule == 3 && players[i].connected && net.has_player_state(i) &&
                                 players[i].level_code == players[me].level_code && net.latest_player_state(i).health == 0;
        const bool out = (!overdue && is_ghost(net, mode, rs, i)) || coming_back;
        const bool late = read_sync_bool(net.session().player_sync_table(i), "joinedLate");
        int& sent = fx.ghost_sent[i];
        char lua[112];
        if (i == me) {
            if (!out && sent != 0) {
                sent = 0;
                net.stop_spectate(&adapter, true);
                adapter.execute_game_lua("if __psycoop_set_ghost then __psycoop_set_ghost(0) end");
            } else if (out && (sent == 0 || resend)) {
                const bool skip = late || (sent != 0 && now - fx.out_since[i] > kDyingTime);
                if (sent == 0) fx.out_since[i] = now;
                sent = 1;
                std::snprintf(lua, sizeof(lua), "if __psycoop_set_ghost then __psycoop_set_ghost(1, %d) end", skip ? 1 : 0);
                adapter.execute_game_lua(lua);
            }
            continue;
        }
        if (!out) {
            fx.out_since[i] = {};
        } else if (fx.out_since[i] == std::chrono::steady_clock::time_point{}) {
            fx.out_since[i] = late ? now - kDyingTime : now;
        }
        // A ghost over a hiding place would give it away
        const bool hide = mode == GameMode::HideAndSeek && rs == RoundState::Active &&
                          read_sync_bool(net.session().player_sync_table(me), "isSeeker");
        const int want = !out || now - fx.out_since[i] < kDyingTime ? 0 : hide ? 2 : 1;
        if (want == sent && !(resend && want != 0)) continue;
        sent = want;
        if (!players[i].connected) continue;
        std::snprintf(lua, sizeof(lua), "if __psycoop_set_puppet_ghost then __psycoop_set_puppet_ghost(%d, %d) end",
                      static_cast<int>(i), want);
        adapter.execute_game_lua(lua);
    }

    if (rule != fx.last_elim_rule || (resend && rule != 0)) {
        fx.last_elim_rule = rule;
        adapter.execute_game_lua("__psycoop_elim_rule = " + std::to_string(rule));
    }
    // Hits that only push: always in King of the Mind, and in Battle Royale when it counts hits
    const int push_only = rs == RoundState::Active && (mode == GameMode::KingOfTheMind ||
                                                       (mode == GameMode::BattleRoyale &&
                                                        read_sync_int(net.session().global_sync_table(), "brHits") > 0)) ? 1 : 0;
    if (push_only != fx.last_push_only || (resend && push_only != 0)) {
        fx.last_push_only = push_only;
        adapter.execute_game_lua("__psycoop_push_only = " + std::to_string(push_only));
    }
    // Conversations take over the camera and controls, so there are none in the built-in competitive modes
    const int no_talk = rounds && mode != GameMode::Custom ? 1 : 0;
    if (no_talk != fx.last_no_talk || (resend && no_talk != 0)) {
        fx.last_no_talk = no_talk;
        adapter.execute_game_lua("__psycoop_no_talk = " + std::to_string(no_talk));
    }

    // The winner cheers, then dances if they're still standing there
    if (rs != RoundState::Ended) {
        fx.cheer_step = 0;
    } else if (fx.cheered_round != round_num && won_round(net, me)) {
        fx.cheered_round = round_num;
        fx.cheer_since = now;
        fx.cheer_step = 1;
    }
    if (fx.cheer_step == 0 || adapter.is_in_cutscene()) return;
    const Vec3 pos = net.has_player_state(me) ? net.latest_player_state(me).position : Vec3{};
    if (fx.cheer_step == 1 && now - fx.cheer_since >= std::chrono::milliseconds(700)) {
        fx.cheer_step = 2;
        fx.cheer_pos = pos;
        net.send_wheel_emote(1, adapter);
    } else if (fx.cheer_step == 2 && now - fx.cheer_since >= std::chrono::milliseconds(3500)) {
        fx.cheer_step = 0;
        if (std::hypot(pos.x - fx.cheer_pos.x, pos.z - fx.cheer_pos.z) < 60.0f) net.send_wheel_emote(2, adapter);
    }
}

// Applies Hide & Seek seeker freeze (PausePlayerControls), Seeker/IT/Censor red psychic aura,
// 3D Thought Bubble objective beacons for King of the Mind & Mental Race, Censor look,
// and triggers native Psychonauts CommonFX.icb sound effects on BOTH Host and Clients.
inline void tick_gamemode_effects(CoopNetworkManager& net,
                                  const GameModeManager& gm,
                                  EngineAdapter& adapter,
                                  GameModeFxState& fx,
                                  bool force_pause_controls = false) {
    if (!net.is_connected()) {
        if (fx.controls_paused != force_pause_controls) {
            // Don't let go during a cutscene. Try again each frame until it ends.
            if (force_pause_controls || !adapter.is_in_cutscene()) {
                fx.controls_paused = force_pause_controls;
                adapter.set_local_controls_paused(force_pause_controls);
            }
        }
        if (fx.censor_morph_active) {
            fx.censor_morph_active = false;
            adapter.set_local_character(net.local_character());
        }
        if (fx.objective_beacon_active) {
            fx.objective_beacon_active = false;
            fx.active_beacon_slot = 0;
            adapter.execute_game_lua("if __psycoop_hide_ping then __psycoop_hide_ping(90); __psycoop_hide_ping(91) end");
        }
        if (fx.hub_portal_synced && fx.last_hub_portal_enabled) {
            fx.last_hub_portal_enabled = false;
            adapter.set_hub_portal_enabled(false);
        }
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!fx.last_world_portal_sig[i].empty()) {
                fx.last_world_portal_sig[i].clear();
                adapter.clear_world_portal(i);
            }
        }
        fx.hub_portal_synced = false;
        fx.unlock_all_items_synced = false;
        fx.unlock_cu_doors_synced = false;
        fx.player_collision_synced = false;
        fx.friendly_fire_synced = false;
        fx.enemy_difficulty_synced = false;
        fx.physics_modifiers_synced = false;
        fx.player_scale_synced = false;
        fx.one_hit_ko_synced = false;
        fx.enemies_attack_synced = false;
        fx.wildlife_rules_synced = false;
        fx.shared_tweaks_synced = false;
        fx.last_local_caught = false;
        fx.last_countdown_sec = -1;
        fx.last_lava_active = false;
        fx.last_lava_phase = -1;
        if (!fx.last_lava_surface.empty()) {
            fx.last_lava_surface.clear();
            adapter.execute_game_lua("if __psycoop_clear_lava then __psycoop_clear_lava() end");
        }
        if (!fx.last_locked_map.empty()) {
            fx.last_locked_map.clear();
            adapter.execute_game_lua("__psycoop_locked_map = ''");
        }
        fx.last_potato_fuse = -1;
        if (!fx.last_team_cp_sig.empty()) {
            fx.last_team_cp_sig.clear();
            adapter.clear_team_checkpoint();
        }
        fx.area_host_synced = false;
        fx.local_slot_synced = false;
        fx.coop_revive_synced = false;
        fx.shared_healing_synced = false;
        fx.last_synced_level.clear();
        fx.resync_tick_counter = 0;
        fx.last_loadout_sig.clear();
        if (fx.sky_drop_active) {
            fx.sky_drop_active = false;
            adapter.set_sky_drop_mode(false);
        }
        fx.br_last_storm_tick = -1;
        fx.br_last_storm_total = 0;
        fx.br_storm_round = -1;
        if (fx.ghost_sent != std::array<int, kMaxPlayers>{} || fx.last_elim_rule != 0 || fx.last_no_talk != 0 ||
            fx.last_push_only != 0) {
            adapter.execute_game_lua("if __psycoop_set_ghost then __psycoop_set_ghost(0) end __psycoop_elim_rule = 0 __psycoop_no_talk = 0 __psycoop_push_only = 0");
        }
        fx.ghost_sent.fill(0);
        fx.out_since.fill({});
        fx.last_elim_rule = fx.last_no_talk = fx.last_push_only = 0;
        fx.ended_round = fx.cheered_round = -1;
        fx.cheer_step = 0;
        fx.initialized = false;
        return;
    }

    const GameMode mode = gm.current_mode(net);
    const RoundState rs = gm.round_state(net);
    const auto& gst = net.session().global_sync_table();
    const std::uint8_t me_idx = net.local_global_index();
    const auto& me_pst = net.session().player_sync_table(me_idx);

    const bool me_seeker = read_sync_bool(me_pst, "isSeeker");
    const bool me_caught = read_sync_bool(me_pst, "isCaught");
    const std::int64_t round_num = read_sync_int(gst, "roundNumber");
    const std::int64_t timer = read_sync_int(gst, "timer");
    const std::int64_t score = read_sync_int(me_pst, "score");
    const std::int64_t tags = read_sync_int(me_pst, "tags");
    const std::int64_t wins = read_sync_int(me_pst, "wins");
    const std::int64_t checkpoint = read_sync_int(me_pst, "checkpoint");
    const std::int64_t koth_zone = read_sync_int(gst, "kothZoneIdx", -1);
    const std::int64_t crown_holder = read_sync_int(gst, "crownHolderIdx", -1);

    // 1. Freeze Seeker during Hide & Seek Hiding phase, racers at the start line, Frozen Runners in Freeze Tag, Spectate, or Chat/Menu open
    const bool should_freeze = force_pause_controls ||
                               net.is_spectating() ||
                               (fx.ghost_sent[me_idx] != 0 && std::chrono::steady_clock::now() - fx.out_since[me_idx] < kDyingTime &&
                                !read_sync_bool(me_pst, "joinedLate")) ||
                               ((mode == GameMode::HideAndSeek) &&
                                (rs == RoundState::Hiding) &&
                                me_seeker) ||
                               ((mode == GameMode::MentalRace || mode == GameMode::FloorIsLava || mode == GameMode::FigmentHunt ||
                                 mode == GameMode::ScavengerHunt) &&
                                (rs == RoundState::Active) &&
                                read_sync_bool(gst, "raceHold")) ||
                               ((mode == GameMode::FreezeTag) &&
                                (rs == RoundState::Active) &&
                                (me_seeker ? read_sync_int(gst, "headStart") > 0 : me_caught));
    if (should_freeze != fx.controls_paused) {
        // Don't let go during a cutscene. Try again each frame until it ends.
        if (should_freeze || !adapter.is_in_cutscene()) {
            fx.controls_paused = should_freeze;
            adapter.set_local_controls_paused(should_freeze);
        }
    }

    // 1a. Detect level load / Lua VM reload so ALL rules, difficulty, and portals ALWAYS re-sync into the new level!
    const std::string cur_lvl_for_sync = net.session().network_players()[me_idx].level_code;
    ++fx.resync_tick_counter;
    const bool level_changed = (cur_lvl_for_sync != fx.last_synced_level);
    if (level_changed || fx.resync_tick_counter >= 180) {
        fx.resync_tick_counter = 0;
        fx.hub_portal_synced = false;
        fx.unlock_all_items_synced = false;
        fx.unlock_cu_doors_synced = false;
        fx.player_collision_synced = false;
        fx.friendly_fire_synced = false;
        fx.enemy_difficulty_synced = false;
        fx.physics_modifiers_synced = false;
        fx.player_scale_synced = false;
        fx.one_hit_ko_synced = false;
        fx.enemies_attack_synced = false;
        fx.wildlife_rules_synced = false;
        fx.shared_tweaks_synced = false;
        fx.last_team_cp_sig.clear();
        fx.area_host_synced = false;
        fx.local_slot_synced = false;
        fx.coop_revive_synced = false;
        fx.shared_healing_synced = false;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            fx.last_world_portal_sig[i].clear();
        }
        if (level_changed) {
            fx.last_synced_level = cur_lvl_for_sync;
            fx.last_lava_surface.clear();
            fx.sky_drop_active = false;
            fx.objective_beacon_active = false;
            fx.active_beacon_slot = 0;
        }
    }

    // Keep Hub Warp Portal, Unlock All Items, Collective Unconscious doors, Collision, PvP, Revive, Healing & Difficulty in sync
    const bool follows_host = net.follows_story_host();
    const bool want_hub_portal = !follows_host && net.hub_warp_portal();
    if (!fx.hub_portal_synced || fx.last_story_follow != follows_host) {
        fx.last_story_follow = follows_host;
        adapter.execute_game_lua(follows_host ? "__psycoop_follow_story = 1" : "__psycoop_follow_story = 0");
    }
    if (!fx.hub_portal_synced || want_hub_portal != fx.last_hub_portal_enabled) {
        fx.hub_portal_synced = true;
        fx.last_hub_portal_enabled = want_hub_portal;
        adapter.set_hub_portal_enabled(want_hub_portal);
    }
    const bool want_all_items = read_sync_bool(gst, "unlock_all_items") || net.unlock_all_items();
    if (!fx.unlock_all_items_synced || want_all_items != fx.last_unlock_all_items) {
        fx.unlock_all_items_synced = true;
        fx.last_unlock_all_items = want_all_items;
        adapter.set_unlock_all_items(want_all_items);
    }
    const bool want_cu_doors = net.are_all_areas_unlocked() || want_all_items;
    if (!fx.unlock_cu_doors_synced || want_cu_doors != fx.last_unlock_cu_doors) {
        fx.unlock_cu_doors_synced = true;
        fx.last_unlock_cu_doors = want_cu_doors;
        adapter.set_unlock_cu_doors(want_cu_doors);
    }
    const bool want_collision = read_sync_bool(gst, "player_collision") || net.player_collision();
    if (!fx.player_collision_synced || want_collision != fx.last_player_collision) {
        fx.player_collision_synced = true;
        fx.last_player_collision = want_collision;
        adapter.set_player_collision(want_collision);
    }
    const bool want_ff = read_sync_bool(gst, "friendly_fire") || net.friendly_fire();
    if (!fx.friendly_fire_synced || want_ff != fx.last_friendly_fire) {
        fx.friendly_fire_synced = true;
        fx.last_friendly_fire = want_ff;
        adapter.set_friendly_fire(want_ff);
    }
    // Teammates can't hurt each other
    std::string teammates = ",";
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (i != me_idx && GameModeManager::same_team(net, i, me_idx)) teammates += std::to_string(i) + ",";
    }
    if (teammates != fx.last_teammates || (teammates.size() > 1 && fx.resync_tick_counter == 0)) {
        fx.last_teammates = teammates;
        adapter.execute_game_lua("__psycoop_teammates = '" + teammates + "'");
    }
    const int want_edmg = net.enemy_damage_pct();
    const int want_ehp = net.enemy_health_pct();
    const int want_espd = net.enemy_speed_pct();
    if (!fx.enemy_difficulty_synced || want_edmg != fx.last_enemy_damage_pct ||
        want_ehp != fx.last_enemy_health_pct || want_espd != fx.last_enemy_speed_pct) {
        fx.enemy_difficulty_synced = true;
        fx.last_enemy_damage_pct = want_edmg;
        fx.last_enemy_health_pct = want_ehp;
        fx.last_enemy_speed_pct = want_espd;
        adapter.set_enemy_difficulty(want_edmg, want_ehp, want_espd);
    }
    const int want_grav = net.gravity_pct();
    const int want_pspd = net.player_speed_pct();
    if (!fx.physics_modifiers_synced || want_grav != fx.last_gravity_pct || want_pspd != fx.last_player_speed_pct) {
        fx.physics_modifiers_synced = true;
        fx.last_gravity_pct = want_grav;
        fx.last_player_speed_pct = want_pspd;
        adapter.set_physics_modifiers(want_grav, want_pspd);
    }
    const int want_scale = net.player_scale_pct();
    if (!fx.player_scale_synced || want_scale != fx.last_player_scale_pct) {
        fx.player_scale_synced = true;
        fx.last_player_scale_pct = want_scale;
        adapter.set_player_scale(want_scale);
    }
    const bool want_one_hit = net.one_hit_ko();
    if (!fx.one_hit_ko_synced || want_one_hit != fx.last_one_hit_ko) {
        fx.one_hit_ko_synced = true;
        fx.last_one_hit_ko = want_one_hit;
        adapter.set_one_hit_ko(want_one_hit);
    }
    const bool want_enemies_atk = net.enemies_attack();
    if (!fx.enemies_attack_synced || want_enemies_atk != fx.last_enemies_attack) {
        fx.enemies_attack_synced = true;
        fx.last_enemies_attack = want_enemies_atk;
        adapter.set_enemies_attack(want_enemies_atk);
    }
    const bool want_atk_passive = net.attack_passive_animals();
    const bool want_peaceful_agg = net.peaceful_aggressive_animals();
    if (!fx.wildlife_rules_synced || want_atk_passive != fx.last_attack_passive_animals ||
        want_peaceful_agg != fx.last_peaceful_aggressive_animals) {
        fx.wildlife_rules_synced = true;
        fx.last_attack_passive_animals = want_atk_passive;
        fx.last_peaceful_aggressive_animals = want_peaceful_agg;
        adapter.set_wildlife_rules(want_atk_passive, want_peaceful_agg);
    }
    const std::string want_tweaks = net.shared_tweak_list();
    if (!fx.shared_tweaks_synced || want_tweaks != fx.last_shared_tweaks) {
        fx.shared_tweaks_synced = true;
        fx.last_shared_tweaks = want_tweaks;
        adapter.set_shared_tweaks(want_tweaks);
    }
    const int cd_sec = net.countdown_seconds_left();
    if (cd_sec != fx.last_countdown_sec) {
        fx.last_countdown_sec = cd_sec;
        if (cd_sec > 0) {
            adapter.play_sound_cue("MenuLetterToggle");
        } else if (cd_sec == 0) {
            adapter.play_sound_cue("GoalAppear");
        }
    }
    const bool want_area_host = net.session().network_players()[me_idx].is_area_host;
    if (!fx.area_host_synced || want_area_host != fx.last_is_area_host) {
        fx.area_host_synced = true;
        fx.last_is_area_host = want_area_host;
        adapter.set_area_host_status(want_area_host);
    }
    if (!fx.local_slot_synced || me_idx != fx.last_local_slot) {
        fx.local_slot_synced = true;
        fx.last_local_slot = me_idx;
        adapter.set_local_player_slot(me_idx);
    }
    const bool is_coop_team_mode = (mode == GameMode::Coop || mode == GameMode::BossRush);
    const bool want_revive = is_coop_team_mode && net.coop_revive();
    if (!fx.coop_revive_synced || want_revive != fx.last_coop_revive) {
        fx.coop_revive_synced = true;
        fx.last_coop_revive = want_revive;
        adapter.set_coop_revive(want_revive);
    }
    const bool want_shared_heal = is_coop_team_mode && net.shared_healing();
    if (!fx.shared_healing_synced || want_shared_heal != fx.last_shared_healing) {
        fx.shared_healing_synced = true;
        fx.last_shared_healing = want_shared_heal;
        adapter.set_shared_healing(want_shared_heal);
    }

    // 1a1b. Synchronize Shared Team Psychic Checkpoint 3D beacon (slot 92)
    {
        std::string cp_sig;
        const auto cp = net.active_team_checkpoint();
        if (cp) {
            char cbuf[160];
            std::snprintf(cbuf, sizeof(cbuf), "%s|%s|%.1f|%.1f|%.1f",
                          cp->level_code.c_str(), cp->owner_name.c_str(),
                          cp->position.x, cp->position.y, cp->position.z);
            cp_sig = cbuf;
        }
        if (cp_sig != fx.last_team_cp_sig) {
            fx.last_team_cp_sig = cp_sig;
            if (cp) {
                adapter.sync_team_checkpoint(cp->level_code, cp->owner_name, cp->position);
            } else {
                adapter.clear_team_checkpoint();
            }
        }
    }

    // 1a2. Synchronize Diablo-style player-dropped 3D World Portals across all peers
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const std::string raw = read_sync_str(gst, "portal_" + std::to_string(i));
        if (raw == fx.last_world_portal_sig[i]) continue;
        fx.last_world_portal_sig[i] = raw;
        WorldPortal wp{};
        if (!raw.empty() && CoopNetworkManager::parse_world_portal(i, raw, wp)) {
            const std::string dest_lbl =
                (wp.dest_level == "CU")
                    ? std::string("Collective Unconscious (Mental Doors)")
                    : WorldRegistry::friendly_name(wp.dest_level);
            adapter.sync_world_portal(i, wp.owner_name, wp.source_level, wp.dest_level,
                                      dest_lbl, wp.position);
        } else {
            adapter.clear_world_portal(i);
        }
    }

    // 1b. Seekers can look like Censors in Hide & Seek, until the round ends
    const bool should_censor = net.effective_character_for_player(me_idx) == CharacterId::Censor &&
                               net.local_character() != CharacterId::Censor;
    if (should_censor != fx.censor_morph_active) {
        fx.censor_morph_active = should_censor;
        adapter.set_local_character(should_censor ? CharacterId::Censor : net.local_character());
    }

    // 1b2. Automatic per-mode & per-role 3-slot PSI Power Loadout (respects manual tweaks & Gated Story Co-op!)
    const std::string local_lvl = net.session().network_players()[me_idx].level_code;
    const std::string arena_lvl = read_sync_str(gst, "arenaLevel");
    const bool in_menu_lvl = (local_lvl.empty() || local_lvl == "STMU" || local_lvl == "MENU" ||
                              local_lvl == "INIT" || local_lvl == "ST00");
    if (!in_menu_lvl) {
        const bool is_special_role = (mode == GameMode::PsychicCrown)
            ? (crown_holder == static_cast<std::int64_t>(me_idx))
            : me_seeker;
        const bool can_unlock_powers = (mode != GameMode::Coop) || net.unlock_all_powers();
        const std::string loadout_sig = std::to_string(static_cast<int>(mode)) + "|" +
                                        (is_special_role ? "1" : "0") + "|" +
                                        (can_unlock_powers ? "1" : "0") + "|" + local_lvl;
        if (loadout_sig != fx.last_loadout_sig) {
            fx.last_loadout_sig = loadout_sig;
            if (can_unlock_powers) {
                const auto kit = GameModeManager::recommended_loadout(mode, is_special_role);
                adapter.set_power_loadout(static_cast<int>(kit.primary),
                                          static_cast<int>(kit.slot2),
                                          static_cast<int>(kit.slot3),
                                          true);
                adapter.show_hud_message(std::string("[multiplayer] ") + kit.role_label +
                                         " Powers: [RMB] " + GameModeManager::power_name(kit.primary) +
                                         " | [E] " + GameModeManager::power_name(kit.slot2) +
                                         " | [Q] " + GameModeManager::power_name(kit.slot3));
            }
        }
    }

    // 1b3. Battle Royale Slow Sky-Drop + Client Psychic Storm damage
    const bool in_arena_lvl = !in_menu_lvl && (arena_lvl.empty() || arena_lvl == local_lvl);
    const bool want_sky_drop = in_arena_lvl && (mode == GameMode::BattleRoyale) && (rs == RoundState::Hiding);
    if (want_sky_drop && !fx.sky_drop_active) {
        fx.sky_drop_active = true;
        const double zx = read_sync_double(gst, "brZoneX", 0.0);
        const double zy = read_sync_double(gst, "brZoneY", 0.0);
        const double zz = read_sync_double(gst, "brZoneZ", 0.0);
        const double ang = static_cast<double>(me_idx) * 1.15;
        const Vec3 drop_pos{
            static_cast<float>(zx + std::cos(ang) * 520.0),
            static_cast<float>(zy + 1350.0),
            static_cast<float>(zz + std::sin(ang) * 520.0),
        };
        adapter.set_sky_drop_mode(true, drop_pos);
        adapter.play_sound_cue("CensorPortalSwoosh");
    } else if (!want_sky_drop && fx.sky_drop_active) {
        fx.sky_drop_active = false;
        adapter.set_sky_drop_mode(false);
    }
    const bool storm_active = in_arena_lvl && mode == GameMode::BattleRoyale && rs == RoundState::Active &&
                              !me_caught && net.has_player_state(me_idx);
    const auto storm_total = read_sync_int(me_pst, "brStormHits", -1);
    if (storm_total >= 0) {
        if (round_num != fx.br_storm_round) {
            fx.br_storm_round = round_num;
            fx.br_last_storm_total = 0;
        }
        const auto hits = storm_total - fx.br_last_storm_total;
        fx.br_last_storm_total = storm_total;
        if (storm_active && hits > 0) {
            adapter.execute_game_lua("if __psycoop_hurt_local_player then __psycoop_hurt_local_player(" +
                                     std::to_string(hits) + ", 1) end");
            adapter.play_sound_cue("AlertDefault");
        }
    } else if (storm_active) {
        // The host counts storm hits. One on an older version doesn't, so time them here.
        const std::int64_t storm_tick = read_sync_int(gst, "brStormTick", -1);
        const auto now = std::chrono::steady_clock::now();
        const bool hit = (storm_tick >= 0) ? (storm_tick != fx.br_last_storm_tick)
                                           : (now - fx.br_last_storm_hit >= std::chrono::seconds(2));
        if (hit) {
            fx.br_last_storm_tick = storm_tick;
            fx.br_last_storm_hit = now;
            const auto& ps = net.latest_player_state(me_idx);
            const double dx = ps.position.x - read_sync_double(gst, "brZoneX", 0.0);
            const double dz = ps.position.z - read_sync_double(gst, "brZoneZ", 0.0);
            if (std::sqrt(dx * dx + dz * dz) > read_sync_double(gst, "brZoneRadius", 2800.0)) {
                adapter.execute_game_lua("if __psycoop_hurt_local_player then __psycoop_hurt_local_player(1, 1) end");
                adapter.play_sound_cue("AlertDefault");
            }
        }
    } else {
        fx.br_last_storm_tick = read_sync_int(gst, "brStormTick", -1);
        fx.br_last_storm_hit = std::chrono::steady_clock::now();
    }

    // 1c. 3D Thought Bubble in-world objective beacons for King of the Mind, Crown, Race & Battle Royale Safe Zone
    const bool want_koth_beacon = in_arena_lvl && (mode == GameMode::KingOfTheMind && rs == RoundState::Active);
    const bool want_crown_beacon = in_arena_lvl && (mode == GameMode::PsychicCrown && rs == RoundState::Active && crown_holder < 0);
    const bool want_br_beacon = in_arena_lvl && (mode == GameMode::BattleRoyale && (rs == RoundState::Hiding || rs == RoundState::Active));
    const bool want_race_beacon = in_arena_lvl && (mode == GameMode::MentalRace && rs == RoundState::Active &&
                                   checkpoint >= 0 &&
                                   checkpoint < read_sync_int(gst, "raceCount", GameModeManager::kRaceCheckpointCount));
    if (want_koth_beacon) {
        if (fx.active_beacon_slot == 91) {
            adapter.execute_game_lua("if __psycoop_hide_ping then __psycoop_hide_ping(91) end");
        }
        if (!fx.objective_beacon_active || fx.active_beacon_slot != 90 || timer != fx.last_timer || koth_zone != fx.last_koth_zone) {
            char lua_buf[256];
            std::snprintf(lua_buf, sizeof(lua_buf),
                          "if __psycoop_show_ping then __psycoop_show_ping(90, %.2f, %.2f, %.2f, 'KING BEACON') end",
                          read_sync_double(gst, "kothX"),
                          read_sync_double(gst, "kothY"),
                          read_sync_double(gst, "kothZ"));
            adapter.execute_game_lua(lua_buf);
            fx.objective_beacon_active = true;
            fx.active_beacon_slot = 90;
        }
    } else if (want_crown_beacon) {
        if (fx.active_beacon_slot == 91) {
            adapter.execute_game_lua("if __psycoop_hide_ping then __psycoop_hide_ping(91) end");
        }
        if (!fx.objective_beacon_active || fx.active_beacon_slot != 90 || timer != fx.last_timer || crown_holder != fx.last_crown_holder) {
            char lua_buf[256];
            std::snprintf(lua_buf, sizeof(lua_buf),
                          "if __psycoop_show_ping then __psycoop_show_ping(90, %.2f, %.2f, %.2f, 'PSYCHIC CROWN') end",
                          read_sync_double(gst, "crownX"),
                          read_sync_double(gst, "crownY"),
                          read_sync_double(gst, "crownZ"));
            adapter.execute_game_lua(lua_buf);
            fx.objective_beacon_active = true;
            fx.active_beacon_slot = 90;
        }
    } else if (want_br_beacon) {
        if (fx.active_beacon_slot == 91) {
            adapter.execute_game_lua("if __psycoop_hide_ping then __psycoop_hide_ping(91) end");
        }
        if (!fx.objective_beacon_active || fx.active_beacon_slot != 90 || timer != fx.last_timer) {
            const int rad_m = std::max(1, static_cast<int>(read_sync_double(gst, "brZoneRadius", 2800.0) / 100.0));
            char lua_buf[256];
            std::snprintf(lua_buf, sizeof(lua_buf),
                          "if __psycoop_show_ping then __psycoop_show_ping(90, %.2f, %.2f, %.2f, 'SAFE ZONE (%dm)') end",
                          read_sync_double(gst, "brZoneX"),
                          read_sync_double(gst, "brZoneY"),
                          read_sync_double(gst, "brZoneZ"),
                          rad_m);
            adapter.execute_game_lua(lua_buf);
            fx.objective_beacon_active = true;
            fx.active_beacon_slot = 90;
        }
    } else if (want_race_beacon) {
        if (fx.active_beacon_slot == 90) {
            adapter.execute_game_lua("if __psycoop_hide_ping then __psycoop_hide_ping(90) end");
        }
        if (!fx.objective_beacon_active || fx.active_beacon_slot != 91 || timer != fx.last_timer || checkpoint != fx.last_local_checkpoint) {
            const std::string pfx = "raceCp" + std::to_string(checkpoint % GameModeManager::kRaceCheckpointCount);
            const std::int64_t total_cp = read_sync_int(gst, "raceCount", GameModeManager::kRaceCheckpointCount);
            char lua_buf[256];
            std::snprintf(lua_buf, sizeof(lua_buf),
                          "if __psycoop_show_ping then __psycoop_show_ping(91, %.2f, %.2f, %.2f, 'CP %lld/%lld') end",
                          read_sync_double(gst, pfx + "X"),
                          read_sync_double(gst, pfx + "Y"),
                          read_sync_double(gst, pfx + "Z"),
                          static_cast<long long>(checkpoint + 1),
                          static_cast<long long>(total_cp));
            adapter.execute_game_lua(lua_buf);
            fx.objective_beacon_active = true;
            fx.active_beacon_slot = 91;
        }
    } else if (fx.objective_beacon_active) {
        fx.objective_beacon_active = false;
        fx.active_beacon_slot = 0;
        adapter.execute_game_lua("if __psycoop_hide_ping then __psycoop_hide_ping(90); __psycoop_hide_ping(91) end");
    }

    // 1c2. The same for Capture the Brain and Scavenger Hunt, which can have two at once
    const auto goals = mode_objectives(net, gm);
    std::string goal_names;
    for (const auto& goal : goals) goal_names += goal.label + "|";
    if (goal_names != fx.last_goals) {
        adapter.execute_game_lua("if __psycoop_hide_ping then __psycoop_hide_ping(90); __psycoop_hide_ping(91) end");
    }
    if (!goals.empty() && (goal_names != fx.last_goals || timer != fx.last_timer)) {
        for (std::size_t i = 0; i < goals.size() && i < 2; ++i) {
            char lua_buf[256];
            std::snprintf(lua_buf, sizeof(lua_buf), "if __psycoop_show_ping then __psycoop_show_ping(%d, %.2f, %.2f, %.2f, '%s') end",
                          90 + static_cast<int>(i), goals[i].pos.x, goals[i].pos.y, goals[i].pos.z, goals[i].label.c_str());
            adapter.execute_game_lua(lua_buf);
        }
    }
    fx.last_goals = goal_names;

    // The first player on a map in a Scavenger Hunt tells the host where its items can go
    if (local_lvl != fx.hunt_level) {
        fx.hunt_level = local_lvl;
        fx.hunt_level_since = std::chrono::steady_clock::now();
    }
    if (mode == GameMode::ScavengerHunt && rs == RoundState::Active && fx.resync_tick_counter % 15 == 0) {
        GameModeManager::offer_hunt_spots(net, adapter, std::chrono::duration<float>(std::chrono::steady_clock::now() - fx.hunt_level_since).count());
    }

    // Seekers see one Hider for a moment, when the host's rules say so
    const std::int64_t sight = read_sync_int(gst, "sightId");
    if (fx.last_sight_id >= 0 && sight > fx.last_sight_id && mode == GameMode::HideAndSeek && rs == RoundState::Active && me_seeker) {
        const std::int64_t target = read_sync_int(gst, "sightTarget", -1);
        if (target >= 0 && target < static_cast<std::int64_t>(kMaxPlayers)) net.glimpse(adapter, static_cast<std::uint8_t>(target));
    }
    fx.last_sight_id = sight;

    // 1d. The lava's surface, at the height that eliminates players
    std::string lava_surface;
    if (in_arena_lvl && mode == GameMode::FloorIsLava && rs == RoundState::Active) {
        const double lava_y = read_sync_double(gst, "lavaY", 0.0);
        if (std::isfinite(lava_y) && std::fabs(lava_y) < 1.0e6) {
            std::string out = ",";   // slots that are out, so they can't push anyone
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (read_sync_bool(net.session().player_sync_table(i), "isCaught")) out += std::to_string(i) + ",";
            }
            char lua_buf[192];
            std::snprintf(lua_buf, sizeof(lua_buf), "if __psycoop_set_lava then __psycoop_set_lava(%.2f, %d, '%s') end",
                          lava_y, read_sync_bool(gst, "lavaActive") ? 1 : 0, out.c_str());
            lava_surface = lua_buf;
        }
    }
    // Sent again with the 3-second resync, in case the script wasn't ready the first time
    if (lava_surface != fx.last_lava_surface || (!lava_surface.empty() && fx.resync_tick_counter == 0)) {
        adapter.execute_game_lua(lava_surface.empty() ? "if __psycoop_clear_lava then __psycoop_clear_lava() end"
                                                      : lava_surface.c_str());
        fx.last_lava_surface = lava_surface;
    }

    // 1e. The game's own exits don't work during a round. A Seeker waiting on another map is moved by the host.
    const std::string locked_map = (rs == RoundState::Hiding && me_seeker) ? std::string() : net.locked_map();
    if (locked_map != fx.last_locked_map || (!locked_map.empty() && fx.resync_tick_counter == 0)) {
        std::string open_maps;   // the others a round is also played on
        for (const auto& map : net.round_maps()) open_maps += "," + map;
        if (!open_maps.empty()) open_maps += ",";
        adapter.execute_game_lua("__psycoop_round_maps = '" + open_maps + "'");
        adapter.execute_game_lua("__psycoop_locked_map = '" + locked_map + "'");
        fx.last_locked_map = locked_map;
    }

    // 1f. Players who are out, and the winner
    tick_round_ghosts(net, adapter, fx, mode, rs, round_num, fx.resync_tick_counter == 0);

    // 2. Apply/clear psychic aura on remote puppets for Seekers, Taggers, and whoever has the bomb, the crown or a brain
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (i == me_idx || !players[i].connected) continue;
        const bool show_aura = ((mode == GameMode::HideAndSeek || mode == GameMode::FreezeTag || mode == GameMode::HotPotato) &&
                                read_sync_bool(net.session().player_sync_table(i), "isSeeker")) ||
                               (mode == GameMode::PsychicCrown && rs == RoundState::Active &&
                                crown_holder == static_cast<std::int64_t>(i)) ||
                               (mode == GameMode::CaptureBrain && rs == RoundState::Active &&
                                (read_sync_int(gst, "brain1Carrier", -1) == static_cast<std::int64_t>(i) ||
                                 read_sync_int(gst, "brain2Carrier", -1) == static_cast<std::int64_t>(i)));
        adapter.set_remote_puppet_seeker(i, show_aura);
    }

    // 3. Native Psychonauts sound effects driven by SyncTable transitions (works on Host + Clients!)
    if (!fx.initialized) {
        fx.initialized = true;
        fx.last_mode = mode;
        fx.last_round_state = rs;
        fx.last_round_number = round_num;
        fx.last_timer = timer;
        fx.last_local_score = score;
        fx.last_local_tags = tags;
        fx.last_local_wins = wins;
        fx.last_local_checkpoint = checkpoint;
        fx.last_koth_zone = koth_zone;
        fx.last_crown_holder = crown_holder;
        fx.last_local_seeker = me_seeker;
        fx.last_local_caught = me_caught;
        return;
    }

    // Mode transition banner + chime across Host and all Clients (sm64coopdx-style layered rules clarity)
    if (mode != fx.last_mode) {
        fx.last_mode = mode;
        adapter.play_sound_cue("MenuPopup");
        const std::string brief = read_sync_str(gst, "modeBrief");
        if (!brief.empty()) {
            adapter.show_hud_message("[multiplayer] " + brief);
        }
    }

    if (mode != GameMode::Coop) {
        // New round started / phase ticks
        if (round_num > fx.last_round_number && (rs == RoundState::Hiding || rs == RoundState::Active)) {
            adapter.play_sound_cue("GoalAppear");
        } else if (fx.last_round_state == RoundState::Hiding && rs == RoundState::Active) {
            // Seekers released!
            adapter.play_sound_cue("AlertDefault");
        } else if (mode != GameMode::BossRush && mode != GameMode::ScavengerHunt && (rs == RoundState::Hiding || rs == RoundState::Active) &&
                   timer != fx.last_timer && timer >= 1 && timer <= 3) {
            // Final 3-2-1 countdown ticks for hiding phase and round end
            adapter.play_sound_cue("MenuLetterToggle");
        }
        // Independent mode-specific cues (must NOT be hidden behind the timer <= 3 else-if!)
        if (mode == GameMode::KingOfTheMind && rs == RoundState::Active &&
            koth_zone >= 0 && fx.last_koth_zone >= 0 && koth_zone != fx.last_koth_zone) {
            adapter.play_sound_cue("CensorPortalSwoosh");
        }
        if (mode == GameMode::PsychicCrown && rs == RoundState::Active &&
            crown_holder != fx.last_crown_holder && crown_holder >= 0) {
            adapter.play_sound_cue(crown_holder == static_cast<std::int64_t>(me_idx) ? "RankUpPsi" : "AlertDefault");
        }
        if (mode == GameMode::FloorIsLava && rs == RoundState::Active) {
            const bool lava_on = read_sync_bool(gst, "lavaActive");
            const std::int64_t lphase = read_sync_int(gst, "lavaPhaseSec", -1);
            if (!fx.last_lava_active && lava_on) {
                adapter.play_sound_cue("AlertDefault");
            } else if (!lava_on && lphase != fx.last_lava_phase && lphase >= 1 && lphase <= 3) {
                adapter.play_sound_cue("MenuLetterToggle");
            }
            fx.last_lava_active = lava_on;
            fx.last_lava_phase = lphase;
        }
        if (mode == GameMode::HotPotato && rs == RoundState::Active) {
            const std::int64_t pfuse = read_sync_int(gst, "potatoFuse", -1);
            if (pfuse != fx.last_potato_fuse && pfuse >= 1 && pfuse <= 3) {
                adapter.play_sound_cue("MenuLetterToggle");
            }
            fx.last_potato_fuse = pfuse;
        } else {
            fx.last_potato_fuse = -1;
        }
        if (rs == RoundState::Active && me_caught != fx.last_local_caught) {
            if (me_caught) {
                adapter.play_sound_cue(mode == GameMode::HotPotato ? "FireBlast" : "AlertDefault");
            } else if (mode == GameMode::FreezeTag) {
                adapter.play_sound_cue("MentalCobweb");
            }
        }
        fx.last_local_caught = me_caught;

        // Round ended: victory fanfare if we won, fail buzz otherwise
        if (fx.last_round_state != RoundState::Ended && rs == RoundState::Ended) {
            const std::string winner = read_sync_str(gst, "winner");
            const bool won = (wins > fx.last_local_wins) ||
                             (mode == GameMode::BossRush && winner.rfind("TEAM", 0) == 0) ||
                             ((winner == "HIDERS" || winner == "RUNNERS") && !me_seeker && !me_caught) ||
                             ((winner == "SEEKERS" || winner == "TAGGERS") && me_seeker);
            adapter.play_sound_cue(won ? "YouWin" : "Negative_no_beep");
        }
        const std::int64_t bcleared = read_sync_int(gst, "bossesCleared", 0);
        if (mode == GameMode::BossRush && bcleared > fx.last_bosses_cleared) {
            adapter.play_sound_cue("RankUpPsi");
        }
        fx.last_bosses_cleared = bcleared;

        // Role / tag / checkpoint / score SFX
        if (!fx.last_local_seeker && me_seeker && rs == RoundState::Active) {
            adapter.play_sound_cue(fx.censor_morph_active ? "censor_no4" : "AlertDefault");
        } else if (tags > fx.last_local_tags) {
            adapter.play_sound_cue("PsiBlast"); // Caught or tagged another player!
        } else if (mode == GameMode::MentalRace && checkpoint > fx.last_local_checkpoint) {
            adapter.play_sound_cue("PsiCard"); // Cleared race checkpoint!
        } else if (score > fx.last_local_score) {
            const std::int64_t delta = score - fx.last_local_score;
            adapter.play_sound_cue(delta >= 25 ? "PsiCard" : "ItemPickUp");
        }
    }

    fx.last_round_state = rs;
    fx.last_round_number = round_num;
    fx.last_timer = timer;
    fx.last_local_score = score;
    fx.last_local_tags = tags;
    fx.last_local_wins = wins;
    fx.last_local_checkpoint = checkpoint;
    fx.last_koth_zone = koth_zone;
    fx.last_crown_holder = crown_holder;
    fx.last_local_seeker = me_seeker;
}

inline std::string format_set_local_char_lua(const CharacterDefinition& def) {
    char cmd[2048];
    std::snprintf(cmd, sizeof(cmd),
                  "__psycoop_set_local_char('%s', '%s', %d, %.3f, %.3f, %.3f, '%s', '%s', '%s', '%s', '%s', '%s', '%s', %.3f); "
                  "__psycoop_set_local_char_extra('%s', '%s', '%s', '%s', '%s', '%s', '%s')",
                  def.mesh_path.c_str(),
                  def.fallback_mesh_path.c_str(),
                  def.uses_raz_rig ? 1 : 0,
                  def.tint_r, def.tint_g, def.tint_b,
                  def.npc_idle_anim.c_str(),
                  def.npc_move_anim.c_str(),
                  def.npc_jump_anim.c_str(),
                  def.fallback_idle_anim.c_str(),
                  def.npc_action_anim.c_str(),
                  def.sfx_jump.c_str(),
                  def.sfx_attack.c_str(),
                  def.visual_scale,
                  def.npc_hurt_anim.c_str(),
                  def.npc_emote_anim.c_str(),
                  def.npc_land_anim.c_str(),
                  def.sfx_land.c_str(),
                  def.sfx_hurt.c_str(),
                  def.sfx_djump.c_str(),
                  def.voice_banks.c_str());
    return std::string(cmd);
}

inline std::string format_ensure_puppet_lua(std::uint8_t global_index, const CharacterDefinition& def) {
    char cmd[2048];
    std::snprintf(cmd, sizeof(cmd),
                  "__psycoop_ensure_puppet(%u, '%s', '%s', %d, %.3f, %.3f, %.3f, '%s', '%s', '%s', '%s', '%s', '%s', '%s', %.3f); "
                  "__psycoop_set_puppet_extra(%u, '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
                  static_cast<unsigned>(global_index),
                  def.mesh_path.c_str(),
                  def.fallback_mesh_path.c_str(),
                  def.uses_raz_rig ? 1 : 0,
                  def.tint_r, def.tint_g, def.tint_b,
                  def.npc_idle_anim.c_str(),
                  def.npc_move_anim.c_str(),
                  def.npc_jump_anim.c_str(),
                  def.fallback_idle_anim.c_str(),
                  def.npc_action_anim.c_str(),
                  def.sfx_jump.c_str(),
                  def.sfx_attack.c_str(),
                  def.visual_scale,
                  static_cast<unsigned>(global_index),
                  def.npc_hurt_anim.c_str(),
                  def.npc_emote_anim.c_str(),
                  def.npc_land_anim.c_str(),
                  def.sfx_land.c_str(),
                  def.sfx_hurt.c_str(),
                  def.sfx_djump.c_str(),
                  def.voice_banks.c_str());
    return std::string(cmd);
}

// Lua 4.0 helper script split into compact chunks so no single chunk or control structure
// can ever exceed Lua 4.0's 16-bit bytecode jump / constant-table limits.
// Uses strictly Lua 4.0 syntax (no # length operator, while loops, verified Psychonauts C-API).
constexpr const char* kSharedLuaHelperChunk0 = R"lua(
if __psycoop_helpers_loaded == 1 then return end
    __psycoop_puppets = {}
    __psycoop_puppet_anims = {}
    __psycoop_puppet_names = {}
    __psycoop_puppet_low_hp = {}
    __psycoop_puppet_callout = {}
    __psycoop_puppet_callout_ticks = {}
    __psycoop_puppet_raz_rig = {}
    __psycoop_puppet_visual_scale = {}
    __psycoop_puppet_idle_anim = {}
    __psycoop_puppet_move_anim = {}
    __psycoop_puppet_jump_anim = {}
    __psycoop_puppet_action_anim = {}
    __psycoop_puppet_hurt_anim = {}
    __psycoop_puppet_emote_anim = {}
    __psycoop_puppet_land_anim = {}
    __psycoop_puppet_emote_ticks = {}
    __psycoop_puppet_action_seq = {}
    __psycoop_puppet_djump_seq = {}
    __psycoop_puppet_sfx_jump = {}
    __psycoop_puppet_sfx_djump = {}
    __psycoop_puppet_sfx_attack = {}
    __psycoop_puppet_sfx_land = {}
    __psycoop_puppet_sfx_hurt = {}
    __psycoop_puppet_sfx_cd = {}
    __psycoop_puppet_last_act_seq = {}
    __psycoop_puppet_was_jumping = {}
    __psycoop_puppet_last_x = {}
    __psycoop_puppet_last_y = {}
    __psycoop_puppet_last_z = {}
    __psycoop_puppet_seeker = {}
    __psycoop_fx_fist = {}
    __psycoop_fx_fist_ticks = {}
    __psycoop_fx_fist_seq = {}
    __psycoop_fx_bubble = {}
    __psycoop_fx_bubble_ticks = {}
    __psycoop_fx_bubble_mode = {}
    __psycoop_fx_bubble_yoff = {}
    __psycoop_fx_beam = {}
    __psycoop_fx_beam_ticks = {}
    __psycoop_fx_beam_seq = {}
    __psycoop_fx_invis = {}
    __psycoop_fx_aura_ticks = {}
    __psycoop_npc_tracked = {}
    __psycoop_npc_last_host = {}
    __psycoop_npc_last_client_anim = {}
    __psycoop_npc_cache = {}
    __psycoop_npc_cache_lvl = ""
    __psycoop_npc_scan_ticks = 0
    __psycoop_npc_resync_ticks = 0
    __psycoop_npc_states_csv = ""
    __psycoop_local_avatar = nil
    __psycoop_local_avatar_raz_rig = 0
    __psycoop_local_avatar_anim = ""
    __psycoop_local_avatar_idle_anim = ""
    __psycoop_local_avatar_move_anim = ""
    __psycoop_local_avatar_jump_anim = ""
    __psycoop_local_avatar_action_anim = ""
    __psycoop_local_avatar_hurt_anim = ""
    __psycoop_local_avatar_emote_anim = ""
    __psycoop_local_avatar_land_anim = ""
    __psycoop_local_avatar_action_seq = ""
    __psycoop_local_avatar_djump_seq = ""
    __psycoop_local_emote_ticks = 0
    __psycoop_local_emote_active = 0
    __psycoop_local_emote_grace = 0
    __psycoop_local_sfx_jump = ""
    __psycoop_local_sfx_djump = ""
    __psycoop_local_sfx_attack = ""
    __psycoop_local_sfx_land = ""
    __psycoop_local_sfx_hurt = ""
    __psycoop_local_is_raz = 1
    __psycoop_local_jump_hook_fired = 0
    __psycoop_local_sfx_cd = 0
    __psycoop_local_last_act_sig = ""
    __psycoop_local_was_jumping = 0
    __psycoop_hub_portal_enabled = 1
    __psycoop_hub_portal_ent = nil
    __psycoop_hub_portal_pos = nil
    __psycoop_in_hub_portal = 0
    __psycoop_hub_portal_yaw = 0
    __psycoop_world_portals = {}
    __psycoop_world_portal_ents = {}
    __psycoop_near_portal_slot = -1
    __psycoop_prev_near_portal = -1
    __psycoop_loaded_voice_banks = {}
    __psycoop_active_voice_snd = nil
    __psycoop_priority_voice_snd = nil
    __psycoop_priority_voice_inst = nil
    __psycoop_priority_voice_ticks = 0
    __psycoop_puppet_voice_snd = {}
    __psycoop_voice_cd_ticks = 0
    __psycoop_last_sfx_cue = ""
    __psycoop_last_sfx_age = -999
    __psycoop_sfx_rng = 1337
    __psycoop_last_action_anim = ""
    __psycoop_last_action_ticks = 0
    __psycoop_action_seq = 0
    __psycoop_level_age = 0
    __psycoop_prev_level = ""
    __psycoop_in_cutscene = 0
    __psycoop_prev_px = 0
    __psycoop_prev_py = 0
    __psycoop_prev_pz = 0
    __psycoop_pending_spawn_slot = 0
    __psycoop_spawn_delay = 0
    __psycoop_collected_csv = ""
    __psycoop_remote_collecting = 0
    __psycoop_world_events_csv = ""
    __psycoop_remote_event = 0
    __psycoop_sent_world_events = {}
    __psycoop_sfx_cache = {}
    __psycoop_level = ""
    __psycoop_anim = ""
    __psycoop_px = 0
    __psycoop_py = 0
    __psycoop_pz = 0
    __psycoop_rx = 0
    __psycoop_ry = 0
    __psycoop_rz = 0
    __psycoop_hp = 100
    __psycoop_rank = 0
    __psycoop_arrowheads = 0
    __psycoop_cards = 0
    __psycoop_cores = 0
    __psycoop_webs = 0
    __psycoop_powers = 0
    if __psycoop_keep_cutscenes == nil then __psycoop_keep_cutscenes = 1 end
    __psycoop_skipped_cs_log = {}
    __psycoop_hud_msgs = {}
    __psycoop_hud_ticks = {}
    __psycoop_ping_ents = {}
    __psycoop_ping_pos = {}
    __psycoop_ping_labels = {}
    __psycoop_ping_ticks = {}
    __psycoop_emote_aura_ticks = 0

    -- Returns 1 for essential gameplay transitions (doors, teleporters, respawns, deaths)
    -- that must NEVER be blocked even in Open-World Free-Roam mode.
    function __psycoop_is_gameplay_transition_cs(name)
        if not name or name == "" or not strfind or not strlower then return 0 end
        local n = strlower(name)
        if strfind(n, "respawn", 1, 1) or strfind(n, "death", 1, 1) or strfind(n, "exitscene", 1, 1)
           or strfind(n, "teleport", 1, 1) or strfind(n, "door", 1, 1) or strfind(n, "portal", 1, 1)
           or strfind(n, "warp", 1, 1) or strfind(n, "enterlevel", 1, 1) or strfind(n, "leavelevel", 1, 1)
           or strfind(n, "bacon", 1, 1) or strfind(n, "treestump", 1, 1) then
            return 1
        end
        return 0
    end

    function __psycoop_suppress_story_cs(sName)
        local key = sName or "unnamed"
        if type(sName) == "string" and sName ~= "" then
            local flag = "b" .. sName .. "Played"
            if saved and saved.Global then saved.Global[flag] = 1 end
            if saved and saved.CA then saved.CA[flag] = 1 end
            if Global and Global.save then Global:save(flag, 1) end
        end
        -- Skipped cutscenes never ran, so never call restoreTheme()/resumeLevelTheme() (which stops & restarts live music!)
        if not __psycoop_skipped_cs_log[key] then
            __psycoop_skipped_cs_log[key] = 1
            if GamePrint then GamePrint('[multiplayer] Open-world skipped cutscene: ' .. key) end
        end
    end


    -- Hooks PlayVideo and the active level's Global.cutsceneScript methods.
    -- In Story Co-op (__psycoop_keep_cutscenes == 1), every hook passes straight through untouched.
    -- In Open-World mode (__psycoop_keep_cutscenes == 0), story cutscenes & videos are cleanly bypassed.
    function __psycoop_install_cutscene_hooks()
        if PlayVideo and not __psycoop_orig_playvideo then
            __psycoop_orig_playvideo = PlayVideo
            function PlayVideo(...)
                if __psycoop_keep_cutscenes == 0 then
                    if GamePrint then GamePrint('[multiplayer] Open-world skipped video: ' .. (arg[1] or '')) end
                    return
                end
                return __psycoop_call_exact(__psycoop_orig_playvideo, arg)
            end
        end

        if Global and Global.cutsceneScript and not Global.cutsceneScript.__psycoop_cs_hooked then
            local cs = Global.cutsceneScript
            cs.__psycoop_cs_hooked = 1

            if cs.runCutscene then
                cs.__psycoop_orig_runCutscene = cs.runCutscene
                cs.runCutscene = function(self, sName, a2, a3, a4, a5, a6)
                    if __psycoop_keep_cutscenes == 0 and __psycoop_is_gameplay_transition_cs(sName) == 0 then
                        __psycoop_suppress_story_cs(sName)
                        return
                    end
                    return self.__psycoop_orig_runCutscene(self, sName, a2, a3, a4, a5, a6)
                end
            end
            if cs.runCutsceneWithSettings then
                cs.__psycoop_orig_runCutsceneWithSettings = cs.runCutsceneWithSettings
                cs.runCutsceneWithSettings = function(self, sName, a2, a3, a4, a5, a6)
                    if __psycoop_keep_cutscenes == 0 and __psycoop_is_gameplay_transition_cs(sName) == 0 then
                        __psycoop_suppress_story_cs(sName)
                        return
                    end
                    return self.__psycoop_orig_runCutsceneWithSettings(self, sName, a2, a3, a4, a5, a6)
                end
            end
            if cs.xRunCutsceneWithSettings then
                cs.__psycoop_orig_xRunCutsceneWithSettings = cs.xRunCutsceneWithSettings
                cs.xRunCutsceneWithSettings = function(self, sName, a2, a3, a4, a5, a6)
                    if __psycoop_keep_cutscenes == 0 and __psycoop_is_gameplay_transition_cs(sName) == 0 then
                        __psycoop_suppress_story_cs(sName)
                        return
                    end
                    return self.__psycoop_orig_xRunCutsceneWithSettings(self, sName, a2, a3, a4, a5, a6)
                end
            end
            if cs.playCutscene then
                cs.__psycoop_orig_playCutscene = cs.playCutscene
                cs.playCutscene = function(self, sName, a2, a3, a4, a5, a6)
                    if __psycoop_keep_cutscenes == 0 and __psycoop_is_gameplay_transition_cs(sName) == 0 then
                        __psycoop_suppress_story_cs(sName)
                        return
                    end
                    return self.__psycoop_orig_playCutscene(self, sName, a2, a3, a4, a5, a6)
                end
            end
            if cs.playVideo then
                cs.__psycoop_orig_playVideo = cs.playVideo
                cs.playVideo = function(self, a1, a2, a3, a4)
                    if __psycoop_keep_cutscenes == 0 then
                        if GamePrint then GamePrint('[multiplayer] Open-world skipped cutscene video: ' .. (a1 or '')) end
                        return
                    end
                    return self.__psycoop_orig_playVideo(self, a1, a2, a3, a4)
                end
            end
        end
    end

    -- Hook native CollectiblePickedUp(entity) to capture Figments, PSI Cards, PSI Markers,
    -- Scavenger Hunt items, Emotional Baggage, Vaults, and Cobwebs for real-time co-op sync.
    if CollectiblePickedUp and not __psycoop_orig_collectible then
        __psycoop_orig_collectible = CollectiblePickedUp
        function CollectiblePickedUp(ent)
            if __psycoop_remote_collecting == 0 and ent and ent.Name and ent.Name ~= "" then
                if __psycoop_collected_csv == "" then
                    __psycoop_collected_csv = ent.Name
                else
                    __psycoop_collected_csv = __psycoop_collected_csv .. "|" .. ent.Name
                end
            end
            return __psycoop_orig_collectible(ent)
        end
    end

    function __psycoop_clean_field(s)
        if not s then return "" end
        local t = tostring(s)
        if gsub then
            t = gsub(t, "|", " ")
            t = gsub(t, "\n", " ")
            t = gsub(t, "\r", " ")
        end
        return t
    end

    function __psycoop_queue_world_event(kind, scope, key, val, isNum)
        if not key or key == "" then return end
        local cs = __psycoop_clean_field(scope)
        local ck = __psycoop_clean_field(key)
        local cv = __psycoop_clean_field(val)
        local numStr = "0"
        if isNum == 1 then numStr = "1" end
        local line = kind .. "|" .. cs .. "|" .. ck .. "|" .. cv .. "|" .. numStr
        if kind ~= "SM" and kind ~= "ED" and kind ~= "TH" and kind ~= "REV" then
            if __psycoop_sent_world_events[line] then return end
            __psycoop_sent_world_events[line] = 1
        end
        if __psycoop_world_events_csv == "" then
            __psycoop_world_events_csv = line
        else
            __psycoop_world_events_csv = __psycoop_world_events_csv .. "\n" .. line
        end
    end

    function __psycoop_is_local_only_save_key(k)
        if type(k) ~= "string" or k == "" then return 1 end
        if k == "lastSubLevel" or k == "playerRespawnPointName" or k == "bLoadedFromMainMenu"
           or k == "bLoadedFromSavedGame" or k == "bFord2ScavengerProxPlayed"
           or k == "bPlayedCrazyFordIntro" or k == "bSaveGame" or k == "NextEncouragement"
           or k == "NeedRankIncrement" or k == "PsiBallColor" or k == "bUsedSalts"
           or k == "GoalBlingQueue" or k == "rank" or k == "maxHealth" or k == "psiHealth"
           or k == "maxLives" or k == "dartLives" or k == "arrowheads"
           or k == "numUnredeemedPsitanium" or k == "psiBlastMaxAmmo" or k == "psiBlastAmmo"
           or k == "confusionMaxAmmo" or k == "confusionAmmo" or k == "figmentPoints"
           or k == "cardsInInv" or k == "coresInInv" or k == "websInInv"
           or k == "cardsRedeemed" or k == "cobwebsRedeemed" or k == "totalBrainsHeld"
           or k == "totalBrainsRedeemed" or k == "numUnredeemedScavengerHuntItems"
           or k == "numRedeemedScavengerHuntItems" or k == "totalVaults" or k == "baggageMatched"
           or k == "PSImarkers" or k == "PSIChallengeCards" or k == "PSIChallengeCores"
           or k == "cobwebs" or k == "figmentsFromLevel" or k == "totalFigments"
           or k == "brainsFromLevel" or k == "vaultCountFromLevel" or k == "scavItemsFromLevel"
           or k == "EmotionalBaggageSolved" or k == "figmentPointsFromEntireLevel"
           or k == "vaultsFromEntireLevel" or k == "cobwebsFromEntireLevel" then
            return 1
        end
        if strfind and (strfind(k, "InstaHintFord", 1, 1) or strfind(k, "Respawn", 1, 1)
           or strfind(k, "SplineFigmentTVSize", 1, 1)) then
            return 1
        end
        return 0
    end

    function __psycoop_is_synced_world_msg(msg)
        if type(msg) ~= "string" then return 0 end
        if msg == "Open" or msg == "OpenDoor" or msg == "Close" or msg == "Unlock"
           or msg == "Activate" or msg == "Deactivate" or msg == "Switch" or msg == "Toggle"
           or msg == "LowerBridge" or msg == "RaiseBridge" or msg == "Die" or msg == "Death"
           or msg == "Kill" or msg == "Shatter" or msg == "Explode" or msg == "Break"
           or msg == "Destroyed" or msg == "Collected" or msg == "VaultOpened" then
            return 1
        end
        return 0
    end

    -- Checks an event from another player before it touches this game. These are the same
    -- rules the bridge uses for what it sends, so a normal peer never trips them.
    function __psycoop_is_reserved_name(name)
        if type(name) ~= "string" or name == "" or not strlower or not strfind then return 1 end
        local n = strlower(name)
        if n == "dart" or n == "global" or strfind(n, "psycoop", 1, 1) then return 1 end
        return 0
    end

    -- Items that may be shared: "<area>.props.<Name>" or "<area>.collectibles.<Name>".
    function __psycoop_is_shareable_item_class(cls)
        if type(cls) ~= "string" or cls == "" or not strlower or not strfind then return 0 end
        local c = strlower(cls)
        if strfind(c, "^[%w_]+%.props%.[%w_]+$") or strfind(c, "^[%w_]+%.collectibles%.[%w_]+$") then return 1 end
        return 0
    end

    function __psycoop_accept_remote_event(kind, key, val)
        if kind == "S" then
            if __psycoop_is_local_only_save_key(key) == 1 then return 0 end
        elseif kind == "SM" then
            if __psycoop_is_synced_world_msg(val) ~= 1 or __psycoop_is_reserved_name(key) == 1 then return 0 end
        elseif kind == "KILL" then
            if __psycoop_is_reserved_name(key) == 1 then return 0 end
        elseif kind == "INV" then
            if __psycoop_is_reserved_name(key) == 1 then return 0 end
            if type(val) == "string" and val ~= "" and __psycoop_is_shareable_item_class(val) ~= 1 then return 0 end
        end
        return 1
    end

)lua"
R"lua(    function __psycoop_call_exact(fn, args)
        local n = args.n or 0
        if n == 0 then return fn()
        elseif n == 1 then return fn(args[1])
        elseif n == 2 then return fn(args[1], args[2])
        elseif n == 3 then return fn(args[1], args[2], args[3])
        elseif n == 4 then return fn(args[1], args[2], args[3], args[4])
        elseif n == 5 then return fn(args[1], args[2], args[3], args[4], args[5])
        elseif n == 6 then return fn(args[1], args[2], args[3], args[4], args[5], args[6])
        else return fn(args[1], args[2], args[3], args[4], args[5], args[6], args[7]) end
    end
)lua";

constexpr const char* kSharedLuaHelperChunk0b = R"lua(
    function __psycoop_snapshot_level_saved(domain)
        if type(domain) ~= "string" or domain == "" or not next then return end
        local root = saved or (Global and (Global._saved or Global.saved))
        if type(root) ~= "table" then return end
        local dkey = domain
        if strupper then dkey = strupper(domain) end
        local tbl = root[dkey] or root[domain]
        if type(tbl) ~= "table" then return end
        local k, v = next(tbl, nil)
        while k ~= nil do
            if __psycoop_is_local_only_save_key(k) == 0 then
                local vt = type(v)
                if vt == "number" or (vt == "string" and strlen and strlen(v) <= 96) then
                    local isN = 0
                    if vt == "number" then isN = 1 end
                    __psycoop_queue_world_event("S", dkey, k, v, isN)
                end
            end
            k, v = next(tbl, k)
        end
    end

    function __psycoop_install_world_event_hooks()
        if Global then
            if Global.save and not Global.__psycoop_orig_save then
                Global.__psycoop_orig_save = Global.save
                Global.save = function(...)
                    local res = __psycoop_call_exact(Global.__psycoop_orig_save, arg)
                    local varName = arg[2]
                    local val = arg[3]
                    local domain = arg[4]
                    if __psycoop_remote_event == 0 and __psycoop_is_local_only_save_key(varName) == 0 then
                        local vt = type(val)
                        if vt == "number" or (vt == "string" and strlen and strlen(val) <= 96) then
                            local sc = domain
                            if not sc or sc == "" then
                                sc = __psycoop_level or ""
                                if strsub and strlen and strlen(sc) >= 2 then
                                    sc = strsub(sc, 1, 2)
                                end
                            end
                            local isN = 0
                            if vt == "number" then isN = 1 end
                            __psycoop_queue_world_event("S", sc, varName, val, isN)
                        end
                    end
                    return res
                end
            end
            if Global.saveGlobal and not Global.__psycoop_orig_saveGlobal then
                Global.__psycoop_orig_saveGlobal = Global.saveGlobal
                Global.saveGlobal = function(...)
                    local res = __psycoop_call_exact(Global.__psycoop_orig_saveGlobal, arg)
                    local varName = arg[2]
                    local val = arg[3]
                    if __psycoop_remote_event == 0 and __psycoop_is_local_only_save_key(varName) == 0 then
                        local vt = type(val)
                        if vt == "number" or (vt == "string" and strlen and strlen(val) <= 96) then
                            local isN = 0
                            if vt == "number" then isN = 1 end
                            __psycoop_queue_world_event("S", "Global", varName, val, isN)
                        end
                    end
                    return res
                end
            end
            if Global.goalManager then
                local gm = Global.goalManager
                if gm.activate and not gm.__psycoop_orig_activate then
                    gm.__psycoop_orig_activate = gm.activate
                    gm.activate = function(...)
                        local orig = (arg[1] and arg[1].__psycoop_orig_activate) or (Global and Global.goalManager and Global.goalManager.__psycoop_orig_activate)
                        local res = nil
                        if orig then res = __psycoop_call_exact(orig, arg) end
                        local goalName = arg[2]
                        if __psycoop_remote_event == 0 and type(goalName) == "string" and goalName ~= "" then
                            __psycoop_queue_world_event("GA", "", goalName, "", 0)
                        end
                        return res
                    end
                end
                if gm.deactivate and not gm.__psycoop_orig_deactivate then
                    gm.__psycoop_orig_deactivate = gm.deactivate
                    gm.deactivate = function(...)
                        local orig = (arg[1] and arg[1].__psycoop_orig_deactivate) or (Global and Global.goalManager and Global.goalManager.__psycoop_orig_deactivate)
                        local res = nil
                        if orig then res = __psycoop_call_exact(orig, arg) end
                        local goalName = arg[2]
                        if __psycoop_remote_event == 0 and type(goalName) == "string" and goalName ~= "" then
                            __psycoop_queue_world_event("GD", "", goalName, "", 0)
                        end
                        return res
                    end
                end
            end
        end
        if SendMessage and not __psycoop_orig_send_message then
            __psycoop_orig_send_message = SendMessage
            SendMessage = function(...)
                local target = arg[2]
                local msg = arg[3]
                if __psycoop_no_talk == 1 and msg == "Activate" and __psycoop_starts_talk(target, msg) == 1 then return end
                if __psycoop_remote_event == 0 and __psycoop_is_synced_world_msg(msg) == 1
                   and __psycoop_starts_talk(target, msg) == 0 then
                    local tname = nil
                    if target and target ~= (Global and Global.player) then
                        if type(target) == "table" and type(target.Name) == "string" then
                            tname = target.Name
                        elseif type(target) == "string" then
                            tname = target
                        end
                    end
                    if tname and tname ~= "" and tname ~= "Dart" and tname ~= "Global" then
                        if not (strfind and strfind(tname, "PsyCoop", 1, 1)) then
                            local lvl = __psycoop_level or ""
                            if lvl ~= "" then
                                __psycoop_queue_world_event("SM", lvl, tname, msg, 0)
                            end
                        end
                    end
                end
                return __psycoop_call_exact(__psycoop_orig_send_message, arg)
            end
        end

        -- Capture exact full .jan paths for player actions and NPC/enemy animation sync
        if not __psycoop_npc_anim_paths then __psycoop_npc_anim_paths = {} end
        if not __psycoop_record_anim_path then
            function __psycoop_record_anim_path(ent, animPath, ticks)
                if type(animPath) ~= "string" or animPath == "" then return end
                if Global and Global.player and ent == Global.player then
                    if __psycoop_is_action_anim(animPath) == 1 then
                        __psycoop_last_action_anim = animPath
                        __psycoop_last_action_ticks = ticks
                        __psycoop_action_seq = __psycoop_action_seq + 1
                    elseif __psycoop_is_moving_anim(animPath) == 1 or __psycoop_is_jump_anim(animPath) == 1 or __psycoop_is_land_anim(animPath) == 1 then
                        -- Immediately release stale combat/PSI action latch when player runs, jumps, or lands
                        __psycoop_last_action_ticks = 0
                    end
                elseif ent and type(ent) == "table" and type(ent.Name) == "string" and ent.Name ~= "" then
                    local norm = animPath
                    if gsub then norm = gsub(norm, "\\", "/") end
                    if strfind and strfind(norm, "/", 1, 1) then
                        __psycoop_npc_anim_paths[ent.Name] = norm
                    end
                end
            end
        end
        if LoadAnim and not __psycoop_orig_load_anim then
            __psycoop_orig_load_anim = LoadAnim
            LoadAnim = function(...)
                __psycoop_record_anim_path(arg[1], arg[2], 22)
                return __psycoop_call_exact(__psycoop_orig_load_anim, arg)
            end
        end
        if LoadBlendAnim and not __psycoop_orig_load_blend_anim then
            __psycoop_orig_load_blend_anim = LoadBlendAnim
            LoadBlendAnim = function(...)
                __psycoop_record_anim_path(arg[1], arg[2], 22)
                return __psycoop_call_exact(__psycoop_orig_load_blend_anim, arg)
            end
        end
        if LoadPriorityAnim and not __psycoop_orig_load_priority_anim then
            __psycoop_orig_load_priority_anim = LoadPriorityAnim
            LoadPriorityAnim = function(...)
                __psycoop_record_anim_path(arg[1], arg[2], 24)
                return __psycoop_call_exact(__psycoop_orig_load_priority_anim, arg)
            end
        end

        -- Sync broken crates, jars, barrels, cobwebs, barriers, and defeated enemies via KillScript
        if KillScript and not __psycoop_orig_kill_script then
            __psycoop_orig_kill_script = KillScript
            KillScript = function(...)
                local ent = arg[1]
                if __psycoop_remote_event == 0 and __psycoop_remote_collecting == 0 then
                    if ent and type(ent) == "table" and ent ~= (Global and Global.player) and ent ~= __psycoop_local_avatar then
                        local ename = ent.Name
                        local is_enemy = (__psycoop_is_combat_enemy and __psycoop_is_combat_enemy(ent) == 1) and 1 or 0
                        if (is_enemy == 1 and (__psycoop_level_age or 0) > 15) or ((__psycoop_level_age or 0) > 45 and type(ename) == "string" and ename ~= "" and __psycoop_is_syncable_destructible(ename, ent.Type) == 1) then
                            local lvl = __psycoop_level or ""
                            if lvl ~= "" and type(ename) == "string" and ename ~= "" then
                                __psycoop_queue_world_event("KILL", lvl, ename, "", 0)
                            end
                        end
                    end
                end
                return __psycoop_call_exact(__psycoop_orig_kill_script, arg)
            end
        end

        -- Shared Co-op inventory tools & quest props (Cobweb Duster, Dowsing Rod, Bacon, Salts, Milkman props)
        if Global and Global.player and Global.player.addToInventory and not Global.player.__psycoop_orig_add_inv then
            Global.player.__psycoop_orig_add_inv = Global.player.addToInventory
            Global.player.addToInventory = function(...)
                local orig = (arg[1] and arg[1].__psycoop_orig_add_inv) or (Global and Global.player and Global.player.__psycoop_orig_add_inv)
                local res = nil
                if orig then res = __psycoop_call_exact(orig, arg) end
                local item = arg[2]
                if __psycoop_remote_event == 0 and type(item) == "table" then
                    local iname = item.Name
                    local itype = item.Type or ""
                    if type(iname) == "string" and iname ~= "" then
                        __psycoop_queue_world_event("INV", __psycoop_level or "", iname, itype, 0)
                    end
                end
                return res
            end
        end
    end

    function __psycoop_is_syncable_destructible(name, etype)
        if not name or name == "" or not strlower or not strfind then return 0 end
        local n = strlower(name)
        local t = strlower(etype or "")
        if n == "dart" or n == "global" or strfind(n, "psycoop", 1, 1) then return 0 end
        if strfind(n, "fx", 1, 1) or strfind(n, "particle", 1, 1) or strfind(n, "emitter", 1, 1)
           or strfind(n, "sound", 1, 1) or strfind(n, "camera", 1, 1) or strfind(n, "trigger", 1, 1)
           or strfind(n, "bling", 1, 1) or strfind(n, "spark", 1, 1) or strfind(n, "smoke", 1, 1)
           or strfind(n, "dust", 1, 1) or strfind(n, "beam", 1, 1) or strfind(n, "trail", 1, 1)
           or strfind(n, "glow", 1, 1) or strfind(n, "halo", 1, 1) or strfind(n, "flame", 1, 1)
           or strfind(n, "splash", 1, 1) or strfind(n, "bullet", 1, 1) or strfind(n, "shot", 1, 1)
           or strfind(n, "projectile", 1, 1) or strfind(n, "cutscene", 1, 1) or strfind(n, "spline", 1, 1)
           or strfind(n, "text", 1, 1) or strfind(n, "ui", 1, 1) or strfind(n, "hud", 1, 1)
           or strfind(n, "shadow", 1, 1) or strfind(n, "light", 1, 1) or strfind(n, "mover", 1, 1) then
            return 0
        end
        if strfind(t, "effects.", 1, 1) or strfind(t, "otherentities.", 1, 1) or strfind(t, "cutscenes.", 1, 1)
           or strfind(t, "triggers.", 1, 1) or strfind(t, "ui.", 1, 1) or strfind(t, ".characters.", 1, 1) then
            return 0
        end
        return 1
    end

    function __psycoop_apply_world_event(kind, scope, key, val, isNum)
        if not key or key == "" then return end
        if __psycoop_accept_remote_event and __psycoop_accept_remote_event(kind, key, val) ~= 1 then return end
        if (kind == "SM" or kind == "KILL" or kind == "INV") and __psycoop_hold_for_scene(kind, scope, key, val, isNum) == 1 then return end
        __psycoop_remote_event = 1
        if kind == "S" then
            local v = val
            if isNum == 1 and tonumber then
                local nv = tonumber(val)
                if nv ~= nil then v = nv end
            end
            if Global then
                if scope == "Global" then
                    if Global.saveGlobal then Global:saveGlobal(key, v) end
                elseif scope ~= "" then
                    if Global.save then Global:save(key, v, scope) end
                else
                    if Global.save then Global:save(key, v) end
                end
                if GamePrint then
                    GamePrint('[multiplayer] World sync[' .. (scope or '') .. ']: ' .. key .. ' = ' .. tostring(v))
                end
            end
        elseif kind == "GA" then
            if Global and Global.goalManager and Global.goalManager.activate then
                Global.goalManager:activate(key)
                if GamePrint then GamePrint('[multiplayer] World sync goal+: ' .. key) end
            end
        elseif kind == "GD" then
            if Global and Global.goalManager and Global.goalManager.deactivate then
)lua"
R"lua(                Global.goalManager:deactivate(key)
                if GamePrint then GamePrint('[multiplayer] World sync goal-: ' .. key) end
            end
        elseif kind == "SM" then
            if FindScriptObject and SendMessage and val ~= "" then
                local tgt = FindScriptObject(key)
                if tgt and tgt ~= (Global and Global.player) and tgt ~= __psycoop_local_avatar
                   and __psycoop_starts_talk(tgt, val) == 0 then
                    local sender = (Global and Global.player) or tgt
                    SendMessage(sender, tgt, val, "")
                    if GamePrint then GamePrint('[multiplayer] World sync msg: ' .. key .. ' -> ' .. val) end
                end
            end
        elseif kind == "KILL" then
            if __psycoop_npc_proxies and __psycoop_npc_proxies[key] then
                if KillScript and (not IsDead or IsDead(__psycoop_npc_proxies[key]) ~= 1) then
                    KillScript(__psycoop_npc_proxies[key])
                end
                __psycoop_npc_proxies[key] = nil
                if __psycoop_npc_targets then __psycoop_npc_targets[key] = nil end
                if __psycoop_npc_cache then __psycoop_npc_cache[key] = nil end
                if __psycoop_npc_last_client_anim then __psycoop_npc_last_client_anim[key] = nil end
            end
            if FindScriptObject then
                local tgt = FindScriptObject(key)
                local can_break = (__psycoop_is_combat_enemy and __psycoop_is_combat_enemy(tgt) == 1)
                    or (tgt and __psycoop_is_syncable_destructible(key, tgt.Type) == 1)
                if tgt and tgt ~= (Global and Global.player) and tgt ~= __psycoop_local_avatar and can_break then
                    if tgt.killSelf then
                        tgt:killSelf()
                    elseif KillScript then
                        KillScript(tgt)
                    end
                    if GamePrint then GamePrint('[multiplayer] World sync broken/destroyed: ' .. key) end
                end
            end
        elseif kind == "INV" then
            if Global and Global.player and Global.player.addToInventory then
                local already = 0
                if Global.player.isInInventory then
                    local inv = Global.player:isInInventory(key)
                    if inv and inv ~= 0 then already = 1 end
                end
                if already == 0 then
                    local obj = nil
                    local found = nil
                    if FindScriptObject then found = FindScriptObject(key) end
                    -- Use an existing object only if it is a shareable item, and never spawn a
                    -- new one over a name that's already taken by something else.
                    if found and __psycoop_is_shareable_item_class(found.Type) == 1 then obj = found end
                    if not found and SpawnScript and val and val ~= "" then
                        obj = SpawnScript(val, key)
                    end
                    if obj then
                        Global.player:addToInventory(obj)
                        if GamePrint then GamePrint('[multiplayer] Shared co-op inventory item: ' .. key) end
                    end
                end
            end
        elseif kind == "ED" then
            if __psycoop_apply_enemy_damage then
                __psycoop_apply_enemy_damage(scope, key, val, isNum)
            end
        elseif kind == "TH" then
            if __psycoop_apply_team_heal then
                __psycoop_apply_team_heal(scope, val)
            end
        elseif kind == "REV" then
            if __psycoop_apply_revive_event then
                __psycoop_apply_revive_event(scope, key, val)
            end
        end
        __psycoop_remote_event = 0
    end

    function __psycoop_mark_collected(name)
        if not name or name == "" or not FindScriptObject then return end
        if __psycoop_is_reserved_name(name) == 1 then return end
        if __psycoop_hold_for_scene("GOT", "", name, "", 0) == 1 then return end
        local obj = FindScriptObject(name)
        if not obj then return end
        if obj == (Global and Global.player) or obj == __psycoop_local_avatar then return end
        __psycoop_remote_collecting = 1
        if CollectiblePickedUp then
            CollectiblePickedUp(obj)
        end
        if obj.killSelf then
            obj:killSelf()
        elseif KillScript then
            KillScript(obj)
        end
        __psycoop_remote_collecting = 0
    end

    function __psycoop_set_controls_paused(paused)
        -- PausePlayerControls is a plain on/off flag that the game uses too. Remember if the game
        -- had already paused the player, and leave that pause alone when we let go.
        if not PausePlayerControls then return end
        local now = nil
        if ControlsArePaused and ControlsArePaused() == 1 then now = 1 end
        if paused == 1 then
            if not __psycoop_controls_held then
                __psycoop_controls_held = 1
                __psycoop_game_paused = now
            elseif not now then
                __psycoop_game_paused = nil
            end
            PausePlayerControls(1)
            return
        end
        local keep = __psycoop_game_paused
        __psycoop_controls_held = nil
        __psycoop_game_paused = nil
        if keep or (__psycoop_local_downed or 0) == 1 then return end
        PausePlayerControls(0)
    end
)lua";

// Joining, leaving and playing while someone is in a cutscene
constexpr const char* kSharedLuaHelperChunkScenes = R"lua(
    if not __psycoop_staged_story then
        __psycoop_staged_story = {}
        __psycoop_staged_count = 0
    end

    function __psycoop_reset_scene_hold()
        __psycoop_scene_held = {}
        __psycoop_scene_first = 1
        __psycoop_scene_last = 0
        __psycoop_scene_wait = 0
        __psycoop_scene_releasing = 0
        __psycoop_ended_scene_ticks = 0
    end
    __psycoop_reset_scene_hold()

    function __psycoop_scene_playing()
        if Global and Global.cutsceneScript and Global.cutsceneScript.cutscenePlaying == 1 then return 1 end
        return 0
    end

    -- "Activate" on a person starts their conversation, which takes over the camera and controls. It's for
    -- the player who walked up to them. What comes of it is shared as saved values, goals and items.
    function __psycoop_starts_talk(target, msg)
        if msg ~= "Activate" and msg ~= "Deactivate" then return 0 end
        if type(target) == "string" and FindScriptObject then target = FindScriptObject(target) end
        if type(target) ~= "table" or type(target.Type) ~= "string" or not strfind or not strlower then return 0 end
        if strfind(strlower(target.Type), ".characters.", 1, 1) then return 1 end
        return 0
    end

    -- In competitive modes nobody can start a conversation. The game may ask the character directly, so
    -- the ones nearby also get an empty onActivate until the mode changes.
    if __psycoop_no_talk == nil then __psycoop_no_talk = 0 end
    __psycoop_quiet = {}
    __psycoop_quiet_n = 0
    __psycoop_quiet_wait = 0

    function __psycoop_quiet_cb(ent)
        if type(ent) ~= "table" or ent.__psycoop_quiet == 1 or not ent.onActivate then return end
        if Global and ent == Global.player then return end
        if type(ent.Name) == "string" and strfind and strfind(ent.Name, "PsyCoop", 1, 1) then return end
        if __psycoop_starts_talk(ent, "Activate") ~= 1 then return end
        __psycoop_quiet_n = __psycoop_quiet_n + 1
        __psycoop_quiet[__psycoop_quiet_n] = {ent = ent, own = rawget and rawget(ent, "onActivate") or nil}
        ent.__psycoop_quiet = 1
        ent.onActivate = function() end
    end

    function __psycoop_tick_talk()
        if __psycoop_no_talk ~= 1 then
            while __psycoop_quiet_n > 0 do
                local q = __psycoop_quiet[__psycoop_quiet_n]
                __psycoop_quiet[__psycoop_quiet_n] = nil
                __psycoop_quiet_n = __psycoop_quiet_n - 1
                q.ent.onActivate = q.own
                q.ent.__psycoop_quiet = nil
            end
            return
        end
        __psycoop_quiet_wait = __psycoop_quiet_wait - 1
        if __psycoop_quiet_wait > 0 or not ForEachEntityInRadius or not GetPosition or not Global or not Global.player then return end
        __psycoop_quiet_wait = 20
        local x, y, z = GetPosition(Global.player)
        if x then ForEachEntityInRadius(x, y, z, 1500, __psycoop_quiet_cb) end
    end

    -- A scene waits for its actors and doors. Moving or removing one from outside can leave it waiting
    -- forever, so what other players do to this level is kept until the scene is over.
    function __psycoop_hold_for_scene(kind, scope, key, val, isNum)
        if __psycoop_scene_releasing == 1 then return 0 end
        if __psycoop_scene_playing() == 0 and __psycoop_scene_last < __psycoop_scene_first then return 0 end
        __psycoop_scene_last = __psycoop_scene_last + 1
        __psycoop_scene_held[__psycoop_scene_last] = {kind = kind, scope = scope, key = key, val = val, isNum = isNum}
        return 1
    end

    function __psycoop_tick_scenes()
        __psycoop_scene_releasing = 0
        if __psycoop_scene_playing() == 1 then
            __psycoop_scene_wait = 30 -- one scene often leads into the next
            return
        end
        if __psycoop_ended_scene_ticks > 0 then
            __psycoop_ended_scene_ticks = __psycoop_ended_scene_ticks - 1
            -- A skipped scene can end before it gives the controls back
            if __psycoop_ended_scene_ticks == 0 and __psycoop_controls_held ~= 1 and (__psycoop_local_downed or 0) ~= 1
               and PausePlayerControls and ControlsArePaused and ControlsArePaused() == 1 then
                PausePlayerControls(0)
            end
        end
        if __psycoop_scene_wait > 0 then
            __psycoop_scene_wait = __psycoop_scene_wait - 1
            return
        end
        local n = 0
        while __psycoop_scene_first <= __psycoop_scene_last and n < 16 and __psycoop_scene_playing() == 0 do
            local e = __psycoop_scene_held[__psycoop_scene_first]
            __psycoop_scene_held[__psycoop_scene_first] = nil
            __psycoop_scene_first = __psycoop_scene_first + 1
            n = n + 1
            __psycoop_scene_releasing = 1
            if e.kind == "GOT" then __psycoop_mark_collected(e.key)
            else __psycoop_apply_world_event(e.kind, e.scope, e.key, e.val, e.isNum) end
            __psycoop_scene_releasing = 0
        end
    end

    -- For /unstuck: ends a scene that never finished and gives the controls back
    function __psycoop_leave_scene()
        if __psycoop_scene_playing() == 1 then
            local cs = Global.cutsceneScript
            __psycoop_ended_scene_ticks = 30
            if cs.endCutscene then cs:endCutscene() end
        elseif __psycoop_controls_held ~= 1 and (__psycoop_local_downed or 0) ~= 1 and PausePlayerControls then
            PausePlayerControls(0)
        end
    end

    -- The story so far, kept for __psycoop_warp_to_level to save after it starts a new game
    function __psycoop_stage_story(scope, key, val, isNum)
        if __psycoop_accept_remote_event("S", key, val) ~= 1 then return end
        __psycoop_staged_count = __psycoop_staged_count + 1
        __psycoop_staged_story[__psycoop_staged_count] = {scope = scope, key = key, val = val, isNum = isNum}
    end

    function __psycoop_apply_staged_story()
        local i = 1
        while i <= __psycoop_staged_count do
            local e = __psycoop_staged_story[i]
            __psycoop_apply_world_event("S", e.scope, e.key, e.val, e.isNum)
            i = i + 1
        end
    end
)lua";

constexpr const char* kSharedLuaHelperChunk1 = R"lua(
    function __psycoop_is_voice_cue(cue)
        if not cue or not strlen or not strsub or not strfind then return 0 end
        local low = strlower and strlower(cue) or cue
        if strfind(low, "censor_no", 1, 1) or low == "censorscream" or low == "censoralert" or low == "censorpatrol" or low == "censorspawn" then
            return 1
        end
        local n = strlen(cue)
        if n < 7 or n > 12 then return 0 end
        local suf = strsub(cue, n - 1, n)
        if suf == "RA" or suf == "LI" or suf == "DO" or suf == "SA" or suf == "MI" or suf == "FO"
           or suf == "CO" or suf == "BO" or suf == "BZ" or suf == "SH" or suf == "LO" or suf == "GM"
           or suf == "GL" or suf == "FR" or suf == "CH" or suf == "BN" or suf == "BU" or suf == "CB"
           or suf == "CF" or suf == "CM" or suf == "DR" or suf == "EA" or suf == "ED" or suf == "EL"
           or suf == "FA" or suf == "JT" or suf == "KI" or suf == "MA" or suf == "MF" or suf == "MH"
           or suf == "NI" or suf == "NP" or suf == "OL" or suf == "PH" or suf == "QU" or suf == "TI"
           or suf == "VE" or suf == "CR" or suf == "BE" or suf == "JA" or suf == "PT" or suf == "DM"
           or suf == "RS" or suf == "EV" or suf == "BD" or suf == "KN" or suf == "MP" or suf == "CP" then
            if strfind(cue, "0", 1, 1) or strfind(cue, "1", 1, 1) or strfind(cue, "2", 1, 1) or strfind(cue, "3", 1, 1) or strfind(cue, "4", 1, 1) or strfind(cue, "5", 1, 1) or strfind(cue, "6", 1, 1) or strfind(cue, "7", 1, 1) or strfind(cue, "8", 1, 1) or strfind(cue, "9", 1, 1) then
                return 1
            end
        end
        return 0
    end

    function __psycoop_is_priority_voice_active()
        if (__psycoop_priority_voice_ticks or 0) <= 0 then return 0 end
        if __psycoop_priority_voice_snd and __psycoop_priority_voice_snd ~= 0 and IsSoundPlaying then
            -- Allow 60 ticks (~1.0s) grace for streamed .isb voice banks to spin up before checking IsSoundPlaying
            if (__psycoop_priority_voice_ticks or 0) < 180 and IsSoundPlaying(__psycoop_priority_voice_snd) == 0 then
                __psycoop_priority_voice_ticks = 0
                __psycoop_priority_voice_snd = nil
                __psycoop_priority_voice_inst = nil
                return 0
            end
        end
        return 1
    end

    function __psycoop_play_handle(cue, snd, isPriority, puppetId)
        if not snd or snd == 0 or not PlaySound then return 0 end
        local age = __psycoop_level_age or 0
        if cue and cue ~= "" and cue == __psycoop_last_sfx_cue and (age - (__psycoop_last_sfx_age or -999)) < 8 then
            return 0
        end
        local is_voice = __psycoop_is_voice_cue(cue)
        local prio = (isPriority == 1) and 1 or 0
        if is_voice == 1 then
            if prio == 1 then
                -- Priority voice line (spawn greeting, Emote Wheel, Quick-Chat): only stop a previous priority instance
                if __psycoop_priority_voice_inst and __psycoop_priority_voice_inst ~= 0 and StopSoundInstance then
                    StopSoundInstance(__psycoop_priority_voice_inst)
                end
                __psycoop_priority_voice_snd = snd
                __psycoop_priority_voice_cue = cue or ""
                __psycoop_priority_voice_ticks = 240
            elseif puppetId ~= nil then
                -- Remote puppet vocal: let short clips finish naturally without calling StopSound()
                __psycoop_puppet_voice_snd = __psycoop_puppet_voice_snd or {}
                __psycoop_puppet_voice_snd[puppetId] = snd
            else
                -- Local action vocal (jump/land/attack/hurt): NEVER cut off an active spawn/emote voiceline
                if __psycoop_is_priority_voice_active() == 1 then
                    return 0
                end
                __psycoop_active_voice_snd = snd
                __psycoop_voice_cd_ticks = 30
            end
        end
        __psycoop_last_sfx_cue = cue or ""
        __psycoop_last_sfx_age = age
        local inst = nil
        if is_voice == 1 and PlaySoundWithBabble and cue and cue ~= "" then
            local speaker = nil
            if puppetId ~= nil then
                speaker = (__psycoop_puppets and __psycoop_puppets[puppetId]) or nil
            else
                speaker = __psycoop_local_avatar or (Global and Global.player) or nil
            end
            if speaker and (not IsDead or IsDead(speaker) ~= 1) then
                if call then
                    inst = call(PlaySoundWithBabble, {cue, speaker, snd}, "x", function() end)
                else
                    inst = PlaySoundWithBabble(cue, speaker, snd)
                end
            end
        end
        if not inst or inst == 0 then
            inst = PlaySound(nil, snd, 0)
        end
        if is_voice == 1 and prio == 1 then
            __psycoop_priority_voice_inst = inst
        end
        return 1
    end

    function __psycoop_play_sfx(cue, isPriority)
        if not cue or cue == "" or not LoadSound or not PlaySound then return 0 end
        local snd = __psycoop_sfx_cache[cue]
        if snd == nil then
            snd = LoadSound(cue)
            if snd and snd ~= 0 then
                __psycoop_sfx_cache[cue] = snd
            end
        end
        if snd and snd ~= 0 then
            return __psycoop_play_handle(cue, snd, isPriority)
        end
        return 0
    end

    function __psycoop_preload_voice_banks(pipeList, forceAll, forceReload)
        if not pipeList or pipeList == "" or not LoadSoundData then return end
        local age = __psycoop_level_age or 0
        -- forceAll: 0 = throttled single bank, 1 = unthrottled all banks, 2 = unthrottled single bank (character switch)
        if forceAll ~= 1 and forceAll ~= 2 then
            if age > 120 and (__psycoop_last_bank_load_age or -999) > age - 180 then return end
            if (__psycoop_last_bank_load_age or -999) > age - 45 then return end
        end
        local allow_reload = (forceReload == 1 and __psycoop_is_priority_voice_active() == 0)
        local pos = 1
        local slen = strlen and strlen(pipeList) or 0
        while pos <= slen do
            local bar = strfind and strfind(pipeList, "|", pos, 1) or nil
            local tok = ""
            if bar then
                tok = strsub(pipeList, pos, bar - 1)
                pos = bar + 1
            else
                tok = strsub(pipeList, pos, slen)
                pos = slen + 1
            end
            if tok ~= "" and (allow_reload or not __psycoop_loaded_voice_banks[tok]) then
                __psycoop_loaded_voice_banks[tok] = 1
                __psycoop_last_bank_load_age = age
                LoadSoundData(tok, 0, 1)
                if forceAll ~= 1 then return end
            end
        end
    end

    function __psycoop_play_random_sfx(pipeList, didRetry, isPriority, puppetId)
        if not pipeList or pipeList == "" or not LoadSound or not PlaySound then return 0 end
        local pn, fn, pnames, fnames = 0, 0, {}, {}
        local pos, slen = 1, (strlen and strlen(pipeList) or 0)
        while pos <= slen do
            local bar = strfind and strfind(pipeList, "|", pos, 1) or nil
            local tok = bar and strsub(pipeList, pos, bar - 1) or strsub(pipeList, pos, slen)
            pos = bar and (bar + 1) or (slen + 1)
            if tok ~= "" then
                if tok == "DoubleJumpBubble" or tok == "FS_Dirt_Land" or tok == "raz_melee_hit" or tok == "MeleeFistImpact" or tok == "TargetJump" or tok == "PsiCard" or tok == "AlertDefault" then
                    fn = fn + 1; fnames[fn] = tok
                else
                    pn = pn + 1; pnames[pn] = tok
                end
            end
        end
        if pn > 0 then
            local si = 1
            if random then si = random(1, pn)
            else
                __psycoop_sfx_rng = (__psycoop_sfx_rng or 1337) + (__psycoop_level_age or 0) + 7
                while __psycoop_sfx_rng > 10000 do __psycoop_sfx_rng = __psycoop_sfx_rng - 10000 end
                local r = __psycoop_sfx_rng
                while r >= pn do r = r - pn end
                si = r + 1
            end
            local t = 0
            while t < pn do
                local idx = si + t
                while idx > pn do idx = idx - pn end
                local tok = pnames[idx]
                local snd = __psycoop_sfx_cache[tok]
                if snd == nil then snd = LoadSound(tok); if snd and snd ~= 0 then __psycoop_sfx_cache[tok] = snd end end
                if snd and snd ~= 0 then return __psycoop_play_handle(tok, snd, isPriority, puppetId) end
                t = t + 1
            end
        end
        local fi = 1
        while fi <= fn do
            local tok = fnames[fi]
            local snd = __psycoop_sfx_cache[tok]
            if snd == nil then snd = LoadSound(tok); if snd and snd ~= 0 then __psycoop_sfx_cache[tok] = snd end end
            if snd and snd ~= 0 then return __psycoop_play_handle(tok, snd, isPriority, puppetId) end
            fi = fi + 1
        end
        if didRetry ~= 1 and __psycoop_local_voice_banks and __psycoop_local_voice_banks ~= "" then
            __psycoop_preload_voice_banks(__psycoop_local_voice_banks, 2, 0)
            return __psycoop_play_random_sfx(pipeList, 1, isPriority, puppetId)
        end
        return 0
    end

    function __psycoop_play_action_sfx(animName, defaultAttackCue, hurtCue, isRaz, puppetId)
        local cue = defaultAttackCue or ""
        local use_raz = (isRaz == 1)
        if animName and animName ~= "" and strlower and strfind then
            local a = strlower(animName)
            if strfind(a, "damage", 1, 1) or strfind(a, "flinch", 1, 1) or strfind(a, "hurt", 1, 1) then
                if hurtCue and hurtCue ~= "" then cue = hurtCue
                elseif use_raz then cue = "raz_melee_hit"
                else cue = "MeleeFistImpact" end
            elseif strfind(a, "palmbomb_end", 1, 1) or strfind(a, "landhard", 1, 1) then
                cue = "MeleeAir_LandBoom"
            elseif strfind(a, "palmbomb", 1, 1) or strfind(a, "bubblebomb", 1, 1) then
                cue = "MeleePalmBomb"
            elseif strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1) then
                if strfind(a, "end", 1, 1) or strfind(a, "deton", 1, 1) then
                    cue = "FirestartingDetonate"
                else
                    cue = "FireBlast"
                end
            elseif strfind(a, "psiblast", 1, 1) then
                cue = "PsiBlast"
            elseif strfind(a, "throw", 1, 1) then
                cue = "TK_Throw"
            elseif strfind(a, "telekinesis", 1, 1) or strfind(a, "tk", 1, 1) then
                cue = "TK_Grab"
            elseif strfind(a, "confusion", 1, 1) or strfind(a, "confuse", 1, 1) then
                cue = "ConfusionGrenadeThrow"
            elseif strfind(a, "shield", 1, 1) or strfind(a, "reflect", 1, 1) then
                cue = "ShieldReady"
            elseif strfind(a, "invis", 1, 1) then
                cue = "Psi_invisable"
            elseif strfind(a, "clair", 1, 1) then
                cue = "Clairvoyance"
            elseif strfind(a, "doublejump", 1, 1) or strfind(a, "bubblejump", 1, 1) then
                cue = "DoubleJumpBubble"
            elseif strfind(a, "balloon", 1, 1) or strfind(a, "psifloat", 1, 1) then
                cue = "PsiBubbleHum"
            elseif strfind(a, "ball", 1, 1) or strfind(a, "lev", 1, 1) then
                cue = "PsiBubbleRoll"
            elseif strfind(a, "swim", 1, 1) or strfind(a, "drown", 1, 1) then
                cue = "WaterSplash"
            elseif strfind(a, "poleclimb", 1, 1) then
                cue = "PoleClimb"
            elseif strfind(a, "climb", 1, 1) or strfind(a, "ledge", 1, 1) then
                cue = "ledge_climb"
            elseif use_raz and (strfind(a, "crane", 1, 1) or strfind(a, "uppercut", 1, 1) or strfind(a, "chop3", 1, 1)) then
                cue = "raz_melee_big_swing"
            elseif use_raz and (strfind(a, "chop2", 1, 1) or strfind(a, "jab2", 1, 1)) then
                cue = "raz_melee_swipe1|raz_melee_swipe"
            end
        end
        if cue ~= "" then
            __psycoop_play_random_sfx(cue, 0, 0, puppetId)
        end
    end

    function __psycoop_set_puppet_seeker(id, isSeeker)
        local puppet = __psycoop_puppets[id]
        if not puppet then return end
        if __psycoop_puppet_seeker[id] == isSeeker then return end
        __psycoop_puppet_seeker[id] = isSeeker
        if isSeeker == 1 then
            if EnableAuras then EnableAuras(1) end
            if SetEntityAuraColor then SetEntityAuraColor(puppet, 1.0, 0.12, 0.12, 1.0) end
        else
            if SetEntityAuraColor then SetEntityAuraColor(puppet, 0.0, 0.0, 0.0, 0.0) end
        end
    end

    function __psycoop_hud_msg(text)
        local i = 4
        while i > 1 do
            __psycoop_hud_msgs[i] = __psycoop_hud_msgs[i - 1]
            __psycoop_hud_ticks[i] = __psycoop_hud_ticks[i - 1]
            i = i - 1
        end
        __psycoop_hud_msgs[1] = text
        __psycoop_hud_ticks[1] = 240
        if GamePrint then
            GamePrint(text)
        end
    end

    function __psycoop_show_ping(id, x, y, z, label)
        local ent = __psycoop_ping_ents[id]
        if (not ent) or (IsDead and IsDead(ent) == 1) then
            ent = __psycoop_spawn_fx_prop('PsyCoopPing_' .. id, 'characters/thoughtbubble.plb')
            __psycoop_ping_ents[id] = ent
        end
        if ent then
            if SetPosition then SetPosition(ent, x, y + 145, z) end
            if LoadAnim then LoadAnim(ent, 'anims/thought_bubble/ballstatic.jan', 0.05, 1) end
            if EnableAuras then EnableAuras(1) end
            if SetEntityAuraColor then SetEntityAuraColor(ent, 1.0, 0.85, 0.15, 1.0) end
            __psycoop_set_ent_visible(ent, 1)
        end
        __psycoop_ping_pos[id] = {x = x, y = y + 215, z = z}
        __psycoop_ping_labels[id] = "! " .. (label or "PING") .. " !"
        __psycoop_ping_ticks[id] = 240
    end

    function __psycoop_hide_ping(id)
        __psycoop_ping_ticks[id] = 0
        local ent = __psycoop_ping_ents[id]
        if ent then __psycoop_set_ent_visible(ent, 0) end
    end

    function __psycoop_local_emote_fx(animPath, ticks)
        local tgt = __psycoop_local_avatar or (Global and Global.player)
        if tgt and SetEntityAuraColor then
            if EnableAuras then EnableAuras(1) end
            SetEntityAuraColor(tgt, 1.0, 0.85, 0.25, 1.0)
            __psycoop_emote_aura_ticks = 66
        end
        __psycoop_local_emote_active = 1
        __psycoop_local_emote_grace = 15
        __psycoop_local_emote_ticks = (ticks or 66) * 12
)lua"
R"lua(        __psycoop_local_emote_override = (type(animPath) == "string") and animPath or ""
        if tgt and __psycoop_local_emote_override ~= "" and LoadAnim then
            LoadAnim(tgt, __psycoop_local_emote_override, 0.10, 0)
            if __psycoop_local_avatar then
                __psycoop_local_avatar_anim = __psycoop_local_emote_override
            end
        end
    end
)lua";

constexpr const char* kSharedLuaHelperChunk1a = R"lua(
    function __psycoop_remote_emote_fx(id, animPath, ticks)
        local puppet = __psycoop_puppets[id]
        if not puppet or (IsDead and IsDead(puppet) == 1) then return end
        __psycoop_puppet_emote_ticks[id] = ticks or 66
        if not __psycoop_puppet_emote_override then __psycoop_puppet_emote_override = {} end
        __psycoop_puppet_emote_override[id] = (type(animPath) == "string") and animPath or ""
        if __psycoop_puppet_emote_override[id] ~= "" and LoadAnim then
            LoadAnim(puppet, __psycoop_puppet_emote_override[id], 0.10, 0)
            __psycoop_puppet_anims[id] = __psycoop_puppet_emote_override[id]
        end
        if (__psycoop_puppet_seeker[id] or 0) ~= 1 and SetEntityAuraColor then
            if EnableAuras then EnableAuras(1) end
            SetEntityAuraColor(puppet, 1.0, 0.85, 0.25, 1.0)
            __psycoop_fx_aura_ticks["p" .. id] = 66
        end
    end

    function __psycoop_coop_rally_heal()
        local tgt = __psycoop_local_avatar or (Global and Global.player)
        if tgt and SetEntityAuraColor then
            if EnableAuras then EnableAuras(1) end
            SetEntityAuraColor(tgt, 0.30, 0.95, 1.0, 1.0)
            __psycoop_emote_aura_ticks = 45
        end
        if Global and Global.player then
            local p = Global.player
            if p.addHealth then
                p:addHealth(2)
            elseif p.stats and p.stats.psiHealth and p.stats.maxHealth then
                local nh = p.stats.psiHealth + 2
                if nh > p.stats.maxHealth then nh = p.stats.maxHealth end
                p.stats.psiHealth = nh
            end
        end
    end

    function __psycoop_tick_pings()
        if __psycoop_tick_lava then __psycoop_tick_lava() end
        if __psycoop_tick_exits then __psycoop_tick_exits() end
        if __psycoop_tick_ghost then __psycoop_tick_ghost() end
        if __psycoop_tick_talk then __psycoop_tick_talk() end
        if __psycoop_tick_hub_portal then __psycoop_tick_hub_portal() end
        if __psycoop_tick_world_portals then __psycoop_tick_world_portals() end
        if __psycoop_tick_items_and_cu then __psycoop_tick_items_and_cu() end
        if __psycoop_emote_aura_ticks and __psycoop_emote_aura_ticks > 0 then
            __psycoop_emote_aura_ticks = __psycoop_emote_aura_ticks - 1
            if __psycoop_emote_aura_ticks == 0 then
                local tgt = __psycoop_local_avatar or (Global and Global.player)
                if tgt and SetEntityAuraColor then SetEntityAuraColor(tgt, 0.0, 0.0, 0.0, 0.0) end
            end
        end
        local k, t = next(__psycoop_ping_ticks, nil)
        while k ~= nil do
            if t and t > 0 then
                __psycoop_ping_ticks[k] = t - 1
                local pp = __psycoop_ping_pos[k]
                local lbl = __psycoop_ping_labels[k]
                -- Gentle vertical bobbing triangle wave (+-18 cm) for 3D Thought Bubble beacons
                local cyc = t
                while cyc >= 40 do cyc = cyc - 40 end
                local bob = cyc
                if bob > 20 then bob = 40 - bob end
                bob = (bob - 10) * 1.8
                local ent = __psycoop_ping_ents[k]
                if ent and pp and SetPosition and (not IsDead or IsDead(ent) ~= 1) then
                    SetPosition(ent, pp.x, pp.y - 70 + bob, pp.z)
                end
                if DrawText and pp and lbl and (__psycoop_photo_mode or 0) ~= 1 then
                    DrawText(pp.x, pp.y + bob, pp.z, lbl, 1.0)
                end
                if t == 1 then
                    if ent then __psycoop_set_ent_visible(ent, 0) end
                end
            end
            k, t = next(__psycoop_ping_ticks, k)
        end
    end

    function __psycoop_draw_hud()
        __psycoop_tick_pings()
        if (__psycoop_photo_mode or 0) == 1 then return end
        if not DrawText or not Global or not Global.player or not GetPosition then return end
        local px, py, pz = GetPosition(Global.player)
        if not px then return end
        local i = 1
        while i <= 4 do
            local t = __psycoop_hud_ticks[i]
            local m = __psycoop_hud_msgs[i]
            if t and t > 0 and m then
                DrawText(px, py + 220 - (i - 1) * 28, pz, m, 1.0)
                __psycoop_hud_ticks[i] = t - 1
            end
            i = i + 1
        end
    end

    function __psycoop_safe_kill(ent)
        if ent and KillScript and (not IsDead or IsDead(ent) ~= 1) then
            KillScript(ent)
        end
    end

    function __psycoop_set_ent_visible(ent, vis)
        if not ent or (IsDead and IsDead(ent) == 1) then return end
        if SetEntityVisible then SetEntityVisible(ent, vis) end
        if SetEntityFlag and ENTITY_VISIBLE then SetEntityFlag(ent, ENTITY_VISIBLE, vis) end
        if vis == 0 and ent.makeInvisible then
            ent:makeInvisible()
        elseif vis == 1 and ent.makeVisible then
            ent:makeVisible()
        end
    end

    function __psycoop_make_visual_only(ent)
        if not ent then return end
        if SetPhysics then SetPhysics(ent, 0) end
        if SetVelocity then SetVelocity(ent, 0, 0, 0) end
        if SetPhysicsFlag then
            if PHYSICS_COLLIDEE then SetPhysicsFlag(ent, PHYSICS_COLLIDEE, 0) end
            if PHYSICS_COLLIDER then SetPhysicsFlag(ent, PHYSICS_COLLIDER, 0) end
            if PHYSICS_APPLYGRAVITY then SetPhysicsFlag(ent, PHYSICS_APPLYGRAVITY, 0) end
            if PHYSICS_CHECKTRIGGERS then SetPhysicsFlag(ent, PHYSICS_CHECKTRIGGERS, 0) end
        end
        if SetEntityFlag then
            if ENTITY_CANNOTBESTOODON then SetEntityFlag(ent, ENTITY_CANNOTBESTOODON, 1) end
            if ENTITY_CAMERA_ALPHA then SetEntityFlag(ent, ENTITY_CAMERA_ALPHA, 0) end
        end
        if SetEntityCollideSphere then SetEntityCollideSphere(ent, 0) end
        if SetEntityCollideIgnoreEntity and Global and Global.player then
            SetEntityCollideIgnoreEntity(ent, Global.player, 1)
            SetEntityCollideIgnoreEntity(Global.player, ent, 1)
        end
    end

    function __psycoop_warp_to_level(levelCode)
        if not levelCode or levelCode == "" then return end
        if levelCode == "STMU" then
            __psycoop_cleanup_actor_fx("local")
            local pk, pe = next(__psycoop_ping_ents, nil)
            while pk ~= nil do
                __psycoop_safe_kill(pe)
                pk, pe = next(__psycoop_ping_ents, pk)
            end
            __psycoop_ping_ents = {}
            __psycoop_ping_ticks = {}
            if __psycoop_hub_portal_ent then
                __psycoop_safe_kill(__psycoop_hub_portal_ent)
                __psycoop_hub_portal_ent = nil
            end
            __psycoop_hub_portal_pos = nil
            __psycoop_in_hub_portal = 0
            local wk, we = next(__psycoop_world_portal_ents, nil)
            while wk ~= nil do
                __psycoop_safe_kill(we)
                wk, we = next(__psycoop_world_portal_ents, wk)
            end
            __psycoop_world_portal_ents = {}
            if __psycoop_world_portal_beams then
                local bk, be = next(__psycoop_world_portal_beams, nil)
                while bk ~= nil do
                    __psycoop_safe_kill(be)
                    bk, be = next(__psycoop_world_portal_beams, bk)
                end
            end
            __psycoop_world_portal_beams = {}
            __psycoop_world_portals = {}
            __psycoop_near_portal_slot = -1
            __psycoop_prev_near_portal = -1
            if __psycoop_local_avatar then
                __psycoop_safe_kill(__psycoop_local_avatar)
                __psycoop_local_avatar = nil
            end
            if __psycoop_cleanup_npc_proxies then __psycoop_cleanup_npc_proxies() end
            __psycoop_spectating = 0
            __psycoop_photo_mode = 0
            __psycoop_one_hit_ko = 0
            __psycoop_player_scale_pct = 100
            __psycoop_gravity_pct = 100
            __psycoop_player_speed_pct = 100
            __psycoop_pending_loadout = nil
            __psycoop_sky_drop = 0
            if Global and Global.player then
                __psycoop_set_ent_visible(Global.player, 1)
                __psycoop_hook_player_vocals(1)
                if SetSkeletonScale then SetSkeletonScale(Global.player, 1.0, 1.0, 1.0) end
                if SetScale then SetScale(Global.player, 1.0, 1.0, 1.0) end
                if SetPlayerMovementScale then SetPlayerMovementScale(1.0) end
                if SetEntityAnimationMovementScale then SetEntityAnimationMovementScale(Global.player, 1.0) end
                if SetEntityAnimSpeedScale then SetEntityAnimSpeedScale(Global.player, 1.0) end
                if SetPhysicsFlag then
                    if PHYSICS_APPLYGRAVITY then SetPhysicsFlag(Global.player, PHYSICS_APPLYGRAVITY, 1) end
                    if PHYSICS_COLLIDER then SetPhysicsFlag(Global.player, PHYSICS_COLLIDER, 1) end
                    if PHYSICS_COLLIDEE then SetPhysicsFlag(Global.player, PHYSICS_COLLIDEE, 1) end
                    if PHYSICS_CHECKTRIGGERS then SetPhysicsFlag(Global.player, PHYSICS_CHECKTRIGGERS, 1) end
                end
            end
            if saved and saved.Global then
                saved.Global.bLoadedFromMainMenu = nil
            end
            if ReturnToStartMenu then
                ReturnToStartMenu()
                return
            end
        end
        if not Global or not LoadNewLevel then return end
        local cur = ""
        if GetCurrentLevelName then cur = GetCurrentLevelName() or "" end
        -- Only call prepareNewGame when entering from Main Menu / boot so F7/F8 warps preserve campaign progress!
        -- A story that starts from the waiting room is new too.
        if Global.prepareNewGame and (__psycoop_fresh_story == 1 or cur == "" or cur == "STMU" or cur == "MENU" or cur == "INIT" or cur == "ST00" or cur == "ST01") then
            Global:prepareNewGame()
        end
        __psycoop_fresh_story = 0
        if not saved then saved = {} end
        if not saved.Global then saved.Global = {} end
        saved.Global.bLoadedFromMainMenu = 1
        -- Before the level loads, or its script starts scenes the group has already seen
        __psycoop_apply_staged_story()
        if __psycoop_keep_cutscenes == 0 then
            if not saved.CA then saved.CA = {} end
            saved.CA.bFord2ScavengerProxPlayed = 1
            saved.CA.bPlayedCrazyFordIntro = 1
            if Global.save then
                Global:save('bFord2ScavengerProxPlayed', 1, 'CA')
                Global:save('bPlayedCrazyFordIntro', 1, 'CA')
            end
        end
        if strlen and strsub and strlen(levelCode) > 6 and strsub(levelCode, strlen(levelCode) - 5) == "_NIGHT" then
            __psycoop_night_level = levelCode
            __psycoop_night_base = strsub(levelCode, 1, strlen(levelCode) - 6)
        else
            __psycoop_night_level = nil
            __psycoop_night_base = nil
        end
        __psycoop_own_warp = 1
        LoadNewLevel(levelCode)
        __psycoop_own_warp = 0
    end

    function __psycoop_apply_spawn_offset(slot)
        if not slot or slot < 1 then return end
        __psycoop_pending_spawn_slot = slot
        __psycoop_spawn_delay = 20
    end

    function __psycoop_teleport_local(x, y, z)
        if Global and Global.player and SetPosition then
            SetPosition(Global.player, x, y, z)
            if SetVelocity then SetVelocity(Global.player, 0, 0, 0) end
        end
    end

    -- Recognizes Raz's Levitation Thought Bubble ball states (excluding overhead balloon float
    -- and double-jump bursts) so all non-Raz characters use their walk animation atop the ball.
    function __psycoop_is_levitate_ball_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if strfind(a, "balloon", 1, 1) or strfind(a, "psifloat", 1, 1)
           or strfind(a, "doublejump", 1, 1) or strfind(a, "bubblejump", 1, 1)
           or strfind(a, "bubblebomb", 1, 1) then
            return 0
        end
        if strfind(a, "ball", 1, 1) or strfind(a, "lev", 1, 1) then
            return 1
        end
        return 0
    end

    -- Classifies Raz's live animation name into locomotion (1) vs idle (0) for NPC retargeting.
    -- Uses Lua 4.0 strfind() (string library wasn't namespaced under string.* until Lua 5.0).
    function __psycoop_is_moving_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if __psycoop_is_levitate_ball_anim(animName) == 1 then
            if not strfind(a, "idle", 1, 1) and not strfind(a, "stand", 1, 1) then
                return 1
            end
        end
        if strfind(a, "walk", 1, 1) or strfind(a, "run", 1, 1) or strfind(a, "jump", 1, 1)
           or strfind(a, "fall", 1, 1) or strfind(a, "creep", 1, 1) or strfind(a, "climb", 1, 1)
           or strfind(a, "grind", 1, 1) or strfind(a, "swim", 1, 1) or strfind(a, "balloon", 1, 1)
           or strfind(a, "cartwheel", 1, 1) or strfind(a, "roll", 1, 1) then
            return 1
        end
        return 0
    end

    function __psycoop_is_jump_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        if __psycoop_is_land_anim(animName) == 1 then return 0 end
        local a = strlower(animName)
        if strfind(a, "clair", 1, 1) or strfind(a, "chair", 1, 1) or strfind(a, "stair", 1, 1) then return 0 end
        if strfind(a, "jump", 1, 1) or strfind(a, "fall", 1, 1) or strfind(a, "balloon", 1, 1)
           or strfind(a, "psifloat", 1, 1) or strfind(a, "inair", 1, 1) or strfind(a, "meleeair", 1, 1) then
            return 1
        end
        return 0
    end

    function __psycoop_is_doublejump_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if strfind(a, "doublejump", 1, 1) or strfind(a, "bubblejump", 1, 1) then
            return 1
        end
        return 0
    end

    function __psycoop_is_land_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if strfind(a, "landsoft", 1, 1) or strfind(a, "landhard", 1, 1) or strfind(a, "landafter", 1, 1) then
)lua"
R"lua(            return 1
        end
        return 0
    end

    function __psycoop_is_hurt_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if strfind(a, "damage", 1, 1) or strfind(a, "flinch", 1, 1) or strfind(a, "hurt", 1, 1)
           or strfind(a, "death", 1, 1) then
            return 1
        end
        return 0
    end

    -- Classifies combat, punching, PSI abilities, throwing, and aerial attacks so LoadAnim hooks
    -- capture full packfile paths and remote puppets play punch/PSI actions cleanly.
    function __psycoop_is_action_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if strfind(a, "chop", 1, 1) or strfind(a, "jab", 1, 1) or strfind(a, "crane", 1, 1)
           or strfind(a, "uppercut", 1, 1) or strfind(a, "palmbomb", 1, 1) or strfind(a, "bubblebomb", 1, 1)
           or strfind(a, "melee", 1, 1) or strfind(a, "punch", 1, 1) or strfind(a, "psiblast", 1, 1)
           or strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1) or strfind(a, "confusion", 1, 1)
           or strfind(a, "shield", 1, 1) or strfind(a, "invisibility", 1, 1) or strfind(a, "invis", 1, 1)
           or strfind(a, "clairvoyance", 1, 1) or strfind(a, "clair", 1, 1) or strfind(a, "throw", 1, 1)
           or strfind(a, "tk", 1, 1) or strfind(a, "dustershoot", 1, 1) or strfind(a, "eagleattack", 1, 1)
           or strfind(a, "slam", 1, 1) or strfind(a, "swipe", 1, 1) or strfind(a, "damage", 1, 1)
           or strfind(a, "flinch", 1, 1) or strfind(a, "hurt", 1, 1) or strfind(a, "death", 1, 1)
           or strfind(a, "doublejump", 1, 1) or strfind(a, "longjump", 1, 1) or strfind(a, "bubblejump", 1, 1)
           or strfind(a, "balloondoublejump", 1, 1) or strfind(a, "psifloat", 1, 1) then
            return 1
        end
        return 0
    end

    -- Distinguishes combat/PSI attacks from jump-only actions so non-Raz characters play
    -- their jump animation on doublejump instead of their punch animation.
    function __psycoop_is_combat_or_psi_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if strfind(a, "chop", 1, 1) or strfind(a, "jab", 1, 1) or strfind(a, "crane", 1, 1)
           or strfind(a, "uppercut", 1, 1) or strfind(a, "palmbomb", 1, 1) or strfind(a, "bubblebomb", 1, 1)
           or strfind(a, "melee", 1, 1) or strfind(a, "punch", 1, 1) or strfind(a, "psiblast", 1, 1)
           or strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1) or strfind(a, "confusion", 1, 1)
           or strfind(a, "shield", 1, 1) or strfind(a, "clairvoyance", 1, 1) or strfind(a, "clair", 1, 1)
           or strfind(a, "throw", 1, 1) or strfind(a, "tk", 1, 1) or strfind(a, "dustershoot", 1, 1)
           or strfind(a, "slam", 1, 1) or strfind(a, "swipe", 1, 1) or strfind(a, "eagleattack", 1, 1) then
            return 1
        end
        return 0
    end

    function __psycoop_anim_seq_tag(animSpec)
        if not animSpec or animSpec == "" or not strfind or not strsub then return "" end
        local hp = strfind(animSpec, "#", 1, 1)
        if hp then return strsub(animSpec, hp) end
        return ""
    end

    function __psycoop_is_oneshot_anim(animName)
        if not animName or animName == "" or not strfind or not strlower then return 0 end
        local a = strlower(animName)
        if strfind(a, "loop", 1, 1) or strfind(a, "cycle", 1, 1) or strfind(a, "idle", 1, 1) then return 0 end
        return __psycoop_is_action_anim(animName)
    end
)lua";

constexpr const char* kSharedLuaHelperChunk1b = R"lua(
    function __psycoop_set_hub_portal(enabled)
        __psycoop_hub_portal_enabled = (enabled == 1) and 1 or 0
        if __psycoop_hub_portal_enabled == 0 then
            __psycoop_in_hub_portal = 0
            if __psycoop_hub_portal_ent then
                __psycoop_set_ent_visible(__psycoop_hub_portal_ent, 0)
            end
        end
    end

    function __psycoop_tick_hub_portal()
        local is_hub = (__psycoop_level == "CAMA" or __psycoop_level == "CAMA_NIGHT")
        if __psycoop_hub_portal_enabled ~= 1 or (not is_hub) or (not Global) or (not Global.player) then
            __psycoop_in_hub_portal = 0
            if __psycoop_hub_portal_ent then
                __psycoop_set_ent_visible(__psycoop_hub_portal_ent, 0)
            end
            return
        end
        if not __psycoop_hub_portal_pos then
            if (__psycoop_level_age or 0) < 15 or not GetPosition then return end
            local px, py, pz = GetPosition(Global.player)
            if not px then return end
            local fx = 0
            local fz = 320
            if GetOrientation and sin and cos then
                local rx, ry, rz = GetOrientation(Global.player)
                if ry then
                    -- Psychonauts Lua 4.0 sin()/cos() take DEGREES directly!
                    fx = sin(ry) * 320
                    fz = cos(ry) * 320
                end
            end
            __psycoop_hub_portal_pos = {x = px + fx, y = py + 110, z = pz + fz}
        end
        local pp = __psycoop_hub_portal_pos
        local ent = __psycoop_hub_portal_ent
        if (not ent) or (IsDead and IsDead(ent) == 1) then
            ent = __psycoop_spawn_portal_mesh('PsyCoopHubPortal')
            __psycoop_hub_portal_ent = ent
        end
        __psycoop_hub_portal_yaw = (__psycoop_hub_portal_yaw or 0) + 3
        if __psycoop_hub_portal_yaw >= 360 then __psycoop_hub_portal_yaw = __psycoop_hub_portal_yaw - 360 end
        local cyc = (__psycoop_level_age or 0)
        while cyc >= 60 do cyc = cyc - 60 end
        local bob = cyc
        if bob > 30 then bob = 60 - bob end
        bob = (bob - 15) * 1.4
        if ent and SetPosition and (not IsDead or IsDead(ent) ~= 1) then
            SetPosition(ent, pp.x, pp.y + bob, pp.z)
            if SetOrientation then SetOrientation(ent, 0, __psycoop_hub_portal_yaw, 0) end
            if SetEntityColor then SetEntityColor(ent, 0.90, 0.35, 1.0) end
            if EnableAuras then EnableAuras(1) end
            if SetEntityAuraColor then SetEntityAuraColor(ent, 0.85, 0.25, 1.0, 1.0) end
            __psycoop_set_ent_visible(ent, 1)
        end
        local was_in = __psycoop_in_hub_portal or 0
        local now_in = 0
        if GetPosition then
            local lx, ly, lz = GetPosition(Global.player)
            if lx then
                local ddx = lx - pp.x
                local ddy = (ly + 80) - pp.y
                local ddz = lz - pp.z
                if (ddx * ddx + ddy * ddy + ddz * ddz) <= 78400 then
                    now_in = 1
                end
            end
        end
        __psycoop_in_hub_portal = now_in
        if now_in == 1 and was_in == 0 then
            __psycoop_play_sfx("PsiBubbleRoll")
        end
        if DrawText and (__psycoop_photo_mode or 0) ~= 1 then
            if now_in == 1 then
                DrawText(pp.x, pp.y + 115 + bob, pp.z, "[ PSYCHIC WARP PORTAL ] Press E or F2 to pick any level!", 1.0)
            else
                DrawText(pp.x, pp.y + 115 + bob, pp.z, "[ PSYCHIC WARP PORTAL ] Walk here to warp to any world", 1.0)
            end
        end
    end

    function __psycoop_set_world_portal(slot, ownerName, srcLvl, destLvl, destLabel, x, y, z)
        __psycoop_world_portals[slot] = {
            owner = ownerName or "Player",
            src = srcLvl or "",
            dest = destLvl or "CAMA",
            label = destLabel or (destLvl or "CAMA"),
            x = x or 0,
            y = y or 0,
            z = z or 0,
        }
    end

    function __psycoop_spawn_portal_mesh(tagName)
        if not SpawnScript or not LoadMesh then return nil end
        local ent = SpawnScript('Global.OtherEntities.Mover', tagName)
        if not ent then ent = SpawnScript('Global.Props.Geometry', tagName) end
        if not ent then return nil end
        __psycoop_make_visual_only(ent)
        local sx = 2.4
        local loaded = 0
        if LoadMesh(ent, 'GlobalModels/Objects/HeldObjects/MindDoorInventory.plb') then
            loaded = 1
            sx = 3.2
        elseif LoadMesh(ent, 'GlobalModels/FX_Models/ThoughtBubble_Spikes.plb') then
            loaded = 1
            sx = 2.4
        elseif LoadMesh(ent, 'characters/thoughtbubble.plb') then
            loaded = 1
            sx = 2.4
            if LoadAnim then LoadAnim(ent, 'anims/thought_bubble/ballstatic.jan', 0.05, 1) end
        end
        if loaded == 0 then
            if KillScript then KillScript(ent) end
            return nil
        end
        __psycoop_make_visual_only(ent)
        if SetScale then SetScale(ent, sx, sx, sx) end
        __psycoop_set_ent_visible(ent, 1)
        return ent
    end

    function __psycoop_clear_world_portal(slot)
        __psycoop_world_portals[slot] = nil
        local ent = __psycoop_world_portal_ents[slot]
        if ent then
            __psycoop_safe_kill(ent)
            __psycoop_world_portal_ents[slot] = nil
        end
        if __psycoop_world_portal_beams and __psycoop_world_portal_beams[slot] then
            __psycoop_safe_kill(__psycoop_world_portal_beams[slot])
            __psycoop_world_portal_beams[slot] = nil
        end
        if __psycoop_near_portal_slot == slot then
            __psycoop_near_portal_slot = -1
        end
    end

    function __psycoop_tick_world_portals()
        if not __psycoop_world_portal_beams then __psycoop_world_portal_beams = {} end
        local best_slot = -1
        local best_dist2 = 90000
        local lx, ly, lz = nil, nil, nil
        if Global and Global.player and GetPosition then
            lx, ly, lz = GetPosition(Global.player)
        end
        __psycoop_hub_portal_yaw = (__psycoop_hub_portal_yaw or 0) + 3
        if __psycoop_hub_portal_yaw >= 360 then __psycoop_hub_portal_yaw = __psycoop_hub_portal_yaw - 360 end
        local yaw = __psycoop_hub_portal_yaw * 1.35
        while yaw >= 360 do yaw = yaw - 360 end
        local cyc = (__psycoop_level_age or 0)
        while cyc >= 50 do cyc = cyc - 50 end
        local bob = cyc
        if bob > 25 then bob = 50 - bob end
        bob = (bob - 12.5) * 1.3

        local cur_base = __psycoop_level or ""
        if strlen and strsub and strlen(cur_base) > 6 and strsub(cur_base, -6) == "_NIGHT" then
            cur_base = strsub(cur_base, 1, strlen(cur_base) - 6)
        end
        local k, wp = next(__psycoop_world_portals, nil)
        while k ~= nil do
            local ent = __psycoop_world_portal_ents[k]
            local beam = __psycoop_world_portal_beams[k]
            local wp_base = (wp and wp.src) or ""
            if strlen and strsub and strlen(wp_base) > 6 and strsub(wp_base, -6) == "_NIGHT" then
                wp_base = strsub(wp_base, 1, strlen(wp_base) - 6)
            end
            if wp and (wp.src == __psycoop_level or (wp_base ~= "" and wp_base == cur_base)) and Global and Global.player then
                if (not ent) or (IsDead and IsDead(ent) == 1) then
                    ent = __psycoop_spawn_portal_mesh('PsyCoopDropPortal_' .. k)
                    __psycoop_world_portal_ents[k] = ent
                end
                if (not beam) or (IsDead and IsDead(beam) == 1) then
                    beam = __psycoop_spawn_fx_prop('PsyCoopDropBeam_' .. k, 'GlobalModels/FX_Models/PsiBlast/MillaPsiRail.plb')
                    if not beam then
                        beam = __psycoop_spawn_fx_prop('PsyCoopDropBeam_' .. k, 'GlobalModels/FX_Models/PsiBlast/PsiRail.plb')
                    end
                    if beam and SetScale then SetScale(beam, 2.4, 2.4, 2.4) end
                    __psycoop_world_portal_beams[k] = beam
                end
                local pr, pg, pb = 0.88, 0.28, 1.0
                if wp.dest == "CAMA" then
                    pr, pg, pb = 0.15, 0.90, 1.0
                elseif wp.dest == "CU" then
                    pr, pg, pb = 1.0, 0.78, 0.20
                end
                if ent and SetPosition and (not IsDead or IsDead(ent) ~= 1) then
                    SetPosition(ent, wp.x, wp.y + bob, wp.z)
                    if SetOrientation then SetOrientation(ent, 0, yaw, 0) end
                    if SetEntityColor then SetEntityColor(ent, pr, pg, pb) end
                    if EnableAuras then EnableAuras(1) end
                    if SetEntityAuraColor then SetEntityAuraColor(ent, pr, pg, pb, 1.0) end
                    __psycoop_set_ent_visible(ent, 1)
                end
                if beam and SetPosition and (not IsDead or IsDead(beam) ~= 1) then
                    SetPosition(beam, wp.x, wp.y - 30, wp.z)
                    if SetOrientation then SetOrientation(beam, -90, yaw, 0) end
                    if SetEntityColor then SetEntityColor(beam, pr, pg, pb) end
                    if EnableAuras then EnableAuras(1) end
                    if SetEntityAuraColor then SetEntityAuraColor(beam, pr, pg, pb, 1.0) end
                    __psycoop_set_ent_visible(beam, 1)
                end
                local near_this = 0
                if lx then
                    local ddx = lx - wp.x
                    local ddy = (ly + 80) - wp.y
                    local ddz = lz - wp.z
                    local d2 = ddx * ddx + ddy * ddy + ddz * ddz
                    if d2 <= best_dist2 then
                        best_dist2 = d2
                        best_slot = k
                        near_this = 1
                    end
                end
                if DrawText and (__psycoop_photo_mode or 0) ~= 1 then
                    if __psycoop_follow_story == 1 then
                        DrawText(wp.x, wp.y + 135 + bob, wp.z, "[ FOLLOW HOST ] " .. wp.label, 1.0)
                    elseif near_this == 1 then
                        DrawText(wp.x, wp.y + 135 + bob, wp.z, "[ PRESS E ] Enter " .. wp.owner .. "'s Portal -> " .. wp.label, 1.0)
                    else
                        DrawText(wp.x, wp.y + 135 + bob, wp.z, "[ PORTAL ] " .. wp.owner .. " -> " .. wp.label, 1.0)
                    end
                end
            else
                if ent then __psycoop_set_ent_visible(ent, 0) end
                if beam then __psycoop_set_ent_visible(beam, 0) end
            end
            k, wp = next(__psycoop_world_portals, k)
        end
        __psycoop_near_portal_slot = best_slot
        if best_slot >= 0 and __psycoop_prev_near_portal ~= best_slot then
            __psycoop_play_sfx("PsiBubbleRoll")
        end
        __psycoop_prev_near_portal = best_slot
    end

    -- Visual FX synchronization for remote puppets and local non-Raz avatars:
    -- Giant PSI melee fist (raz_meleearmrt_2.plb), double-jump/levitation/shield thought bubble
    -- (thoughtbubble.plb), PSI Blast beam (psirail.plb), invisibility fade, and Pyro/Confusion aura.
    -- All meshes & animations are verified common.ppf/common.apf assets available in all 50 levels.
    function __psycoop_spawn_fx_prop(tagName, meshPath)
        if not SpawnScript or not LoadMesh then return nil end
        local ent = SpawnScript('Global.OtherEntities.Mover', tagName)
        if not ent then ent = SpawnScript('Global.Props.Geometry', tagName) end
        if not ent then return nil end
        __psycoop_make_visual_only(ent)
        if not LoadMesh(ent, meshPath) then
            if KillScript then KillScript(ent) end
            return nil
        end
        __psycoop_make_visual_only(ent)
        __psycoop_set_ent_visible(ent, 0)
        return ent
    end

    function __psycoop_cleanup_actor_fx(key)
        if __psycoop_fx_fist[key] then
            __psycoop_safe_kill(__psycoop_fx_fist[key])
            __psycoop_fx_fist[key] = nil
        end
        if __psycoop_fx_bubble[key] then
            __psycoop_safe_kill(__psycoop_fx_bubble[key])
            __psycoop_fx_bubble[key] = nil
        end
        if __psycoop_fx_beam[key] then
            __psycoop_safe_kill(__psycoop_fx_beam[key])
            __psycoop_fx_beam[key] = nil
        end
        if __psycoop_fx_duster and __psycoop_fx_duster[key] then
            __psycoop_safe_kill(__psycoop_fx_duster[key])
            __psycoop_fx_duster[key] = nil
            if __psycoop_fx_duster_ticks then __psycoop_fx_duster_ticks[key] = nil end
        end
        __psycoop_fx_fist_ticks[key] = nil
        __psycoop_fx_fist_seq[key] = nil
        __psycoop_fx_bubble_ticks[key] = nil
        __psycoop_fx_bubble_mode[key] = nil
        __psycoop_fx_bubble_yoff[key] = nil
        __psycoop_fx_beam_ticks[key] = nil
        __psycoop_fx_beam_seq[key] = nil
        __psycoop_fx_invis[key] = nil
        __psycoop_fx_aura_ticks[key] = nil
        if __psycoop_fx_djump then __psycoop_fx_djump[key] = nil end
        if __psycoop_fx_slam then __psycoop_fx_slam[key] = nil end
    end

    function __psycoop_sync_actor_fx(key, actor, x, y, z, rx, ry, rz, animName, isSeeker, fxFlags)
        if not actor or not strlower or not strfind then return end
        local a = strlower(animName or "")
        local seq = __psycoop_anim_seq_tag(animName)
        local f = fxFlags or 0
        local hb = __psycoop_has_bit

        -- 1. Giant Psychic Punching Fist (Melee combos, Slams & Palm Bomb)
        local fist_anim = nil
        local fist_loop = 0
        if strfind(a, "palmbomb_start", 1, 1) then
            fist_anim = "anims/dartnew/meleearms/arm_palmbomb_start.jan"
        elseif strfind(a, "palmbomb_loop", 1, 1) then
            fist_anim = "anims/dartnew/meleearms/arm_palmbomb_loop.jan"
            fist_loop = 1
        elseif strfind(a, "palmbomb", 1, 1) or (hb and hb(f, 2048) == 1) then
            fist_anim = "anims/dartnew/meleearms/arm_palmbomb_end.jan"
        elseif strfind(a, "chop1", 1, 1) or strfind(a, "jab1", 1, 1) or strfind(a, "punch", 1, 1) or strfind(a, "swipe", 1, 1) or (hb and hb(f, 1024) == 1) then
            fist_anim = "anims/dartnew/meleearms/arm_chop1.jan"
        elseif strfind(a, "chop2", 1, 1) or strfind(a, "jab2", 1, 1) then
            fist_anim = "anims/dartnew/meleearms/arm_chop2.jan"
        elseif strfind(a, "crane", 1, 1) or strfind(a, "chop3", 1, 1) or strfind(a, "uppercut", 1, 1) or strfind(a, "slam", 1, 1) then
            fist_anim = "anims/dartnew/meleearms/arm_crane.jan"
        end
        if fist_anim then
            local fist = __psycoop_fx_fist[key]
)lua"
R"lua(            if (not fist) or (IsDead and IsDead(fist) == 1) then
                fist = __psycoop_spawn_fx_prop('PsyCoopFxFist_' .. key, 'characters/characterprops/raz_meleearmrt_2.plb')
                __psycoop_fx_fist[key] = fist
            end
            if fist then
                local sig = fist_anim .. seq
                if __psycoop_fx_fist_seq[key] ~= sig then
                    __psycoop_fx_fist_seq[key] = sig
                    if LoadAnim then LoadAnim(fist, fist_anim, 0.02, fist_loop) end
                    __psycoop_fx_fist_ticks[key] = 16
                elseif fist_loop == 1 then
                    __psycoop_fx_fist_ticks[key] = 8
                end
            end
        end
        local ft = __psycoop_fx_fist_ticks[key] or 0
        if __psycoop_fx_fist[key] and (not IsDead or IsDead(__psycoop_fx_fist[key]) ~= 1) then
            if ft > 0 then
                __psycoop_fx_fist_ticks[key] = ft - 1
                if SetPosition then SetPosition(__psycoop_fx_fist[key], x, y, z) end
                if SetOrientation then SetOrientation(__psycoop_fx_fist[key], rx, ry, rz) end
                __psycoop_set_ent_visible(__psycoop_fx_fist[key], 1)
            else
                __psycoop_set_ent_visible(__psycoop_fx_fist[key], 0)
            end
        end

        -- 2. Double Jump / Levitation Ball / Float Balloon / PSI Shield Thought Bubble
        local bmode = nil
        local banim = nil
        local by_off = nil
        local bloop = 1
        local bdur = 14
        if strfind(a, "shield", 1, 1) or strfind(a, "reflect", 1, 1) or (hb and hb(f, 64) == 1) then
            bmode = "shield"
            banim = "anims/thought_bubble/shieldloop.jan"
            by_off = 55
        elseif strfind(a, "doublejump", 1, 1) or strfind(a, "bubblejump", 1, 1) or strfind(a, "bubblebomb", 1, 1) or (hb and hb(f, 512) == 1) then
            bmode = "djump" .. seq
            banim = "anims/thought_bubble/bubbledoublejump.jan"
            by_off = 10
            bloop = 0
            bdur = 18
        elseif strfind(a, "psifloat", 1, 1) or strfind(a, "balloon", 1, 1) or strfind(a, "glide", 1, 1) or (hb and hb(f, 256) == 1) then
            bmode = "float"
            banim = "anims/thought_bubble/psifloatbubbleidle.jan"
            by_off = 115
        elseif __psycoop_is_levitate_ball_anim(animName) == 1 or (hb and hb(f, 32) == 1) then
            bmode = "ball"
            banim = "anims/thought_bubble/ballstatic.jan"
            by_off = 15
        end
        if bmode then
            local bub = __psycoop_fx_bubble[key]
            if (not bub) or (IsDead and IsDead(bub) == 1) then
                bub = __psycoop_spawn_fx_prop('PsyCoopFxBubble_' .. key, 'characters/thoughtbubble.plb')
                __psycoop_fx_bubble[key] = bub
            end
            if bub then
                if __psycoop_fx_bubble_mode[key] ~= bmode then
                    __psycoop_fx_bubble_mode[key] = bmode
                    if LoadAnim then
                        if not LoadAnim(bub, banim, 0.04, bloop) then
                            LoadAnim(bub, "anims/thought_bubble/ballstatic.jan", 0.04, 1)
                        end
                    end
                end
                __psycoop_fx_bubble_yoff[key] = by_off or 15
                __psycoop_fx_bubble_ticks[key] = bdur
            end
        end
        local bt = __psycoop_fx_bubble_ticks[key] or 0
        if __psycoop_fx_bubble[key] and (not IsDead or IsDead(__psycoop_fx_bubble[key]) ~= 1) then
            if bt > 0 then
                __psycoop_fx_bubble_ticks[key] = bt - 1
                local cur_yoff = __psycoop_fx_bubble_yoff[key] or 15
                if SetPosition then SetPosition(__psycoop_fx_bubble[key], x, y + cur_yoff, z) end
                if SetOrientation then SetOrientation(__psycoop_fx_bubble[key], 0, ry, 0) end
                __psycoop_set_ent_visible(__psycoop_fx_bubble[key], 1)
            else
                __psycoop_set_ent_visible(__psycoop_fx_bubble[key], 0)
                __psycoop_fx_bubble_mode[key] = nil
            end
        end

        -- 3. PSI Blast Beam (psirail.plb)
        if strfind(a, "psiblast", 1, 1) or (hb and hb(f, 1) == 1) then
            local beam = __psycoop_fx_beam[key]
            if (not beam) or (IsDead and IsDead(beam) == 1) then
                beam = __psycoop_spawn_fx_prop('PsyCoopFxBeam_' .. key, 'globalmodels/fx_models/psiblast/psirail.plb')
                __psycoop_fx_beam[key] = beam
            end
            if beam then
                local bsig = "blast" .. seq
                if __psycoop_fx_beam_seq[key] ~= bsig or (hb and hb(f, 1) == 1 and (__psycoop_fx_beam_ticks[key] or 0) <= 2) then
                    __psycoop_fx_beam_seq[key] = bsig
                    __psycoop_fx_beam_ticks[key] = 10
                end
            end
        end
        local rt = __psycoop_fx_beam_ticks[key] or 0
        if __psycoop_fx_beam[key] and (not IsDead or IsDead(__psycoop_fx_beam[key]) ~= 1) then
            if rt > 0 then
                __psycoop_fx_beam_ticks[key] = rt - 1
                if SetPosition then SetPosition(__psycoop_fx_beam[key], x, y + 75, z) end
                if SetOrientation then SetOrientation(__psycoop_fx_beam[key], rx, ry, rz) end
                __psycoop_set_ent_visible(__psycoop_fx_beam[key], 1)
            else
                __psycoop_set_ent_visible(__psycoop_fx_beam[key], 0)
            end
        end

        -- 4. Invisibility transparency + Pyrokinesis / Confusion / TK / Clairvoyance / PSI Blast casting auras
        local want_invis = 0
        if strfind(a, "invisibility", 1, 1) or strfind(a, "invis", 1, 1) or (hb and hb(f, 8) == 1) then want_invis = 1 end
        if (__psycoop_fx_invis[key] or 0) ~= want_invis then
            __psycoop_fx_invis[key] = want_invis
            if SetEntityAlpha then
                if want_invis == 1 then SetEntityAlpha(actor, 0.25) else SetEntityAlpha(actor, 1.0) end
            end
            if __psycoop_burst_fx then
                __psycoop_burst_fx('Global.Effects.invisibilityShockwaveFX', x, y + 70, z, ry)
            end
        end
        if isSeeker ~= 1 and SetEntityAuraColor then
            if strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1) or (hb and hb(f, 2) == 1) then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 1.0, 0.42, 0.08, 1.0)
                __psycoop_fx_aura_ticks[key] = 20
            elseif strfind(a, "confusion", 1, 1) or strfind(a, "confuse", 1, 1) or (hb and hb(f, 128) == 1) then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 0.78, 0.22, 1.0, 1.0)
                __psycoop_fx_aura_ticks[key] = 20
            elseif strfind(a, "tk", 1, 1) or strfind(a, "telekinesis", 1, 1) or strfind(a, "throw", 1, 1) or (hb and hb(f, 4) == 1) then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 0.18, 0.95, 0.72, 1.0)
                __psycoop_fx_aura_ticks[key] = 18
            elseif strfind(a, "clairvoyance", 1, 1) or strfind(a, "clair", 1, 1) or (hb and hb(f, 16) == 1) then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 0.25, 0.45, 1.0, 1.0)
                __psycoop_fx_aura_ticks[key] = 20
            elseif strfind(a, "shield", 1, 1) or strfind(a, "reflect", 1, 1) or (hb and hb(f, 64) == 1) then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 0.20, 0.85, 1.0, 1.0)
                __psycoop_fx_aura_ticks[key] = 14
            elseif strfind(a, "psiblast", 1, 1) or (hb and hb(f, 1) == 1) then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 1.0, 0.85, 0.20, 1.0)
                __psycoop_fx_aura_ticks[key] = 12
            elseif strfind(a, "damage", 1, 1) or strfind(a, "flinch", 1, 1) or strfind(a, "hurt", 1, 1) or (hb and hb(f, 8192) == 1) then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 1.0, 0.16, 0.16, 1.0)
                __psycoop_fx_aura_ticks[key] = 10
            elseif hb and hb(f, 16384) == 1 then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(actor, 0.30, 0.95, 1.0, 1.0)
                __psycoop_fx_aura_ticks[key] = 20
            else
                local at = __psycoop_fx_aura_ticks[key] or 0
                if at > 0 then
                    __psycoop_fx_aura_ticks[key] = at - 1
                    if at == 1 then
                        SetEntityAuraColor(actor, 0.0, 0.0, 0.0, 0.0)
                    end
                end
            end
        end
        if __psycoop_sync_actor_particles then
            __psycoop_sync_actor_particles(key, actor, x, y, z, rx, ry, rz, a, seq, f)
        end
    end

    -- Host / Area-Host NPC & Enemy Movement + Animation Sync
    function __psycoop_is_syncable_npc(ent)
        if not ent or type(ent) ~= "table" then return 0 end
        if ent == (Global and Global.player) or ent == __psycoop_local_avatar then return 0 end
        local ename = ent.Name
        if type(ename) ~= "string" or ename == "" then return 0 end
        if not strlower or not strfind then return 0 end
        local n = strlower(ename)
        if n == "dart" or n == "global" or strfind(n, "psycoop", 1, 1)
           or strfind(n, "thoughtbubble", 1, 1) or strfind(n, "meleearm", 1, 1)
           or strfind(n, "knapsack", 1, 1) or strfind(n, "figment", 1, 1)
           or strfind(n, "cobweb", 1, 1) or strfind(n, "arrowhead", 1, 1)
           or strfind(n, "psicard", 1, 1) or strfind(n, "baggage", 1, 1)
           or strfind(n, "vault", 1, 1) or strfind(n, "fx", 1, 1)
           or strfind(n, "camera", 1, 1) or strfind(n, "trigger", 1, 1)
           or strfind(n, "emitter", 1, 1) or strfind(n, "spline", 1, 1) then
            return 0
        end
        local et = strlower(ent.Type or "")
        if strfind(et, "collectibles.", 1, 1) or strfind(et, "effects.", 1, 1)
           or strfind(et, "triggers.", 1, 1) or strfind(et, "ui.", 1, 1)
           or strfind(et, "props.", 1, 1) or strfind(et, "cutscenes.", 1, 1) then
            return 0
        end
        if EntityHasSkeleton and EntityHasSkeleton(ent) ~= 1 then return 0 end
        if IsDead and IsDead(ent) == 1 then return 0 end
        return 1
    end

    function __psycoop_npc_collect_cb(ent)
        if __psycoop_is_syncable_npc(ent) == 1 then
            __psycoop_npc_tracked[ent.Name] = ent
        end
    end

    function __psycoop_poll_npcs()
        __psycoop_npc_states_csv = ""
        if not Global or not Global.player or not GetPosition or not GetOrientation then return end
        if Global.cutsceneScript and Global.cutsceneScript.cutscenePlaying == 1 then return end
        local lvl = __psycoop_level or ""
        if lvl == "" then return end
        if __psycoop_npc_cache_lvl ~= lvl then
            __psycoop_npc_cache_lvl = lvl
            __psycoop_npc_tracked = {}
            __psycoop_npc_last_host = {}
            __psycoop_npc_last_client_anim = {}
            __psycoop_npc_anim_paths = {}
            __psycoop_npc_cache = {}
            __psycoop_npc_scan_ticks = 0
        end
        __psycoop_npc_scan_ticks = __psycoop_npc_scan_ticks + 1
        if ForEachEntityInRadius and (__psycoop_npc_scan_ticks == 1 or __psycoop_npc_scan_ticks >= 6) then
            __psycoop_npc_scan_ticks = 1
            __psycoop_npc_tracked = {}
            local px, py, pz = GetPosition(Global.player)
            if px then
                ForEachEntityInRadius(px, py, pz, 4500, __psycoop_npc_collect_cb)
            end
        end
        __psycoop_npc_resync_ticks = __psycoop_npc_resync_ticks + 1
        local force_all = 0
        if __psycoop_npc_resync_ticks >= 20 then
            __psycoop_npc_resync_ticks = 0
            force_all = 1
        end
        local emitted = 0
        local pass = 1
        while pass <= 2 and emitted < 24 do
            local k, ent = next(__psycoop_npc_tracked, nil)
            while k ~= nil and emitted < 24 do
                local is_en = (__psycoop_is_combat_enemy and __psycoop_is_combat_enemy(ent) == 1) and 1 or 0
                local is_vis = 1
                if GetEntityFlag and ENTITY_VISIBLE and GetEntityFlag(ent, ENTITY_VISIBLE) == 0 then is_vis = 0 end
                if is_vis == 1 and ((pass == 1 and is_en == 1) or (pass == 2 and is_en == 0)) and ent and (not IsDead or IsDead(ent) ~= 1) then
                    local x, y, z = GetPosition(ent)
                    local rx, ry, rz = GetOrientation(ent)
                    if x and ry then
                        local anim = ""
                        local cur_live = GetCurrentAnimName and (GetCurrentAnimName(ent) or "") or ""
                        local cached = (__psycoop_npc_anim_paths and type(__psycoop_npc_anim_paths[k]) == "string") and __psycoop_npc_anim_paths[k] or ""
                        if cached ~= "" and (cur_live == "" or (strfind and strlower and strfind(strlower(cached), strlower(cur_live), 1, 1))) then
                            anim = cached
                        else
                            anim = cur_live
                        end
                        local prev = __psycoop_npc_last_host[k]
                        local changed = force_all
                        if type(prev) ~= "table" then
                            changed = 1
                        else
                            local dx = x - prev.x
                            local dy = y - prev.y
                            local dz = z - prev.z
                            local dry = ry - prev.ry
                            if dry < 0 then dry = -dry end
                            if (dx * dx + dy * dy + dz * dz) > 4.0 or dry > 4.0 or prev.anim ~= anim then
                                changed = 1
)lua"
R"lua(                            end
                        end
                        if changed == 1 then
                            __psycoop_npc_last_host[k] = {x = x, y = y, z = z, ry = ry, anim = anim}
                            local line = __psycoop_clean_field(k) .. "|" .. x .. "|" .. y .. "|" .. z .. "|" .. ry .. "|" .. __psycoop_clean_field(anim)
                            if __psycoop_npc_states_csv == "" then
                                __psycoop_npc_states_csv = line
                            else
                                __psycoop_npc_states_csv = __psycoop_npc_states_csv .. "\n" .. line
                            end
                            emitted = emitted + 1
                        end
                    end
                end
                k, ent = next(__psycoop_npc_tracked, k)
            end
            pass = pass + 1
        end
    end

    function __psycoop_apply_npc_state(name, x, y, z, ry, anim)
        if not name or name == "" or not FindScriptObject then return end
        if Global and Global.cutsceneScript and Global.cutsceneScript.cutscenePlaying == 1 then return end
        local lvl = __psycoop_level or ""
        if __psycoop_npc_cache_lvl ~= lvl then
            __psycoop_npc_cache_lvl = lvl
            __psycoop_npc_cache = {}
            __psycoop_npc_targets = {}
            __psycoop_npc_last_host = {}
            __psycoop_npc_last_client_anim = {}
        end
        if not __psycoop_npc_targets then __psycoop_npc_targets = {} end
        local ent = __psycoop_npc_cache[name]
        if not ent or (IsDead and IsDead(ent) == 1) then
            ent = FindScriptObject(name)
            if (not ent) and __psycoop_ensure_npc_proxy then ent = __psycoop_ensure_npc_proxy(name) end
            if not ent then return end
            if ent == (Global and Global.player) or ent == __psycoop_local_avatar then return end
            __psycoop_npc_cache[name] = ent
        end
        __psycoop_set_ent_visible(ent, 1)
        if SetEntityAlpha then SetEntityAlpha(ent, 1, 0) end
        if SetEntityFlag and ENTITY_ALWAYS_POSE then SetEntityFlag(ent, ENTITY_ALWAYS_POSE, 1) end
        __psycoop_npc_targets[name] = {ent = ent, x = x, y = y, z = z, ry = ry, ttl = 45}
        if GetPosition and SetPosition then
            local cx, cy, cz = GetPosition(ent)
            if cx then
                local dx = x - cx
                local dy = y - cy
                local dz = z - cz
                local dist2 = dx * dx + dy * dy + dz * dz
                if dist2 > 62500.0 then
                    SetPosition(ent, x, y, z)
                elseif dist2 > 1.0 then
                    SetPosition(ent, cx + dx * 0.55, cy + dy * 0.55, cz + dz * 0.55)
                end
            else
                SetPosition(ent, x, y, z)
            end
        elseif SetPosition then
            SetPosition(ent, x, y, z)
        end
        if SetOrientation then SetOrientation(ent, 0, ry, 0) end
        if SetVelocity then SetVelocity(ent, 0, 0, 0) end
        if anim and anim ~= "" and LoadAnim then
            local prev = __psycoop_npc_last_client_anim[name]
            if not prev or prev ~= anim then
                if strfind and strfind(anim, "/", 1, 1) then
                    if LoadAnim(ent, anim, 0.1, 1) then
                        __psycoop_npc_last_client_anim[name] = anim
                    end
                end
            end
        end
        if __psycoop_client_check_boss_attack then
            __psycoop_client_check_boss_attack(ent, name, x, y, z, anim)
        end
    end
)lua";

constexpr const char* kSharedLuaHelperChunk2 = R"lua(
    function __psycoop_tick_client_npcs()
        if __psycoop_is_area_host == 1 or __psycoop_in_cutscene == 1 then return end
        if not __psycoop_npc_targets or not SetPosition then return end
        local k, t = next(__psycoop_npc_targets, nil)
        while k ~= nil do
            local ent = t and t.ent
            if (not t) or (not ent) or (IsDead and IsDead(ent) == 1) or (t.ttl or 0) <= 0 then
                __psycoop_npc_targets[k] = nil
                if __psycoop_npc_proxies and __psycoop_npc_proxies[k] then
                    if KillScript and (not IsDead or IsDead(__psycoop_npc_proxies[k]) ~= 1) then
                        KillScript(__psycoop_npc_proxies[k])
                    end
                    __psycoop_npc_proxies[k] = nil
                    if __psycoop_npc_cache then __psycoop_npc_cache[k] = nil end
                    if __psycoop_npc_last_client_anim then __psycoop_npc_last_client_anim[k] = nil end
                end
            else
                t.ttl = t.ttl - 1
                __psycoop_set_ent_visible(ent, 1)
                if GetPosition then
                    local cx, cy, cz = GetPosition(ent)
                    if cx then
                        local dx = t.x - cx
                        local dy = t.y - cy
                        local dz = t.z - cz
                        local d2 = dx * dx + dy * dy + dz * dz
                        if d2 > 62500.0 then
                            SetPosition(ent, t.x, t.y, t.z)
                        elseif d2 > 0.5 then
                            SetPosition(ent, cx + dx * 0.55, cy + dy * 0.55, cz + dz * 0.55)
                        end
                    end
                else
                    SetPosition(ent, t.x, t.y, t.z)
                end
                if SetOrientation then SetOrientation(ent, 0, t.ry, 0) end
                if SetVelocity then SetVelocity(ent, 0, 0, 0) end
            end
            k, t = next(__psycoop_npc_targets, k)
        end
    end

    function __psycoop_load_raz_anim_smart(ent, animSpec)
        if not ent or not animSpec or animSpec == "" or not LoadAnim then return nil end
        local base = animSpec
        if strfind and strsub then
            local hp = strfind(animSpec, "#", 1, 1)
            if hp then base = strsub(animSpec, 1, hp - 1) end
        end
        if base == "" then return nil end
        local blend = 0.1
        local loopFlag = 1
        if __psycoop_is_oneshot_anim(base) == 1 then
            blend = 0.04
            loopFlag = 0
        end
        -- When GetCurrentAnimName() returns a bare filename (e.g. "standstill.jan"), prefix anims/dartnew/ first!
        if strfind and not strfind(base, "/", 1, 1) then
            if LoadAnim(ent, 'anims/dartnew/' .. base, blend, loopFlag) then return 1 end
            if LoadAnim(ent, 'anims/dartnew/melee/' .. base, blend, loopFlag) then return 1 end
            if LoadAnim(ent, 'anims/dartnew/meleearms/' .. base, blend, loopFlag) then return 1 end
            if LoadAnim(ent, 'anims/dartnew/psi_powers/' .. base, blend, loopFlag) then return 1 end
            return nil
        end
        if LoadAnim(ent, base, blend, loopFlag) then return 1 end
        -- Fallback: try stripped basename under dartnew subdirectories
        local bare = base
        if strfind and strsub then
            local p = strfind(bare, "/", 1, 1)
            while p do
                bare = strsub(bare, p + 1)
                p = strfind(bare, "/", 1, 1)
            end
        end
        if bare ~= "" and bare ~= base then
            if LoadAnim(ent, 'anims/dartnew/melee/' .. bare, blend, loopFlag) then return 1 end
            if LoadAnim(ent, 'anims/dartnew/meleearms/' .. bare, blend, loopFlag) then return 1 end
            if LoadAnim(ent, 'anims/dartnew/psi_powers/' .. bare, blend, loopFlag) then return 1 end
            if LoadAnim(ent, 'anims/dartnew/' .. bare, blend, loopFlag) then return 1 end
        end
        return nil
    end

    -- Safe local playable character swap:
    -- Never calls LoadNewPlayerMesh() on NPC meshes (EPlayerEntity::SetupMesh requires
    -- DartNew hatRoot_1 / PackRootJ_1 skeletons and crashes on NPCs). Instead, spawns a
    -- physics-disabled visual avatar carrying the real character .plb (when packed in the
    -- current level) and hides Raz's mesh, or falls back to a signature color tint on Raz.
    -- Intercepts Global.player's native Raz jump, fall, death, and hurt vocalizations so
    -- non-Raz characters (Lili, Dogen, Sasha, Milla, Ford, Coach, Boyd, Bobby, Censor) NEVER
    -- play Raz's voice and instead play their own verified voice/action cues on every action.
    function __psycoop_hook_player_vocals(isRaz)
        if not Global or not Global.player then return end
        local p = Global.player
        __psycoop_local_is_raz = (isRaz == 1) and 1 or 0
        if p.__psycoop_vocal_hooks_installed ~= 1 then
            p.__psycoop_vocal_hooks_installed = 1
            p.__psycoop_orig_jump_handle = p.rJumpSoundHandle
            p.__psycoop_orig_fall_sound = p.holyShiteFallSound
            p.__psycoop_orig_death_cry = p.dartDeathCry
            if p.onJumpSound then
                p.__psycoop_orig_on_jump_sound = p.onJumpSound
                p.onJumpSound = function(self, a1, a2)
                    if __psycoop_local_is_raz == 0 then
                        __psycoop_local_jump_hook_fired = 1
                        if __psycoop_local_sfx_cd == 0 and __psycoop_local_sfx_jump and __psycoop_local_sfx_jump ~= "" then
                            __psycoop_play_random_sfx(__psycoop_local_sfx_jump)
                            __psycoop_local_sfx_cd = 14
                        end
                        return
                    end
                    if self and self.__psycoop_orig_on_jump_sound then
                        return self.__psycoop_orig_on_jump_sound(self, a1, a2)
                    end
                end
            end
            if p.sayLine then
                p.__psycoop_orig_say_line = p.sayLine
                p.sayLine = function(self, line, a2, a3, a4, a5)
                    if __psycoop_local_is_raz == 0 and line and strfind and (not type or type(line) == "string") then
                        local u = strupper and strupper(line) or line
                        if strfind(u, "GLRA04", 1, 1) or strfind(u, "GLRA05", 1, 1) or strfind(u, "GLRA080RA", 1, 1) then
                            if __psycoop_local_sfx_hurt and __psycoop_local_sfx_hurt ~= "" then
                                __psycoop_play_random_sfx(__psycoop_local_sfx_hurt)
                            end
                            return
                        end
                    end
                    if self and self.__psycoop_orig_say_line then
                        return self.__psycoop_orig_say_line(self, line, a2, a3, a4, a5)
                    end
                end
            end
        end
        if __psycoop_local_is_raz == 1 then
            if p.__psycoop_orig_jump_handle ~= nil then p.rJumpSoundHandle = p.__psycoop_orig_jump_handle end
            if p.__psycoop_orig_fall_sound ~= nil then p.holyShiteFallSound = p.__psycoop_orig_fall_sound end
            if p.__psycoop_orig_death_cry ~= nil then p.dartDeathCry = p.__psycoop_orig_death_cry end
        else
            if LoadSound then
                local sil = __psycoop_sfx_cache["Silence"]
                if sil == nil then
                    sil = LoadSound("Silence")
                    if sil and sil ~= 0 then __psycoop_sfx_cache["Silence"] = sil end
                end
                if sil and sil ~= 0 then p.rJumpSoundHandle = sil end
            end
            p.holyShiteFallSound = "Silence"
            p.dartDeathCry = "Silence"
        end
    end

    function __psycoop_set_local_char(meshPath, fallbackMeshPath, usesRazRig, r, g, b, idleAnim, moveAnim, jumpAnim, fallbackIdleAnim, actionAnim, jumpSfx, attackSfx, visualScale)
        __psycoop_local_char_applied = 0
        if not Global or not Global.player then return end
        if __psycoop_lift_now then __psycoop_lift_now["local"] = nil end
        __psycoop_local_sfx_jump = jumpSfx or ""
        __psycoop_local_sfx_attack = attackSfx or ""
        __psycoop_local_sfx_cd = 0
        __psycoop_local_was_jumping = 0
        __psycoop_local_jump_hook_fired = 0
        __psycoop_hook_player_vocals(usesRazRig)
        __psycoop_cleanup_actor_fx("local")
        if __psycoop_local_avatar then
            __psycoop_safe_kill(__psycoop_local_avatar)
            __psycoop_local_avatar = nil
            __psycoop_local_avatar_raz_rig = 0
            __psycoop_local_avatar_anim = ""
            __psycoop_local_avatar_idle_anim = ""
            __psycoop_local_avatar_move_anim = ""
            __psycoop_local_avatar_jump_anim = ""
            __psycoop_local_avatar_action_anim = ""
            __psycoop_local_avatar_action_seq = ""
        end

        if usesRazRig == 1 and meshPath == 'characters/dartnew.plb' then
            __psycoop_set_ent_visible(Global.player, 1)
            if SetEntityColor then SetEntityColor(Global.player, r, g, b) end
            __psycoop_local_char_applied = 1
            return
        end

        if SpawnScript and LoadMesh and meshPath and meshPath ~= "" then
            local avatar = SpawnScript('Global.OtherEntities.Mover', 'PsyCoopLocalAvatar')
            if not avatar then
                avatar = SpawnScript('Global.Props.Geometry', 'PsyCoopLocalAvatar')
            end
            if avatar then
                __psycoop_make_visual_only(avatar)
                local loaded_path = nil
                if LoadMesh(avatar, meshPath) then
                    loaded_path = meshPath
                elseif fallbackMeshPath and fallbackMeshPath ~= "" and LoadMesh(avatar, fallbackMeshPath) then
                    loaded_path = fallbackMeshPath
                end
                if loaded_path then
                    __psycoop_make_visual_only(avatar)
                    __psycoop_local_avatar_raz_rig = usesRazRig
                    __psycoop_local_avatar_anim = ""
                    __psycoop_local_avatar_idle_anim = idleAnim or ""
                    __psycoop_local_avatar_move_anim = moveAnim or ""
                    __psycoop_local_avatar_jump_anim = jumpAnim or ""
                    __psycoop_local_avatar_action_anim = actionAnim or ""
                    __psycoop_local_avatar_action_seq = ""
                    if usesRazRig == 1 then
                        if AttachKnapsackToPlayer then AttachKnapsackToPlayer(avatar) end
                        if LoadAnim then LoadAnim(avatar, 'anims/dartnew/standstill.jan', 0.0, 1) end
                    elseif LoadAnim then
                        if idleAnim and idleAnim ~= "" and LoadAnim(avatar, idleAnim, 0.1, 1) then
                            __psycoop_local_avatar_anim = idleAnim
                        elseif fallbackIdleAnim and fallbackIdleAnim ~= "" and LoadAnim(avatar, fallbackIdleAnim, 0.1, 1) then
                            __psycoop_local_avatar_anim = fallbackIdleAnim
                            __psycoop_local_avatar_idle_anim = fallbackIdleAnim
                        end
                    end
                    __psycoop_set_ent_visible(Global.player, 0)
                    __psycoop_local_avatar = avatar
                    __psycoop_local_visual_scale = (loaded_path == meshPath and visualScale) or 1.0
                    __psycoop_local_char_applied = 1
                    if __psycoop_apply_player_scale then __psycoop_apply_player_scale() end
                    if SetEntityAnimSpeedScale and (__psycoop_player_speed_pct or 100) ~= 100 then
                        local asc = (__psycoop_player_speed_pct or 100) / 100.0
                        SetEntityAnimSpeedScale(avatar, asc)
                    end
                    if GamePrint then GamePrint('[multiplayer] Local avatar loaded: ' .. loaded_path) end
                    return
                else
                    if KillScript then KillScript(avatar) end
                end
            end
        end

        -- Fallback when .plb isn't available: keep full animated Raz with signature tint and Raz vocals
        __psycoop_hook_player_vocals(1)
        __psycoop_set_ent_visible(Global.player, 1)
        if SetEntityColor then SetEntityColor(Global.player, r, g, b) end
        __psycoop_local_char_applied = 1
        if GamePrint then GamePrint('[multiplayer] Local character using tinted Raz fallback for ' .. meshPath) end
    end

    function __psycoop_tick_spawn_offset(p)
        if not __psycoop_pending_spawn_slot or __psycoop_pending_spawn_slot <= 0 then return end
        if Global.cutsceneScript and Global.cutsceneScript.cutscenePlaying == 1 then return end
        if __psycoop_spawn_delay and __psycoop_spawn_delay > 0 then
            __psycoop_spawn_delay = __psycoop_spawn_delay - 1
            return
        end
        if not GetPosition or not SetPosition then return end
        local x, y, z = GetPosition(p)
        if not x or (x == 0 and y == 0 and z == 0) then return end
        local fx, fy, fz = 0, 0, 1
        if GetEntityForwardVector then
            local gx, gy, gz = GetEntityForwardVector(p)
            if gx and (gx ~= 0 or gz ~= 0) then fx, fz = gx, gz end
        end
        local slot = __psycoop_pending_spawn_slot
        local parity = slot
        while parity > 2 do parity = parity - 2 end
        local side_sign = 1
        if parity == 2 then side_sign = -1 end
        local row = 1
        local rem = slot
        while rem > 2 do
            rem = rem - 2
            row = row + 1
        end
        local dist_fwd = 160 + (row - 1) * 90
        local dist_side = side_sign * 110
        local sx, sz = fz, -fx
        SetPosition(p, x + fx * dist_fwd + sx * dist_side, y + 15, z + fz * dist_fwd + sz * dist_side)
        if GetOrientation and SetOrientation then
            local rx, ry, rz = GetOrientation(p)
            if ry then
                local ny = ry + 180
                if ny >= 360 then ny = ny - 360 end
)lua"
R"lua(                SetOrientation(p, rx, ny, rz)
            end
        end
        if SetVelocity then SetVelocity(p, 0, 0, 0) end
        __psycoop_pending_spawn_slot = 0
        if GamePrint then GamePrint('[multiplayer] Applied co-op formation spawn offset for slot #' .. slot) end
    end

    function __psycoop_set_local_char_extra(hurtAnim, emoteAnim, landAnim, landSfx, hurtSfx, djumpSfx, voiceBanks)
        __psycoop_local_avatar_hurt_anim = hurtAnim or ""
        __psycoop_local_avatar_emote_anim = emoteAnim or ""
        __psycoop_local_avatar_land_anim = landAnim or ""
        __psycoop_local_sfx_land = landSfx or ""
        __psycoop_local_sfx_hurt = hurtSfx or ""
        __psycoop_local_sfx_djump = djumpSfx or ""
        __psycoop_local_avatar_djump_seq = ""
        __psycoop_local_emote_ticks = 0
        __psycoop_local_emote_active = 0
        __psycoop_local_emote_grace = 0
        __psycoop_local_emote_override = nil
        __psycoop_local_voice_banks = voiceBanks or ""
        if voiceBanks and voiceBanks ~= "" then
            __psycoop_preload_voice_banks(voiceBanks, 2)
        end
    end

    function __psycoop_set_puppet_extra(id, hurtAnim, emoteAnim, landAnim, landSfx, hurtSfx, djumpSfx, voiceBanks)
        __psycoop_puppet_hurt_anim[id] = hurtAnim or ""
        __psycoop_puppet_emote_anim[id] = emoteAnim or ""
        __psycoop_puppet_land_anim[id] = landAnim or ""
        __psycoop_puppet_sfx_land[id] = landSfx or ""
        __psycoop_puppet_sfx_hurt[id] = hurtSfx or ""
        __psycoop_puppet_sfx_djump[id] = djumpSfx or ""
        __psycoop_puppet_djump_seq[id] = ""
        __psycoop_puppet_emote_ticks[id] = 0
        if __psycoop_puppet_emote_override then __psycoop_puppet_emote_override[id] = nil end
        if voiceBanks and voiceBanks ~= "" then
            __psycoop_preload_voice_banks(voiceBanks, 2)
        end
    end
)lua";

constexpr const char* kSharedLuaHelperChunk2b = R"lua(
    function __psycoop_update_local_avatar()
        if not LoadAnim then return end
        if __psycoop_in_cutscene == 1 and __psycoop_cutscene_character ~= 1 then return end
        local dx = __psycoop_px - __psycoop_prev_px
        local dy = __psycoop_py - __psycoop_prev_py
        local dz = __psycoop_pz - __psycoop_prev_pz
        local hp_drop = (__psycoop_local_prev_hp ~= nil and __psycoop_hp ~= nil and __psycoop_hp < __psycoop_local_prev_hp)
        __psycoop_local_prev_hp = __psycoop_hp
        local hurting = (__psycoop_is_hurt_anim(__psycoop_anim) == 1) or hp_drop
        local acting = (__psycoop_is_combat_or_psi_anim(__psycoop_anim) == 1)
        local jump_anim = (__psycoop_is_jump_anim(__psycoop_anim) == 1)
        local jump_takeoff = jump_anim or (__psycoop_anim == "" and dy > 24.0)
        local jumping = jump_takeoff or (__psycoop_anim == "" and dy < -30.0)
        local moving = (__psycoop_is_moving_anim(__psycoop_anim) == 1) or ((dx * dx + dz * dz) > 4.0)
        if (__psycoop_local_emote_active or 0) == 1 then
            if (__psycoop_local_emote_grace or 0) > 0 then
                __psycoop_local_emote_grace = __psycoop_local_emote_grace - 1
            end
            if (__psycoop_local_emote_ticks or 0) > 0 then
                __psycoop_local_emote_ticks = __psycoop_local_emote_ticks - 1
            end
            local em_tgt = __psycoop_local_avatar or (Global and Global.player)
            if (__psycoop_local_emote_grace or 0) <= 0 then
                if moving or jumping or acting or hurting then
                    __psycoop_local_emote_active = 0
                    __psycoop_local_emote_ticks = 0
                elseif IsSkelAnimDone and em_tgt and IsSkelAnimDone(em_tgt) == 1 then
                    __psycoop_local_emote_active = 0
                    __psycoop_local_emote_ticks = 0
                elseif (__psycoop_local_emote_ticks or 0) <= 0 then
                    __psycoop_local_emote_active = 0
                end
            end
        end
        if not __psycoop_local_avatar then return end
        if __psycoop_local_avatar_raz_rig == 1 then
            if (__psycoop_local_emote_active or 0) == 1 then
                local em = __psycoop_local_emote_override or ""
                if em ~= "" and em ~= __psycoop_local_avatar_anim then
                    LoadAnim(__psycoop_local_avatar, em, 0.10, 0)
                    __psycoop_local_avatar_anim = em
                end
                return
            end
            if __psycoop_anim ~= "" and __psycoop_anim ~= __psycoop_local_avatar_anim then
                __psycoop_load_raz_anim_smart(__psycoop_local_avatar, __psycoop_anim)
                __psycoop_local_avatar_anim = __psycoop_anim
            end
            return
        end
        local lev_ball = (__psycoop_is_levitate_ball_anim(__psycoop_anim) == 1)
        local landing_anim = (__psycoop_is_land_anim(__psycoop_anim) == 1)
        local ball_moving = lev_ball and (((dx * dx + dz * dz) > 0.5) or (__psycoop_is_moving_anim(__psycoop_anim) == 1))
        local aseq = __psycoop_anim_seq_tag(__psycoop_anim)
        local asig = __psycoop_anim or ""
        local target_anim = __psycoop_local_avatar_idle_anim
        local target_loop = 1
        local want_retrigger = 0
        if __psycoop_local_sfx_cd > 0 then
            __psycoop_local_sfx_cd = __psycoop_local_sfx_cd - 1
        end
        local is_new_aseq = (aseq ~= "" and aseq ~= __psycoop_local_avatar_action_seq)
        -- Note: Global.player (hidden Raz) still runs native engine scripts that already play
        -- DoubleJumpBubble, FS_*_Land, PsiBlast, FireBlast, TK_Grab, MeleePalmBomb, and spawn
        -- Raz's native fist/bubble/beam FX. Only play character-unique non-Raz vocal/jump cues
        -- once per distinct action signature so non-Raz characters never double-play or repeat SFX.
        if hurting then
            if __psycoop_local_sfx_cd == 0 and (hp_drop or (asig ~= "" and asig ~= __psycoop_local_last_act_sig)) and __psycoop_local_sfx_hurt ~= "" then
                if asig ~= "" then __psycoop_local_last_act_sig = asig end
                __psycoop_play_random_sfx(__psycoop_local_sfx_hurt)
                __psycoop_local_sfx_cd = 18
            end
            if __psycoop_local_avatar_hurt_anim ~= "" then
                target_anim = __psycoop_local_avatar_hurt_anim
                target_loop = 0
                if is_new_aseq or hp_drop then
                    want_retrigger = 1
                end
            end
            if is_new_aseq then __psycoop_local_avatar_action_seq = aseq end
        elseif acting then
            if __psycoop_local_sfx_cd == 0 and asig ~= "" and asig ~= __psycoop_local_last_act_sig and __psycoop_local_sfx_attack ~= "" then
                __psycoop_local_last_act_sig = asig
                __psycoop_play_random_sfx(__psycoop_local_sfx_attack)
                __psycoop_local_sfx_cd = 14
            end
            if __psycoop_local_avatar_action_anim ~= "" then
                target_anim = __psycoop_local_avatar_action_anim
                target_loop = 0
                if is_new_aseq then
                    want_retrigger = 1
                end
            end
            if is_new_aseq then __psycoop_local_avatar_action_seq = aseq end
        elseif lev_ball and not jump_anim then
            if (ball_moving or ((dx * dx + dz * dz) > 0.25)) and __psycoop_local_avatar_move_anim ~= "" then
                target_anim = __psycoop_local_avatar_move_anim
            end
        elseif jumping then
            if jump_takeoff and __psycoop_local_was_jumping == 0 and __psycoop_local_jump_hook_fired == 0 and __psycoop_local_sfx_cd == 0 and __psycoop_local_sfx_jump ~= "" then
                __psycoop_play_random_sfx(__psycoop_local_sfx_jump)
                __psycoop_local_sfx_cd = 16
            end
            if __psycoop_local_avatar_jump_anim ~= "" then target_anim = __psycoop_local_avatar_jump_anim
            elseif __psycoop_local_avatar_move_anim ~= "" then target_anim = __psycoop_local_avatar_move_anim end
        elseif __psycoop_local_was_jumping == 1 or landing_anim then
            if __psycoop_local_was_jumping == 1 and __psycoop_local_sfx_cd <= 6 and __psycoop_local_sfx_land ~= "" then
                __psycoop_play_random_sfx(__psycoop_local_sfx_land)
                __psycoop_local_sfx_cd = 10
            end
            if __psycoop_local_avatar_land_anim ~= "" then
                target_anim = __psycoop_local_avatar_land_anim
                target_loop = 0
            elseif moving and __psycoop_local_avatar_move_anim ~= "" then
                target_anim = __psycoop_local_avatar_move_anim
            end
        elseif (__psycoop_local_emote_active or 0) == 1 and ((__psycoop_local_emote_override or "") ~= "" or __psycoop_local_avatar_emote_anim ~= "") then
            target_anim = ((__psycoop_local_emote_override or "") ~= "") and __psycoop_local_emote_override or __psycoop_local_avatar_emote_anim
            target_loop = 0
        elseif moving then
            if __psycoop_local_avatar_move_anim ~= "" then target_anim = __psycoop_local_avatar_move_anim end
        end
        if not hurting and not acting then
            __psycoop_local_last_act_sig = ""
        end
        if jumping then
            __psycoop_local_was_jumping = 1
        else
            __psycoop_local_was_jumping = 0
            __psycoop_local_jump_hook_fired = 0
            __psycoop_local_avatar_djump_seq = ""
        end
        if target_anim ~= "" and (target_anim ~= __psycoop_local_avatar_anim or want_retrigger == 1) then
            if LoadAnim(__psycoop_local_avatar, target_anim, 0.08, target_loop) then
                __psycoop_local_avatar_anim = target_anim
            elseif target_anim == __psycoop_local_avatar_action_anim then
                __psycoop_local_avatar_action_anim = ""
            elseif target_anim == __psycoop_local_avatar_hurt_anim then
                __psycoop_local_avatar_hurt_anim = ""
            elseif target_anim == __psycoop_local_avatar_emote_anim then
                __psycoop_local_avatar_emote_anim = ""
            elseif target_anim == __psycoop_local_avatar_land_anim then
                __psycoop_local_avatar_land_anim = ""
            elseif target_anim == __psycoop_local_avatar_jump_anim then
                __psycoop_local_avatar_jump_anim = ""
            elseif target_anim == __psycoop_local_avatar_move_anim then
                __psycoop_local_avatar_move_anim = ""
            end
        end
    end

    function __psycoop_poll_player_stats(p)
        if p.stats then
            if p.stats.psiHealth then __psycoop_hp = p.stats.psiHealth end
            if (__psycoop_ghost_state or 0) ~= 0 then __psycoop_hp = 0 end
            if p.stats.rank then __psycoop_rank = p.stats.rank end
            if p.stats.arrowheads then __psycoop_arrowheads = p.stats.arrowheads end
            if p.stats.cardsInInv then __psycoop_cards = p.stats.cardsInInv end
            if p.stats.coresInInv then __psycoop_cores = p.stats.coresInInv end
            if p.stats.websInInv then __psycoop_webs = p.stats.websInInv end
        end
        if IsPowerEnabled then
            local mask = 0
            local bitval = 1
            local b = 0
            while b < 8 do
                if IsPowerEnabled(b) == 1 then mask = mask + bitval end
                bitval = bitval * 2
                b = b + 1
            end
            __psycoop_powers = mask
        end
    end

    function __psycoop_poll_local()
        __psycoop_remote_event = 0
        __psycoop_remote_collecting = 0
        __psycoop_install_cutscene_hooks()
        __psycoop_install_world_event_hooks()
        if GetCurrentLevelName then __psycoop_level = GetCurrentLevelName() or "" end
        if __psycoop_level == "" and saved and saved.ST and saved.ST.lastSubLevel then
            __psycoop_level = saved.ST.lastSubLevel
        end
        if __psycoop_level ~= "" then
            if __psycoop_night_base and __psycoop_night_level and __psycoop_level == __psycoop_night_base then
                __psycoop_level = __psycoop_night_level
            elseif __psycoop_night_base and __psycoop_level ~= __psycoop_night_level and
                   __psycoop_level ~= "STMU" and __psycoop_level ~= "MENU" and
                   __psycoop_level ~= "INIT" and __psycoop_level ~= "ST00" then
                __psycoop_night_base = nil
                __psycoop_night_level = nil
            end
            if (__psycoop_level == "CAMA" or __psycoop_level == "CAGP" or __psycoop_level == "CAKC" or
                __psycoop_level == "CABH" or __psycoop_level == "CARE" or __psycoop_level == "CALI") and
               Global and Global.isNight and Global:isNight() == 1 then
                __psycoop_level = __psycoop_level .. "_NIGHT"
            end
        end
        if __psycoop_level ~= __psycoop_prev_level then
            __psycoop_prev_level = __psycoop_level
            __psycoop_level_age = 0
            __psycoop_sfx_cache = {}
            __psycoop_loaded_voice_banks = {}
            __psycoop_last_bank_load_age = -999
            __psycoop_active_voice_snd = nil
            __psycoop_priority_voice_snd = nil
            __psycoop_priority_voice_inst = nil
            __psycoop_priority_voice_ticks = 0
            __psycoop_puppet_voice_snd = {}
            __psycoop_voice_cd_ticks = 0
            __psycoop_last_sfx_cue = ""
            __psycoop_last_sfx_age = -999
            __psycoop_sent_world_events = {}
            __psycoop_local_avatar = nil
            __psycoop_local_emote_ticks = 0
            __psycoop_local_emote_override = nil
            __psycoop_spectating = 0
            __psycoop_cu_entry_done = 0
            __psycoop_reset_scene_hold()
            PsyCoopTweakConstants = nil
            PsyCoopTweakGravityOff = 0
            if (__psycoop_tut_suppress_ticks or 0) > 0 then
                __psycoop_tut_suppress_ticks = 0
                if saved and saved.Global then saved.Global.bDisableTutorialBoxes = 0 end
                if Global and Global.saveGlobal then Global:saveGlobal('bDisableTutorialBoxes', 0) end
            end
            __psycoop_local_was_jumping = 0
            __psycoop_local_jump_hook_fired = 0
            __psycoop_local_sfx_cd = 0
            __psycoop_local_last_act_sig = ""
            __psycoop_last_action_anim = ""
            __psycoop_last_action_ticks = 0
            __psycoop_emote_aura_ticks = 0
            __psycoop_hub_portal_ent = nil
            __psycoop_hub_portal_pos = nil
            __psycoop_in_hub_portal = 0
            __psycoop_world_portal_ents = {}
            __psycoop_world_portal_beams = {}
            __psycoop_npc_targets = {}
            __psycoop_npc_proxies = {}
            __psycoop_npc_cache = {}
            __psycoop_npc_last_client_anim = {}
            __psycoop_puppet_emote_override = {}
            __psycoop_near_portal_slot = -1
            __psycoop_prev_near_portal = -1
            __psycoop_puppets = {}
            __psycoop_puppet_anims = {}
            __psycoop_puppet_seeker = {}
            __psycoop_puppet_callout = {}
            __psycoop_puppet_callout_ticks = {}
            __psycoop_puppet_low_hp = {}
            __psycoop_puppet_was_jumping = {}
            __psycoop_puppet_djump_seq = {}
            __psycoop_puppet_action_seq = {}
            __psycoop_puppet_last_act_seq = {}
            __psycoop_puppet_sfx_cd = {}
            __psycoop_puppet_emote_ticks = {}
            __psycoop_puppet_last_x = {}
            __psycoop_puppet_last_y = {}
            __psycoop_puppet_last_z = {}
            __psycoop_fx_fist = {}
            __psycoop_fx_fist_ticks = {}
            __psycoop_fx_fist_seq = {}
            __psycoop_fx_bubble = {}
            __psycoop_fx_bubble_ticks = {}
            __psycoop_fx_bubble_mode = {}
            __psycoop_fx_bubble_yoff = {}
            __psycoop_fx_beam = {}
            __psycoop_fx_beam_ticks = {}
            __psycoop_fx_beam_seq = {}
            __psycoop_fx_invis = {}
            __psycoop_fx_aura_ticks = {}
            __psycoop_fx_duster = {}
            __psycoop_fx_duster_ticks = {}
            __psycoop_fx_p_cd = {}
            __psycoop_fx_djump = {}
            __psycoop_fx_live = {}
            __psycoop_fx_exp = {}
            __psycoop_fx_pool = {}
            __psycoop_fx_ring = 0
            __psycoop_held_item_ent = nil
            __psycoop_ping_ents = {}
            __psycoop_ping_ticks = {}
            __psycoop_lava_ents = {}
            __psycoop_lava_y = nil
            __psycoop_trail = {}
            __psycoop_ghost_state = 0
            __psycoop_ghost_want = 0
            __psycoop_puppet_ghost = {}
            __psycoop_sky_drop = 0
            __psycoop_sky_drop_ticks = 0
            if __psycoop_reset_boss_combat then __psycoop_reset_boss_combat() end
        else
            __psycoop_level_age = __psycoop_level_age + 1
            if (__psycoop_voice_cd_ticks or 0) > 0 then
                __psycoop_voice_cd_ticks = __psycoop_voice_cd_ticks - 1
            end
            if (__psycoop_priority_voice_ticks or 0) > 0 then
                __psycoop_priority_voice_ticks = __psycoop_priority_voice_ticks - 1
            end
        end
        __psycoop_in_cutscene = (Global and Global.cutsceneScript and Global.cutsceneScript.cutscenePlaying == 1) and 1 or 0
        if __psycoop_local_avatar and IsDead and IsDead(__psycoop_local_avatar) == 1 then
            __psycoop_local_avatar = nil
            if Global and Global.player then
                __psycoop_set_ent_visible(Global.player, 1)
                __psycoop_hook_player_vocals(1)
            end
        end
        __psycoop_draw_hud()
        if Global and Global.player then
            local p = Global.player
            if GetPosition then
                local x, y, z = GetPosition(p)
                if x then
)lua"
R"lua(                    __psycoop_px, __psycoop_py, __psycoop_pz = x, y, z
                    if __psycoop_local_avatar and SetPosition then
                        SetPosition(__psycoop_local_avatar, x, y + __psycoop_ground_lift("local", __psycoop_local_avatar_anim, __psycoop_local_visual_scale), z)
                    end
                end
            end
            if GetOrientation then
                local rx, ry, rz = GetOrientation(p)
                if rx then
                    __psycoop_rx, __psycoop_ry, __psycoop_rz = rx, ry, rz
                    if __psycoop_local_avatar and SetOrientation then
                        -- The in-game menu turns the character you're looking at (__psycoop_brain_menu_turn),
                        -- upright, so it doesn't tip into the curved brain
                        if __psycoop_menu_turning == 1 then
                            local ty = ry + __psycoop_menu_turn
                            if ty >= 360 then ty = ty - 360 end
                            SetOrientation(__psycoop_local_avatar, 0, ty, 0)
                        else
                            SetOrientation(__psycoop_local_avatar, rx, ry, rz)
                        end
                    end
                end
            end
            __psycoop_tick_spawn_offset(p)
            if __psycoop_local_avatar then
                -- Keep the chosen character visible during the brain menu's JumpToDoor cutscene.
                local in_cs = (__psycoop_level ~= "STMU") and (Global.cutsceneScript and Global.cutsceneScript.cutscenePlaying == 1)
                if in_cs and __psycoop_cutscene_character ~= 1 then
                    __psycoop_set_ent_visible(__psycoop_local_avatar, 0)
                    __psycoop_set_ent_visible(p, 1)
                elseif (__psycoop_spectating or 0) ~= 1 then
                    __psycoop_set_ent_visible(__psycoop_local_avatar, 1)
                    __psycoop_set_ent_visible(p, 0)
                    if SetEntityFlag and ENTITY_ALWAYS_POSE then
                        SetEntityFlag(p, ENTITY_ALWAYS_POSE, 1)
                    end
                end
                if SetVelocity then SetVelocity(__psycoop_local_avatar, 0, 0, 0) end
                if __psycoop_tick_held_item then __psycoop_tick_held_item(p) end
            end
            if GetCurrentAnimName then
                local cur_anim = GetCurrentAnimName(p) or ""
                if __psycoop_last_action_ticks > 0 then
                    __psycoop_last_action_ticks = __psycoop_last_action_ticks - 1
                    __psycoop_anim = __psycoop_last_action_anim .. "#" .. __psycoop_action_seq
                else
                    __psycoop_anim = cur_anim
                end
                __psycoop_update_local_avatar()
                if __psycoop_compute_local_fx_flags then
                    __psycoop_compute_local_fx_flags(p, __psycoop_anim)
                end
            end
            if SetEntityAnimSpeedScale and (__psycoop_player_speed_pct or 100) ~= 100 then
                local sc = (__psycoop_player_speed_pct or 100) / 100.0
                if sc < 0.50 then sc = 0.50 elseif sc > 2.50 then sc = 2.50 end
                SetEntityAnimSpeedScale(p, sc)
                if __psycoop_local_avatar then SetEntityAnimSpeedScale(__psycoop_local_avatar, sc) end
            end
            __psycoop_prev_px = __psycoop_px
            __psycoop_prev_py = __psycoop_py
            __psycoop_prev_pz = __psycoop_pz
            __psycoop_poll_player_stats(p)
            if __psycoop_tick_player_collision then __psycoop_tick_player_collision() end
            if __psycoop_tick_client_npcs then __psycoop_tick_client_npcs() end
        end
        if __psycoop_keep_cutscenes == 0 and Global and Global.cutsceneScript then
            local cs = Global.cutsceneScript
            if cs.cutscenePlaying == 1 then
                local active_name = cs.sCurrCutsceneName or cs.sCurrEZSceneName or cs.stateName or ""
                if __psycoop_is_gameplay_transition_cs(active_name) == 0 then
                    if GamePrint and active_name ~= "" and not __psycoop_skipped_cs_log[active_name] then
                        __psycoop_skipped_cs_log[active_name] = 1
                        GamePrint('[multiplayer] Open-world ended active cutscene: ' .. active_name)
                    end
                    __psycoop_ended_scene_ticks = 30
                    if cs.endCutscene then cs:endCutscene()
                    elseif cs.skipCutscene then cs:skipCutscene() end
                end
            end
        end
        __psycoop_tick_scenes()
    end
)lua";

constexpr const char* kSharedLuaHelperChunk3 = R"lua(
    function __psycoop_ensure_puppet(id, meshPath, fallbackMeshPath, usesRazRig, r, g, b, idleAnim, moveAnim, jumpAnim, fallbackIdleAnim, actionAnim, jumpSfx, attackSfx, visualScale)
        __psycoop_puppet_ready = 0
        __psycoop_puppet_sfx_jump[id] = jumpSfx or ""
        __psycoop_puppet_sfx_attack[id] = attackSfx or ""
        __psycoop_puppet_sfx_cd[id] = 0
        __psycoop_puppet_last_act_seq[id] = ""
        __psycoop_puppet_was_jumping[id] = 0
        if __psycoop_puppets[id] and (not IsDead or IsDead(__psycoop_puppets[id]) ~= 1) then
            __psycoop_puppet_ready = 1
            return
        end
        __psycoop_puppets[id] = nil
        if not Global or not Global.player then return end
        if SpawnScript then
            local puppet = SpawnScript('Global.OtherEntities.Mover', 'PsyCoopPuppet_' .. id)
            if not puppet then
                puppet = SpawnScript('Global.Props.Geometry', 'PsyCoopPuppet_' .. id)
            end
            if puppet then
                __psycoop_make_visual_only(puppet)

                local loaded_path = nil
                if LoadMesh and meshPath and meshPath ~= "" then
                    if LoadMesh(puppet, meshPath) then
                        loaded_path = meshPath
                    elseif fallbackMeshPath and fallbackMeshPath ~= "" and LoadMesh(puppet, fallbackMeshPath) then
                        loaded_path = fallbackMeshPath
                    end
                end

                __psycoop_puppet_anims[id] = ""
                __psycoop_puppet_action_seq[id] = ""
                if loaded_path then
                    __psycoop_make_visual_only(puppet)
                    __psycoop_puppet_raz_rig[id] = usesRazRig
                    __psycoop_puppet_idle_anim[id] = idleAnim or ""
                    __psycoop_puppet_move_anim[id] = moveAnim or ""
                    __psycoop_puppet_jump_anim[id] = jumpAnim or ""
                    __psycoop_puppet_action_anim[id] = actionAnim or ""
                    if usesRazRig == 1 then
                        if AttachKnapsackToPlayer then AttachKnapsackToPlayer(puppet) end
                        if LoadAnim then LoadAnim(puppet, 'anims/dartnew/standstill.jan', 0.0, 1) end
                    elseif LoadAnim then
                        if idleAnim and idleAnim ~= "" and LoadAnim(puppet, idleAnim, 0.1, 1) then
                            __psycoop_puppet_anims[id] = idleAnim
                        elseif fallbackIdleAnim and fallbackIdleAnim ~= "" and LoadAnim(puppet, fallbackIdleAnim, 0.1, 1) then
                            __psycoop_puppet_anims[id] = fallbackIdleAnim
                            __psycoop_puppet_idle_anim[id] = fallbackIdleAnim
                        end
                    end
                    if GamePrint then GamePrint('[multiplayer] Spawned puppet #' .. id .. ' with ' .. loaded_path) end
                else
                    -- Fallback when .plb isn't available: common.ppf Raz + signature color tint
                    if LoadMesh then
                        LoadMesh(puppet, 'characters/dartnew.plb')
                    end
                    __psycoop_make_visual_only(puppet)
                    if AttachKnapsackToPlayer then AttachKnapsackToPlayer(puppet) end
                    if LoadAnim then LoadAnim(puppet, 'anims/dartnew/standstill.jan', 0.0, 1) end
                    if SetEntityColor then
                        SetEntityColor(puppet, r, g, b)
                    end
                    __psycoop_puppet_raz_rig[id] = 1
                    __psycoop_puppet_idle_anim[id] = ""
                    __psycoop_puppet_move_anim[id] = ""
                    __psycoop_puppet_jump_anim[id] = ""
                    __psycoop_puppet_sfx_jump[id] = "RazJumpVocals"
                    __psycoop_puppet_sfx_attack[id] = "raz_melee_swipe|raz_melee_big_swing"
                    __psycoop_puppet_sfx_hurt[id] = "raz_melee_hit"
                    __psycoop_puppet_sfx_land[id] = "FS_Dirt_Land"
                    __psycoop_puppet_sfx_djump[id] = "DoubleJumpBubble"
                    if GamePrint then GamePrint('[multiplayer] Spawned puppet #' .. id .. ' with tinted Raz fallback for ' .. meshPath) end
                end

                __psycoop_puppets[id] = puppet
                if __psycoop_lift_now then __psycoop_lift_now[id] = nil end
                __psycoop_puppet_visual_scale[id] = (loaded_path == meshPath and visualScale) or 1.0
                __psycoop_puppet_ready = 1
                if __psycoop_apply_player_scale then __psycoop_apply_player_scale() end
            end
        end
    end

    function __psycoop_set_puppet_name(id, name)
        __psycoop_puppet_names[id] = name
    end

    function __psycoop_set_puppet_low_hp(id, isLow)
        __psycoop_puppet_low_hp[id] = (isLow == 1) and 1 or 0
    end

    function __psycoop_set_puppet_callout(id, text, ticks)
        __psycoop_puppet_callout[id] = text or ""
        __psycoop_puppet_callout_ticks[id] = ticks or 150
    end

    function __psycoop_update_puppet(id, x, y, z, rx, ry, rz, animName, fxFlags)
        local puppet = __psycoop_puppets[id]
        if (not puppet) or (IsDead and IsDead(puppet) == 1) then
            __psycoop_puppets[id] = nil
            __psycoop_puppet_missing = 1
            return
        end
        __psycoop_puppet_missing = 0
        if SetPosition then SetPosition(puppet, x, y + __psycoop_ground_lift(id, __psycoop_puppet_anims[id], __psycoop_puppet_visual_scale[id]), z) end
        if SetOrientation then SetOrientation(puppet, rx, ry, rz) end
        if SetVelocity then SetVelocity(puppet, 0, 0, 0) end
        if LoadAnim then
            if __psycoop_puppet_raz_rig[id] == 1 then
                local r_eticks = __psycoop_puppet_emote_ticks[id] or 0
                local r_eanim = (__psycoop_puppet_emote_override and __psycoop_puppet_emote_override[id]) or ""
                if r_eticks > 0 then
                    r_eticks = r_eticks - 1
                    if __psycoop_is_moving_anim(animName) == 1 or __psycoop_is_jump_anim(animName) == 1 or __psycoop_is_combat_or_psi_anim(animName) == 1 then
                        r_eticks = 0
                    end
                    __psycoop_puppet_emote_ticks[id] = r_eticks
                end
                if r_eticks > 0 and r_eanim ~= "" then
                    if r_eanim ~= __psycoop_puppet_anims[id] then
                        LoadAnim(puppet, r_eanim, 0.10, 1)
                        __psycoop_puppet_anims[id] = r_eanim
                    end
                elseif animName and animName ~= "" and animName ~= __psycoop_puppet_anims[id] then
                    __psycoop_load_raz_anim_smart(puppet, animName)
                    __psycoop_puppet_anims[id] = animName
                end
            else
                local lx = __psycoop_puppet_last_x[id] or x
                local ly = __psycoop_puppet_last_y[id] or y
                local lz = __psycoop_puppet_last_z[id] or z
                local dx = x - lx
                local dy = y - ly
                local dz = z - lz
                local hurting = (__psycoop_is_hurt_anim(animName) == 1)
                local acting = (__psycoop_is_combat_or_psi_anim(animName) == 1)
                local lev_ball = (__psycoop_is_levitate_ball_anim(animName) == 1)
                local landing_anim = (__psycoop_is_land_anim(animName) == 1)
                local is_jump_anim = (__psycoop_is_jump_anim(animName) == 1)
                local jumping = is_jump_anim or ((not animName or animName == "") and (dy > 24.0 or dy < -30.0))
                local moving = (__psycoop_is_moving_anim(animName) == 1) or ((dx * dx + dz * dz) > 4.0)
                local ball_moving = lev_ball and (((dx * dx + dz * dz) > 0.5) or (__psycoop_is_moving_anim(animName) == 1))
                local aseq = __psycoop_anim_seq_tag(animName)
                local target_anim = __psycoop_puppet_idle_anim[id] or ""
                local move_anim = __psycoop_puppet_move_anim[id] or ""
                local jump_anim = __psycoop_puppet_jump_anim[id] or ""
                local action_anim = __psycoop_puppet_action_anim[id] or ""
                local hurt_anim = __psycoop_puppet_hurt_anim[id] or ""
                local emote_anim = __psycoop_puppet_emote_anim[id] or ""
                local land_anim = __psycoop_puppet_land_anim[id] or ""
                local eticks = __psycoop_puppet_emote_ticks[id] or 0
                if eticks > 0 then
                    eticks = eticks - 1
                    if moving or jumping or acting or hurting then eticks = 0 end
                    __psycoop_puppet_emote_ticks[id] = eticks
                end
                local target_loop = 1
                local want_retrigger = 0
                if hurting and hurt_anim ~= "" then
                    target_anim = hurt_anim
                    target_loop = 0
                    if aseq ~= "" and aseq ~= (__psycoop_puppet_action_seq[id] or "") then
                        want_retrigger = 1
                        __psycoop_puppet_action_seq[id] = aseq
                    end
                elseif acting and action_anim ~= "" then
                    target_anim = action_anim
                    target_loop = 0
                    if aseq ~= "" and aseq ~= (__psycoop_puppet_action_seq[id] or "") then
                        want_retrigger = 1
                        __psycoop_puppet_action_seq[id] = aseq
                    end
                elseif lev_ball and not is_jump_anim then
                    if (ball_moving or ((dx * dx + dz * dz) > 0.25)) and move_anim ~= "" then
                        target_anim = move_anim
                    end
                elseif jumping then
                    if jump_anim ~= "" then target_anim = jump_anim
                    elseif move_anim ~= "" then target_anim = move_anim end
                elseif ((__psycoop_puppet_was_jumping[id] or 0) == 1 or landing_anim) and land_anim ~= "" then
                    target_anim = land_anim
                    target_loop = 0
                elseif eticks > 0 and (((__psycoop_puppet_emote_override and __psycoop_puppet_emote_override[id]) or "") ~= "" or emote_anim ~= "") then
                    local ov = (__psycoop_puppet_emote_override and __psycoop_puppet_emote_override[id]) or ""
                    target_anim = (ov ~= "") and ov or emote_anim
                    target_loop = 1
                elseif moving then
                    if move_anim ~= "" then target_anim = move_anim end
                end
                if target_anim ~= "" and (target_anim ~= __psycoop_puppet_anims[id] or want_retrigger == 1) then
                    if LoadAnim(puppet, target_anim, 0.08, target_loop) then
                        __psycoop_puppet_anims[id] = target_anim
                    elseif target_anim == action_anim then
                        __psycoop_puppet_action_anim[id] = ""
                    elseif target_anim == hurt_anim then
                        __psycoop_puppet_hurt_anim[id] = ""
                    elseif target_anim == emote_anim then
                        __psycoop_puppet_emote_anim[id] = ""
                    elseif target_anim == land_anim then
                        __psycoop_puppet_land_anim[id] = ""
                    elseif target_anim == jump_anim then
                        __psycoop_puppet_jump_anim[id] = ""
                    elseif target_anim == move_anim then
                        __psycoop_puppet_move_anim[id] = ""
                    end
                end
            end
        end
        __psycoop_sync_actor_fx("p" .. id, puppet, x, y, z, rx, ry, rz, animName, __psycoop_puppet_seeker[id] or 0, fxFlags or 0)
        if __psycoop_check_friendly_fire then
            __psycoop_check_friendly_fire(id, x, y, z, ry, animName)
        end
        -- Play action-matched jump, double-jump, landing, hurt & attack/PSI SFX for nearby remote puppets (within 1800 cm)
        local pcd = __psycoop_puppet_sfx_cd[id] or 0
        if pcd > 0 then __psycoop_puppet_sfx_cd[id] = pcd - 1 end
        local p_hurt = (__psycoop_is_hurt_anim(animName) == 1)
        local p_act = (__psycoop_is_combat_or_psi_anim(animName) == 1)
        local p_djmp = (__psycoop_is_doublejump_anim(animName) == 1)
        local p_jmp = (__psycoop_is_jump_anim(animName) == 1)
        local p_land = (__psycoop_is_land_anim(animName) == 1)
        local p_asig = animName or ""
        local near = 0
        if Global and Global.player and GetPosition then
            local lx, ly, lz = GetPosition(Global.player)
            if lx then
                local ddx = x - lx
                local ddy = y - ly
                local ddz = z - lz
                if (ddx * ddx + ddy * ddy + ddz * ddz) < 3240000 then near = 1 end
            end
        end
        if near == 1 then
            local p_is_raz = (__psycoop_puppet_raz_rig[id] == 1) and 1 or 0
            if (not p_jmp) and (__psycoop_puppet_was_jumping[id] or 0) == 1 then
                if p_land and strfind and strlower and strfind(strlower(p_asig), "landhard", 1, 1) then
                    __psycoop_play_sfx("MeleeAir_LandBoom")
                elseif (__psycoop_puppet_sfx_land[id] or "") ~= "" then
                    __psycoop_play_random_sfx(__psycoop_puppet_sfx_land[id], 0, 0, id)
                end
            elseif (__psycoop_puppet_sfx_cd[id] or 0) == 0 then
                if p_hurt and p_asig ~= "" and __psycoop_puppet_last_act_seq[id] ~= p_asig then
                    __psycoop_puppet_last_act_seq[id] = p_asig
                    __psycoop_play_action_sfx(animName, __psycoop_puppet_sfx_hurt[id], __psycoop_puppet_sfx_hurt[id], p_is_raz, id)
                    __psycoop_puppet_sfx_cd[id] = 18
                elseif p_act and p_asig ~= "" and __psycoop_puppet_last_act_seq[id] ~= p_asig then
                    __psycoop_puppet_last_act_seq[id] = p_asig
                    __psycoop_play_action_sfx(animName, __psycoop_puppet_sfx_attack[id], __psycoop_puppet_sfx_hurt[id], p_is_raz, id)
                    __psycoop_puppet_sfx_cd[id] = 16
                elseif p_djmp and p_asig ~= "" and (__psycoop_puppet_djump_seq[id] or "") ~= p_asig then
)lua"
R"lua(                    __psycoop_puppet_djump_seq[id] = p_asig
                    if (__psycoop_puppet_sfx_djump[id] or "") ~= "" then
                        __psycoop_play_random_sfx(__psycoop_puppet_sfx_djump[id], 0, 0, id)
                    else
                        __psycoop_play_sfx("DoubleJumpBubble")
                    end
                    __psycoop_puppet_sfx_cd[id] = 14
                elseif p_jmp and (__psycoop_puppet_was_jumping[id] or 0) == 0 and (__psycoop_puppet_sfx_jump[id] or "") ~= "" then
                    __psycoop_play_random_sfx(__psycoop_puppet_sfx_jump[id], 0, 0, id)
                    __psycoop_puppet_sfx_cd[id] = 18
                end
            end
        end
        if not p_act and not p_hurt then __psycoop_puppet_last_act_seq[id] = "" end
        if p_jmp then
            __psycoop_puppet_was_jumping[id] = 1
        else
            __psycoop_puppet_was_jumping[id] = 0
            __psycoop_puppet_djump_seq[id] = ""
        end
        __psycoop_puppet_last_x[id] = x
        __psycoop_puppet_last_y[id] = y
        __psycoop_puppet_last_z[id] = z
        local pname = __psycoop_puppet_names[id]
        local gh = __psycoop_puppet_ghost and __psycoop_puppet_ghost[id] or 0
        if DrawText and pname and pname ~= "" and gh ~= 2 then
            local disp = pname
            if gh == 1 then disp = disp .. " [OUT]" end
            if (__psycoop_puppet_seeker[id] or 0) == 1 then
                disp = "[!] " .. disp
            end
            if (__psycoop_puppet_low_hp[id] or 0) == 1 then
                disp = disp .. " [LOW HP]"
            end
            if Global and Global.player and GetPosition then
                local lx, ly, lz = GetPosition(Global.player)
                if lx then
                    local ddx = x - lx
                    local ddy = y - ly
                    local ddz = z - lz
                    local d2 = ddx * ddx + ddy * ddy + ddz * ddz
                    if d2 >= 640000 and sqrt then
                        local dm = floor and floor(sqrt(d2) / 100) or 0
                        if dm > 0 then disp = disp .. " (" .. dm .. "m)" end
                    end
                end
            end
            if (__psycoop_photo_mode or 0) ~= 1 then
                DrawText(x, y + 185, z, disp, 1.0)
            end
            local cticks = __psycoop_puppet_callout_ticks[id] or 0
            if cticks > 0 then
                __psycoop_puppet_callout_ticks[id] = cticks - 1
                local cmsg = __psycoop_puppet_callout[id]
                if cmsg and cmsg ~= "" and (__psycoop_photo_mode or 0) ~= 1 then
                    DrawText(x, y + 218, z, "\"" .. cmsg .. "\"", 1.0)
                end
                if cticks <= 1 then
                    __psycoop_puppet_callout[id] = nil
                end
            end
        end
    end

    function __psycoop_despawn_puppet(id)
        __psycoop_cleanup_actor_fx("p" .. id)
        if __psycoop_clear_enemy_target_slot then
            __psycoop_clear_enemy_target_slot(id)
        end
        if __psycoop_puppet_downed then
            __psycoop_puppet_downed[id] = nil
        end
        if __psycoop_puppet_ghost then __psycoop_puppet_ghost[id] = nil end
        local puppet = __psycoop_puppets[id]
        __psycoop_safe_kill(puppet)
        __psycoop_puppets[id] = nil
        __psycoop_puppet_anims[id] = nil
        __psycoop_puppet_names[id] = nil
        __psycoop_puppet_low_hp[id] = nil
        __psycoop_puppet_callout[id] = nil
        __psycoop_puppet_callout_ticks[id] = nil
        __psycoop_puppet_raz_rig[id] = nil
        __psycoop_puppet_idle_anim[id] = nil
        __psycoop_puppet_move_anim[id] = nil
        __psycoop_puppet_jump_anim[id] = nil
        __psycoop_puppet_action_anim[id] = nil
        __psycoop_puppet_hurt_anim[id] = nil
        __psycoop_puppet_emote_anim[id] = nil
        __psycoop_puppet_land_anim[id] = nil
        __psycoop_puppet_emote_ticks[id] = nil
        if __psycoop_puppet_emote_override then __psycoop_puppet_emote_override[id] = nil end
        __psycoop_puppet_action_seq[id] = nil
        __psycoop_puppet_djump_seq[id] = nil
        __psycoop_puppet_sfx_jump[id] = nil
        __psycoop_puppet_sfx_djump[id] = nil
        __psycoop_puppet_sfx_attack[id] = nil
        __psycoop_puppet_sfx_land[id] = nil
        __psycoop_puppet_sfx_hurt[id] = nil
        __psycoop_puppet_sfx_cd[id] = nil
        __psycoop_puppet_last_act_seq[id] = nil
        __psycoop_puppet_was_jumping[id] = nil
        __psycoop_puppet_last_x[id] = nil
        __psycoop_puppet_last_y[id] = nil
        __psycoop_puppet_last_z[id] = nil
        __psycoop_puppet_seeker[id] = nil
    end

    -- Server-wide Unlock All Key Items & Collective Unconscious (10 Mental Doors) helpers (Lua 4.0)
    if __psycoop_unlock_all_items == nil then __psycoop_unlock_all_items = 0 end
    if __psycoop_unlock_cu_doors == nil then __psycoop_unlock_cu_doors = 0 end
    if __psycoop_pending_cu_entry == nil then __psycoop_pending_cu_entry = 0 end
    if __psycoop_items_granted_lvl == nil then __psycoop_items_granted_lvl = "" end
    if __psycoop_cu_doors_unlocked_lvl == nil then __psycoop_cu_doors_unlocked_lvl = "" end
    if __psycoop_player_collision == nil then __psycoop_player_collision = 0 end
    if __psycoop_friendly_fire == nil then __psycoop_friendly_fire = 0 end
    if __psycoop_ff_iframes == nil then __psycoop_ff_iframes = 0 end
    if __psycoop_ff_last_seq == nil then __psycoop_ff_last_seq = {} end

    function __psycoop_set_player_collision(enabled)
        __psycoop_player_collision = (enabled == 1) and 1 or 0
    end

    function __psycoop_set_friendly_fire(enabled)
        __psycoop_friendly_fire = (enabled == 1) and 1 or 0
    end

    function __psycoop_hurt_local_player(dmg, isFF)
        if not Global or not Global.player or not dmg or dmg <= 0 then return end
        local p = Global.player
        local prev_ff = __psycoop_in_ff_dmg or 0
        __psycoop_in_ff_dmg = (isFF == 1) and 1 or 0
        if p.subtractHealth then
            p:subtractHealth(dmg)
        elseif p.adjustHealth then
            p:adjustHealth(-dmg)
        elseif p.addHealth then
            p:addHealth(-dmg)
        elseif p.stats and p.stats.psiHealth then
            local nh = p.stats.psiHealth - dmg
            if nh < 1 then nh = 1 end
            p.stats.psiHealth = nh
        end
        __psycoop_in_ff_dmg = prev_ff
    end

    function __psycoop_tick_player_collision()
        if __psycoop_ff_iframes and __psycoop_ff_iframes > 0 then
            __psycoop_ff_iframes = __psycoop_ff_iframes - 1
        end
        if __psycoop_player_collision ~= 1 or __psycoop_in_cutscene == 1 or (__psycoop_ghost_state or 0) ~= 0 then return end
        if not Global or not Global.player or not GetPosition or not SetPosition or not sqrt then return end
        local lx, ly, lz = GetPosition(Global.player)
        if not lx then return end
        local sc = (__psycoop_player_scale_pct or 100) / 100.0
        local min_r = 95.0 * sc
        local min_r2 = min_r * min_r
        local max_dy = 150.0 * sc
        local push_x = 0.0
        local push_z = 0.0
        local k, puppet = next(__psycoop_puppets, nil)
        while k ~= nil do
            if puppet and (not IsDead or IsDead(puppet) ~= 1) and not (__psycoop_puppet_ghost and (__psycoop_puppet_ghost[k] or 0) ~= 0) then
                local px = __psycoop_puppet_last_x[k]
                local py = __psycoop_puppet_last_y[k]
                local pz = __psycoop_puppet_last_z[k]
                if px and py and pz then
                    local dy = ly - py
                    if dy < 0 then dy = -dy end
                    if dy < max_dy then
                        local dx = lx - px
                        local dz = lz - pz
                        local d2 = dx * dx + dz * dz
                        if d2 < min_r2 then
                            local dist = sqrt(d2)
                            local nx = 1.0
                            local nz = 0.0
                            if dist > 0.5 then
                                nx = dx / dist
                                nz = dz / dist
                            end
                            local pen = min_r - dist
                            if pen > 45.0 then pen = 45.0 end
                            push_x = push_x + nx * pen
                            push_z = push_z + nz * pen
                        end
                    end
                end
            end
            k, puppet = next(__psycoop_puppets, k)
        end
        if push_x ~= 0.0 or push_z ~= 0.0 then
            local mag = sqrt(push_x * push_x + push_z * push_z)
            local pnx = push_x / mag
            local pnz = push_z / mag
            if mag > 45.0 then
                push_x = pnx * 45.0
                push_z = pnz * 45.0
            end
            SetPosition(Global.player, lx + push_x, ly, lz + push_z)
            if GetVelocity and SetVelocity then
                local vx, vy, vz = GetVelocity(Global.player)
                if vx then
                    local vn = vx * pnx + vz * pnz
                    if vn < 0.0 then
                        SetVelocity(Global.player, vx - pnx * (vn * 1.15), vy, vz - pnz * (vn * 1.15))
                    end
                end
            end
        end
    end

    -- Who last hit this player, for the host's knockout credit: "<player slot>:<hit count>"
    if __psycoop_hit_by == nil then __psycoop_hit_by = "-" end
    if __psycoop_hit_count == nil then __psycoop_hit_count = 0 end

    if __psycoop_push_only == nil then __psycoop_push_only = 0 end

    function __psycoop_check_friendly_fire(id, px, py, pz, ry, animName)
        if __psycoop_friendly_fire ~= 1 or __psycoop_in_cutscene == 1 then return end
        if (__psycoop_ghost_state or 0) ~= 0 or __psycoop_elim_rule == 2 then return end
        if __psycoop_puppet_ghost and (__psycoop_puppet_ghost[id] or 0) ~= 0 then return end
        if (__psycoop_ff_iframes or 0) > 0 then return end
        if not animName or animName == "" or __psycoop_is_combat_or_psi_anim(animName) ~= 1 then return end
        if strfind and strfind(__psycoop_teammates or ",", "," .. id .. ",", 1, 1) then return end
        -- In some modes a hit only pushes. In Floor Is Lava, the lava does the rest.
        local push_only = (__psycoop_lava_y or __psycoop_push_only == 1) and 1 or 0
        if __psycoop_lava_y and strfind and strfind(__psycoop_lava_out or ",", "," .. id .. ",", 1, 1) then return end
        local aseq = __psycoop_anim_seq_tag(animName)
        if aseq ~= "" and __psycoop_ff_last_seq[id] == aseq then return end
        if not Global or not Global.player or not GetPosition or not sqrt then return end
        local lx, ly, lz = GetPosition(Global.player)
        if not lx then return end
        local dx = lx - px
        local dy = ly - py
        local dz = lz - pz
        local dist = sqrt(dx * dx + dy * dy + dz * dz)
        local a = strlower and strlower(animName) or animName
        local is_ranged = (strfind and (strfind(a, "psiblast", 1, 1) or strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1) or strfind(a, "confusion", 1, 1) or strfind(a, "tk_shoot", 1, 1) or strfind(a, "throw", 1, 1))) and 1 or 0
        local is_slam = (strfind and (strfind(a, "palmbomb", 1, 1) or strfind(a, "bubblebomb", 1, 1) or strfind(a, "slam", 1, 1))) and 1 or 0
        local hit = 0
        local dmg = 1
        if is_slam == 1 and dist <= 380.0 then
            hit = 1
            dmg = 2
        elseif is_ranged == 1 and dist <= 950.0 and dist > 1.0 and sin and cos then
            -- Psychonauts Lua 4.0 sin()/cos() take DEGREES directly!
            local fx = sin(ry or 0)
            local fz = cos(ry or 0)
            local dot = (dx * fx + dz * fz) / dist
            if dot >= 0.80 then
                hit = 1
                dmg = 1
            end
        elseif dist <= 280.0 then
            hit = 1
            dmg = 1
        end
        if hit == 1 then
            if aseq ~= "" then __psycoop_ff_last_seq[id] = aseq end
            __psycoop_ff_iframes = 22
            __psycoop_hit_count = __psycoop_hit_count + 1
            __psycoop_hit_by = id .. ":" .. __psycoop_hit_count
            local p = Global.player
            if push_only ~= 1 then __psycoop_hurt_local_player(dmg, 1) end
            if SetVelocity then
                local nx = (dist > 1.0) and (dx / dist) or 1.0
                local nz = (dist > 1.0) and (dz / dist) or 0.0
                local push = (push_only == 1) and 700.0 or 460.0
                SetVelocity(p, nx * push, 290.0, nz * push)
            end
            local tgt = __psycoop_local_avatar or p
            if tgt and SetEntityAuraColor then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(tgt, 1.0, 0.15, 0.10, 1.0)
                __psycoop_emote_aura_ticks = 18
            end
            __psycoop_play_sfx("raz_melee_hit")
            local aname = __psycoop_puppet_names[id] or ("Player " .. id)
            if push_only == 1 then
                __psycoop_hud_msg(aname .. " knocked you back!")
            else
                __psycoop_hud_msg(aname .. " hit you (-" .. dmg .. " HP)!")
            end
        end
    end
)lua";

constexpr const char* kSharedLuaHelperChunk3b = R"lua(
    function __psycoop_play_story_intro()
        if __psycoop_story_intro_done == 1 then return end
        __psycoop_story_intro_done = 1
        local prevKeep = __psycoop_keep_cutscenes
        __psycoop_keep_cutscenes = 1
        if __psycoop_orig_playvideo then
            __psycoop_orig_playvideo('cutscenes/prerendered/INTRO.bik', 1)
        elseif PlayVideo then
            PlayVideo('cutscenes/prerendered/INTRO.bik', 1)
        end
        __psycoop_keep_cutscenes = prevKeep
    end

    -- Silent Unlock All Items / Powers: pre-marks every verified common.ppf/CAMA.ppf tutorial flag
    -- and installs a 4-second suppression window over AddTutorialBox, ls.addTutorialBox, PopUpWindow,
    -- and bDisableTutorialBoxes so neither synchronous nor next-frame item popups ever interrupt play.
    if __psycoop_tut_suppress_ticks == nil then __psycoop_tut_suppress_ticks = 0 end

    function __psycoop_begin_silent_tutorial_window(ticks)
        local dur = ticks or 120
        if (__psycoop_tut_suppress_ticks or 0) < dur then
            __psycoop_tut_suppress_ticks = dur
        end
        if saved and saved.Global then saved.Global.bDisableTutorialBoxes = 1 end
        if Global and Global.saveGlobal then Global:saveGlobal('bDisableTutorialBoxes', 1) end
        if AddTutorialBox and not __psycoop_orig_add_tut_box then
            __psycoop_orig_add_tut_box = AddTutorialBox
            AddTutorialBox = function(...)
                if (__psycoop_tut_suppress_ticks or 0) > 0 then return nil end
                return __psycoop_call_exact(__psycoop_orig_add_tut_box, arg)
            end
        end
        if PopUpWindow and not __psycoop_orig_popup_win then
            __psycoop_orig_popup_win = PopUpWindow
            PopUpWindow = function(...)
                if (__psycoop_tut_suppress_ticks or 0) > 0 then return nil end
                return __psycoop_call_exact(__psycoop_orig_popup_win, arg)
            end
        end
        local ls = Global and Global.levelScript
        if ls and ls.addTutorialBox and not ls.__psycoop_orig_ls_tut then
            ls.__psycoop_orig_ls_tut = ls.addTutorialBox
            ls.addTutorialBox = function(...)
                if (__psycoop_tut_suppress_ticks or 0) > 0 then return nil end
                local selfObj = arg[1]
                local orig = selfObj and selfObj.__psycoop_orig_ls_tut
                if not orig then return nil end
                return __psycoop_call_exact(orig, arg)
            end
        end
    end

    function __psycoop_tick_silent_tutorial_window()
        if (__psycoop_tut_suppress_ticks or 0) > 0 then
            __psycoop_tut_suppress_ticks = __psycoop_tut_suppress_ticks - 1
            if __psycoop_tut_suppress_ticks <= 0 then
                if saved and saved.Global then saved.Global.bDisableTutorialBoxes = 0 end
                if Global and Global.saveGlobal then Global:saveGlobal('bDisableTutorialBoxes', 0) end
            end
        end
    end

    function __psycoop_mark_item_tutorials_seen()
        local flags = {
            'SeenDusterTutorial', 'SeenDowsingRodTutorial', 'SeenMentalMagnetTutorial', 'SeenColorizerTutorial',
            'SeenMarkerTutorialPopup', 'SeenCardTutorialPopup', 'SeenFigmentTutorialPopup',
            'SeenArrowheadTutorialPopup', 'SeenMentalArrowheadTutorialPopup', 'SeenMentalLivePopup',
            'SeenMaxAmmoUpPopup', 'SeenMaxConfusionUpPopup', 'SeenMaxLivesUpPopup', 'SeenOneUpPopup',
            'SeenHealthAmmoPopup', 'SeenConfusionAmmoPopup',
            'bCobwebIntroductionPlayed', 'bShowedInvReplacementHint',
            'CobwebDusterCollected', 'CobwebDusterAnnounced',
            'DowsingRodCollected', 'DowsingRodAnnounced',
            'DreamFluffCollected', 'DreamFluffAnnounced',
            'bHasMentalMagnet', 'bGotBacon', 'bBaconTutorialPlayed',
            'bSmellingSaltsTutorial', 'bDowsingRodTutorialPlayed', 'bInstaHintFordIntroPlayed'
        }
        local i = 1
        while flags[i] ~= nil do
            local fk = flags[i]
            if saved and saved.Global then saved.Global[fk] = 1 end
            if Global and Global.saveGlobal then Global:saveGlobal(fk, 1) end
            i = i + 1
        end
    end

    function __psycoop_grant_item_safe(itemName, scriptPath)
        if not Global or not Global.player then return end
        local p = Global.player
        -- CRITICAL Lua 4.0 check: 0 is TRUTHY in Lua 4.0, so must check has ~= 0!
        if p.isInInventory then
            local has = p:isInInventory(itemName)
            if has and has ~= 0 then return end
        end
        local prev_re = __psycoop_remote_event or 0
        __psycoop_remote_event = 1
        __psycoop_begin_silent_tutorial_window(120)
        local ent = nil
        if FindScriptObject then ent = FindScriptObject(itemName) end
        if (not ent) and SpawnScript then
            ent = SpawnScript(scriptPath, itemName)
        end
        if ent and p.addToInventory then
            local inv_disp = p.invDisplayer
            local orig_inv_add = inv_disp and inv_disp.invItemAdded
            local orig_on_add = ent.onAddedToInventory
            local orig_on_sel = ent.onSelected
            local orig_on_act = ent.onActivateFromInventory
            if inv_disp and orig_inv_add then inv_disp.invItemAdded = function() end end
            ent.onAddedToInventory = function() end
            ent.onSelected = function() end
            if itemName == 'Bacon' then ent.onActivateFromInventory = function() end end
            -- Pass 0 so item is NOT auto-selected and never opens tutorial/conversation prompts
            p:addToInventory(ent, 0)
            if inv_disp and orig_inv_add then inv_disp.invItemAdded = orig_inv_add end
            ent.onAddedToInventory = orig_on_add
            ent.onSelected = orig_on_sel
            if itemName == 'Bacon' and orig_on_act then ent.onActivateFromInventory = orig_on_act end
        end
        __psycoop_remote_event = prev_re
    end

    function __psycoop_grant_all_items()
        if not Global or not Global.player then return end
        local p = Global.player
        __psycoop_mark_item_tutorials_seen()
        __psycoop_begin_silent_tutorial_window(120)
        -- Verified common.ppf key Psychonauts inventory items (available across all 50 levels)
        __psycoop_grant_item_safe('Brainer', 'Global.Props.Brainer')
        __psycoop_grant_item_safe('SmellingSalts', 'Global.Collectibles.SmellingSalts')
        __psycoop_grant_item_safe('CobwebDuster', 'Global.Collectibles.CobwebDuster')
        __psycoop_grant_item_safe('DowsingRod', 'Global.Collectibles.DowsingRod')
        __psycoop_grant_item_safe('DreamFluff', 'Global.Collectibles.DreamFluff')
        __psycoop_grant_item_safe('MentalMagnet', 'Global.Collectibles.MentalMagnet')
        -- Ford's Bacon is packed in Campgrounds maps (persists across all minds once added; tutorial skipped!)
        __psycoop_grant_item_safe('Bacon', 'Global.Props.InstaHintFordItem')
        if saved and saved.Global then
            saved.Global.bHasMentalMagnet = 1
            if (saved.Global.DreamFluffsInInv or 0) < 3 then
                saved.Global.DreamFluffsInInv = 3
            end
        end
        if p.replaceSelectedItemInPsack then
            p:replaceSelectedItemInPsack()
        end
    end

    function __psycoop_open_all_cu_doors()
        local codes = {'BB', 'SA', 'MI', 'NI', 'LO', 'MM', 'TH', 'WW', 'BV', 'MC'}
        local i = 1
        while codes[i] ~= nil do
            local c = codes[i]
            if saved and saved.Global then
                saved.Global['b' .. c .. 'Entered'] = 1
                saved.Global['b' .. c .. 'Completed'] = 1
            end
            if Global and Global.saveGlobal then
                Global:saveGlobal('b' .. c .. 'Entered', 1)
                Global:saveGlobal('b' .. c .. 'Completed', 1)
            end
            if __psycoop_level == 'CASA' and FindScriptObject then
                local door = FindScriptObject('CU_' .. c .. 'door')
                if door and door.open then
                    door:open()
                end
                local tp = FindScriptObject('CU_' .. c .. 'teleporter')
                if tp and tp.enable then
                    tp:enable()
                end
            end
            i = i + 1
        end
    end

    function __psycoop_set_unlock_all_items(enabled)
        local next_val = (enabled == 1) and 1 or 0
        local changed = (next_val ~= (__psycoop_unlock_all_items or 0))
        __psycoop_unlock_all_items = next_val
        if __psycoop_unlock_all_items == 1 and (changed or (__psycoop_items_granted_lvl or "") ~= (__psycoop_level or "")) then
            if (__psycoop_level_age or 0) >= 18 then
                __psycoop_grant_all_items()
                __psycoop_items_granted_lvl = __psycoop_level or ""
            else
                __psycoop_items_granted_lvl = ""
            end
        end
    end

    function __psycoop_set_unlock_cu_doors(enabled)
        local next_val = (enabled == 1) and 1 or 0
        local changed = (next_val ~= (__psycoop_unlock_cu_doors or 0))
        __psycoop_unlock_cu_doors = next_val
        if __psycoop_unlock_cu_doors == 1 and (changed or (__psycoop_cu_doors_unlocked_lvl or "") ~= (__psycoop_level or "")) then
            if (__psycoop_level_age or 0) >= 18 then
                __psycoop_open_all_cu_doors()
                __psycoop_cu_doors_unlocked_lvl = __psycoop_level or ""
            else
                __psycoop_cu_doors_unlocked_lvl = ""
            end
        end
    end

    function __psycoop_enter_collective_unconscious()
        if __psycoop_unlock_cu_doors == 1 then __psycoop_open_all_cu_doors() end
        if saved then
            if not saved.CA then saved.CA = {} end
            saved.CA.bPlayerLastInCU = 1
        end
        if Global and Global.save then Global:save('bPlayerLastInCU', 1, 'CA') end
        if __psycoop_level == 'CASA' and __psycoop_finish_cu_entry then
            __psycoop_cu_entry_done = 0
            __psycoop_finish_cu_entry()
            return
        end
        if LoadNewLevel then LoadNewLevel('CASA') end
    end

    -- Dynamic per-map King of the Mind hill spot discovery across every Psychonauts level.
    -- Scans live grounded collectibles, NPCs, props, and landmarks via ForEachEntityInRadius
    -- so hills spawn in varied, reachable locations throughout each map (never clustered at spawn).
    if __psycoop_koth_spots_csv == nil then __psycoop_koth_spots_csv = "" end
    if __psycoop_koth_spots_lvl == nil then __psycoop_koth_spots_lvl = "" end
    if __psycoop_koth_cand == nil then __psycoop_koth_cand = {} end
    if __psycoop_koth_cand_n == nil then __psycoop_koth_cand_n = 0 end
    if __psycoop_koth_base_y == nil then __psycoop_koth_base_y = 0 end

    function __psycoop_koth_collect_cb(ent)
        if not ent or type(ent) ~= "table" or not GetPosition then return end
        if ent == (Global and Global.player) or ent == __psycoop_local_avatar then return end
        if IsDead and IsDead(ent) == 1 then return end
        local ename = ent.Name or ""
        local etype = ent.Type or ""
        if ename == "" and etype == "" then return end
        local low_n = strlower and strlower(ename) or ename
        local low_t = strlower and strlower(etype) or etype
        if strfind and (strfind(low_n, "psycoop", 1, 1) or strfind(low_n, "camera", 1, 1)
           or strfind(low_n, "sky", 1, 1) or strfind(low_n, "cloud", 1, 1)
           or strfind(low_n, "light", 1, 1) or strfind(low_n, "water", 1, 1)
           or strfind(low_n, "fx", 1, 1) or strfind(low_n, "emitter", 1, 1)
           or strfind(low_t, "effects.", 1, 1) or strfind(low_t, "cutscenes.", 1, 1)
           or strfind(low_t, "ui.", 1, 1)) then
            return
        end
        local prio = 0
        if strfind and (strfind(low_t, "collectibles.", 1, 1) or strfind(low_n, "figment", 1, 1)
           or strfind(low_n, "psicard", 1, 1) or strfind(low_n, "arrowhead", 1, 1)
           or strfind(low_n, "baggage", 1, 1) or strfind(low_n, "vault", 1, 1)
           or strfind(low_n, "teleporter", 1, 1) or strfind(low_n, "signpost", 1, 1)) then
            prio = 2
        elseif EntityHasSkeleton and EntityHasSkeleton(ent) == 1 then
            prio = 2
        elseif strfind and (strfind(low_t, "props.", 1, 1) or strfind(low_n, "locator", 1, 1)
           or strfind(low_n, "door", 1, 1) or strfind(low_n, "stump", 1, 1)) then
            prio = 1
        end
        if prio == 0 then return end
        local x, y, z = GetPosition(ent)
        if not x or not y or not z then return end
        if (x * x + y * y + z * z) < 10.0 then return end
        local dy = y - (__psycoop_koth_base_y or 0)
        if dy < -900.0 or dy > 1100.0 then return end
        if (__psycoop_koth_cand_n or 0) < 96 then
            __psycoop_koth_cand_n = (__psycoop_koth_cand_n or 0) + 1
            __psycoop_koth_cand[__psycoop_koth_cand_n] = {x = x, y = y, z = z, p = prio}
        end
    end

    function __psycoop_scan_koth_spots(force)
        if not Global or not Global.player or not GetPosition or not ForEachEntityInRadius then return end
        local lvl = __psycoop_level or ""
        if lvl == "" or lvl == "STMU" then return end
        if force ~= 1 and __psycoop_koth_spots_lvl == lvl and (__psycoop_koth_spots_csv or "") ~= "" then return end
        local px, py, pz = GetPosition(Global.player)
        if not px then return end
        __psycoop_koth_base_y = py
        __psycoop_koth_cand = {}
        __psycoop_koth_cand_n = 0
        ForEachEntityInRadius(px, py, pz, 24000, __psycoop_koth_collect_cb)
        -- Pick up to 10 well-spaced spots (>= 650 cm apart) prioritizing grounded collectibles/NPCs
        local chosen = {}
        local chosen_n = 0
        local min_sep2 = 650.0 * 650.0
        local pass = 2
        while pass >= 1 and chosen_n < 10 do
            local idx = 1
)lua"
R"lua(            while idx <= __psycoop_koth_cand_n and chosen_n < 10 do
                local c = __psycoop_koth_cand[idx]
                if c and c.p == pass then
                    local ok = 1
                    local j = 1
                    while j <= chosen_n do
                        local o = chosen[j]
                        local dx = c.x - o.x
                        local dz = c.z - o.z
                        if (dx * dx + dz * dz) < min_sep2 then
                            ok = 0
                            break
                        end
                        j = j + 1
                    end
                    if ok == 1 then
                        chosen_n = chosen_n + 1
                        chosen[chosen_n] = c
                    end
                end
                idx = idx + 1
            end
            pass = pass - 1
        end
        local csv = ""
        local k = 1
        while k <= chosen_n do
            local s = chosen[k]
            local sx = floor and floor(s.x) or s.x
            local sy = floor and floor(s.y) or s.y
            local sz = floor and floor(s.z) or s.z
            local line = sx .. "," .. sy .. "," .. sz
            csv = (csv == "") and line or (csv .. ";" .. line)
            k = k + 1
        end
        __psycoop_koth_spots_csv = csv
        __psycoop_koth_spots_lvl = lvl
    end

    function __psycoop_tick_items_and_cu()
        if (__psycoop_level_age or 0) < 18 then return end
        local lvl = __psycoop_level or ""
        if lvl == "" or lvl == "STMU" or lvl == "MENU" or lvl == "INIT" or lvl == "ST00" then return end
        if __psycoop_tick_boss_combat then __psycoop_tick_boss_combat() end
        -- Let Psychonauts manage level music natively (never poll resumeLevelTheme() which restarts active mood tracks)
        if __psycoop_scan_koth_spots and __psycoop_koth_spots_lvl ~= lvl and (__psycoop_level_age or 0) >= 24 then
            __psycoop_scan_koth_spots(0)
        end
        if __psycoop_tick_silent_tutorial_window then __psycoop_tick_silent_tutorial_window() end
        if __psycoop_install_item_hooks then __psycoop_install_item_hooks() end
        if __psycoop_unlock_all_items == 1 and __psycoop_items_granted_lvl ~= lvl then
            __psycoop_items_granted_lvl = lvl
            __psycoop_grant_all_items()
        end
        if __psycoop_unlock_cu_doors == 1 and __psycoop_cu_doors_unlocked_lvl ~= lvl then
            __psycoop_cu_doors_unlocked_lvl = lvl
            __psycoop_open_all_cu_doors()
        end
    end

    -- Pure Lua 4.0 bit test + Real Psychonauts Particle FX + Non-Raz Held Item Visibility (Cobweb Duster, etc.)
    if __psycoop_fx_flags == nil then __psycoop_fx_flags = 0 end
    if __psycoop_fx_p_cd == nil then __psycoop_fx_p_cd = {} end
    if __psycoop_fx_djump == nil then __psycoop_fx_djump = {} end
    if __psycoop_fx_slam == nil then __psycoop_fx_slam = {} end
    if __psycoop_fx_duster == nil then __psycoop_fx_duster = {} end
    if __psycoop_fx_duster_ticks == nil then __psycoop_fx_duster_ticks = {} end
    if __psycoop_fx_live == nil then __psycoop_fx_live = {} end
    if __psycoop_fx_exp == nil then __psycoop_fx_exp = {} end
    if __psycoop_fx_pool == nil then __psycoop_fx_pool = {} end
    if __psycoop_fx_ring == nil then __psycoop_fx_ring = 0 end
    if __psycoop_held_item_ent == nil then __psycoop_held_item_ent = nil end

    function __psycoop_has_bit(mask, bitVal)
        if not mask or mask <= 0 or not floor then return 0 end
        local q = floor(mask / bitVal)
        return ((q - floor(q / 2) * 2) == 1) and 1 or 0
    end

    function __psycoop_install_item_hooks()
        if __psycoop_item_hooks_installed == 1 then return end
        __psycoop_item_hooks_installed = 1
        if AttachInventoryEntityToPlayer and not __psycoop_orig_attach_inv then
            __psycoop_orig_attach_inv = AttachInventoryEntityToPlayer
            AttachInventoryEntityToPlayer = function(...)
                local ent = arg[1]
                local target = arg[3]
                if ent and (__psycoop_local_avatar ~= nil) and (not target or target == (Global and Global.player)) then
                    __psycoop_held_item_ent = ent
                    if __psycoop_local_avatar_raz_rig == 1 and (arg.n or 0) >= 2 and type(arg[2]) == "string" then
                        return __psycoop_orig_attach_inv(ent, arg[2], __psycoop_local_avatar)
                    end
                    local r = __psycoop_call_exact(__psycoop_orig_attach_inv, arg)
                    __psycoop_set_ent_visible(ent, 1)
                    if ent.grabber then __psycoop_set_ent_visible(ent.grabber, 1) end
                    return r
                end
                return __psycoop_call_exact(__psycoop_orig_attach_inv, arg)
            end
        end
        if StartFireBlast and not __psycoop_orig_start_fireblast then
            __psycoop_orig_start_fireblast = StartFireBlast
            StartFireBlast = function(...)
                __psycoop_local_pyro_ticks = 24
                return __psycoop_call_exact(__psycoop_orig_start_fireblast, arg)
            end
        end
        if StartPsiBlastCharge and not __psycoop_orig_start_psiblast then
            __psycoop_orig_start_psiblast = StartPsiBlastCharge
            StartPsiBlastCharge = function(...)
                __psycoop_local_blast_ticks = 16
                return __psycoop_call_exact(__psycoop_orig_start_psiblast, arg)
            end
        end
    end

    function __psycoop_tick_held_item(p)
        if not __psycoop_local_avatar or __psycoop_local_avatar_raz_rig == 1 then return end
        if __psycoop_in_cutscene == 1 then return end
        local item = (p and (p.rSelectedItem or p.eqItem)) or __psycoop_held_item_ent
        if (not item) or (IsDead and IsDead(item) == 1) then
            if FindScriptObject then
                local dust = FindScriptObject('CobwebDuster')
                if dust and (dust.bDusting == 1 or dust.bShooting == 1) then item = dust end
            end
        end
        if not item or (IsDead and IsDead(item) == 1) then return end
        if item.bInInventory == 0 then return end
        -- Only show item when actively selected / held or actively dusting (not stashed in knapsack)
        local is_active = (p and (p.rSelectedItem == item or p.eqItem == item)) or (item.bDusting == 1) or (item.bShooting == 1)
        if not is_active then return end
        __psycoop_set_ent_visible(item, 1)
        if item.grabber and (not IsDead or IsDead(item.grabber) ~= 1) then
            __psycoop_set_ent_visible(item.grabber, 1)
        end
        -- When not shooting a spline, align the held item cleanly at the non-Raz avatar's front-right hand offset
        if item.bShooting ~= 1 and item.bDusting ~= 1 and SetPosition and sin and cos then
            local ry = __psycoop_ry or 0
            local fx = sin(ry)
            local fz = cos(ry)
            local rxv = fz
            local rzv = -fx
            SetPosition(item, (__psycoop_px or 0) + fx * 32.0 + rxv * 18.0, (__psycoop_py or 0) + 74.0, (__psycoop_pz or 0) + fz * 32.0 + rzv * 18.0)
            if SetOrientation then SetOrientation(item, __psycoop_rx or 0, ry, __psycoop_rz or 0) end
        end
    end

    function __psycoop_compute_local_fx_flags(p, animName)
        if not p then
            __psycoop_fx_flags = 0
            return 0
        end
        local lvl = __psycoop_level or ""
        if lvl == "" or lvl == "STMU" or lvl == "MENU" or lvl == "INIT" then
            __psycoop_fx_flags = 0
            return 0
        end
        local f = 0
        local a = (strlower and animName) and strlower(animName) or ""
        -- NEVER call GetPsiBlastCharge or GetPlayerPsiBlastCharge:
        -- the native binding dereferences m_pPsiBlastManager without a NULL check
        -- and crashes during GameApp::StartUp, menus, and level transitions on all platforms.
        if (__psycoop_local_blast_ticks or 0) > 0 then
            __psycoop_local_blast_ticks = __psycoop_local_blast_ticks - 1
            f = f + 1
        elseif (p.bShootingPsiBlast == 1) or (strfind and strfind(a, "psiblast", 1, 1)) then
            f = f + 1
        end
        if (__psycoop_local_pyro_ticks or 0) > 0 then
            __psycoop_local_pyro_ticks = __psycoop_local_pyro_ticks - 1
            f = f + 2
        elseif (p and (p.firestartingTarget ~= nil or p.bOnFire == 1)) or (strfind and (strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1))) then
            f = f + 2
        end
        if (p and p.tkPickupItem ~= nil) or (strfind and (strfind(a, "tk", 1, 1) or strfind(a, "telekinesis", 1, 1))) then
            f = f + 4
        end
        if (p and p.invisible == 1) or (strfind and (strfind(a, "invisibility", 1, 1) or strfind(a, "invis", 1, 1))) then
            f = f + 8
        end
        if (p and p.bClairvoyance == 1) or (strfind and strfind(a, "clair", 1, 1)) then
            f = f + 16
        end
        if __psycoop_is_levitate_ball_anim and __psycoop_is_levitate_ball_anim(animName) == 1 then
            f = f + 32
        end
        if strfind and (strfind(a, "shield", 1, 1) or strfind(a, "reflect", 1, 1)) then
            f = f + 64
        end
        if strfind and (strfind(a, "confusion", 1, 1) or strfind(a, "confuse", 1, 1)) then
            f = f + 128
        end
        if strfind and (strfind(a, "psifloat", 1, 1) or strfind(a, "balloon", 1, 1) or strfind(a, "glide", 1, 1)) then
            f = f + 256
        end
        if strfind and (strfind(a, "doublejump", 1, 1) or strfind(a, "bubblejump", 1, 1) or strfind(a, "bubblebomb", 1, 1)) then
            f = f + 512
        end
        if strfind and (strfind(a, "chop1", 1, 1) or strfind(a, "chop2", 1, 1) or strfind(a, "chop3", 1, 1) or strfind(a, "jab", 1, 1) or strfind(a, "punch", 1, 1) or strfind(a, "swipe", 1, 1) or strfind(a, "crane", 1, 1) or strfind(a, "uppercut", 1, 1)) then
            f = f + 1024
        end
        if strfind and (strfind(a, "palmbomb", 1, 1) or strfind(a, "slam", 1, 1)) then
            f = f + 2048
        end
        local duster_on = 0
        if strfind and strfind(a, "duster", 1, 1) then duster_on = 1 end
        if duster_on == 0 and FindScriptObject then
            local dust = FindScriptObject('CobwebDuster')
            if dust and (dust.bDusting == 1 or dust.bShooting == 1 or (p and p.rSelectedItem == dust)) then
                duster_on = 1
            end
        end
        if duster_on == 1 then f = f + 4096 end
        if strfind and (strfind(a, "damage", 1, 1) or strfind(a, "flinch", 1, 1) or strfind(a, "hurt", 1, 1)) then
            f = f + 8192
        end
        if (__psycoop_emote_aura_ticks or 0) > 0 then
            f = f + 16384
        end
        __psycoop_fx_flags = f
    end

    function __psycoop_fx_ready(key, tag, cd)
        local age = __psycoop_level_age or 0
        local ck = key .. "_" .. tag
        if (__psycoop_fx_p_cd[ck] or -999) > age - cd then return 0 end
        __psycoop_fx_p_cd[ck] = age
        return 1
    end

    function __psycoop_sync_actor_particles(key, actor, x, y, z, rx, ry, rz, a, seq, f)
        local hb = __psycoop_has_bit
        local fxv = (sin and sin(ry or 0)) or 0
        local fzv = (cos and cos(ry or 0)) or 1
        -- PSI Blast muzzle + rail particle burst
        if (hb(f, 1) == 1 or (strfind and strfind(a, "psiblast", 1, 1))) and __psycoop_fx_ready(key, "blast", 10) == 1 then
            __psycoop_burst_fx('Global.Effects.PsiBlastFX', x + fxv * 55, y + 85, z + fzv * 55, ry)
            __psycoop_burst_fx('Global.Effects.PsiRailFX', x + fxv * 110, y + 85, z + fzv * 110, ry)
        end
        -- Pyrokinesis roaring flames + spark burst ahead of caster
        if (hb(f, 2) == 1 or (strfind and (strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1)))) and __psycoop_fx_ready(key, "pyro", 14) == 1 then
            __psycoop_burst_fx('Global.Effects.FireStartFX', x + fxv * 135, y + 60, z + fzv * 135, ry)
            __psycoop_burst_fx('Global.Effects.FireStartExplodeFX', x + fxv * 155, y + 65, z + fzv * 155, ry)
        end
        -- Confusion swirling purple cloud
        if (hb(f, 128) == 1 or (strfind and (strfind(a, "confusion", 1, 1) or strfind(a, "confuse", 1, 1)))) and __psycoop_fx_ready(key, "conf", 18) == 1 then
            __psycoop_burst_fx('Global.Effects.ConfusionEmitterObject', x + fxv * 95, y + 95, z + fzv * 95, ry)
        end
        -- PsiBallRingsFX is a continuous emitter. Repeated network updates used to
        -- leave a ring under remote players. The ball mesh and power auras already
        -- show held powers. Only a new double jump gets a brief bounce and pop.
        local djump = hb(f, 512) == 1 or (strfind and (strfind(a, "doublejump", 1, 1) or strfind(a, "bubblejump", 1, 1)))
        local djump_key = nil
        if djump then
            djump_key = (seq and seq ~= "") and seq or 1
        end
        if djump_key and __psycoop_fx_djump[key] ~= djump_key then
            __psycoop_burst_fx('Global.Effects.PsiBallRingsBounceFX', x, y + 20, z, ry)
            __psycoop_burst_fx('Global.Effects.BallPopFX', x, y + 25, z, ry)
        end
        __psycoop_fx_djump[key] = djump_key
        -- Palm Bomb landing and crane chop: the game's own effect, once per move.
        -- Repeating it, or playing it on the way down, buries other players in particles.
        local slam_move = 0
        if strfind and strfind(a, "palmbomb_end", 1, 1) then
            slam_move = 1
        elseif strfind and strfind(a, "crane", 1, 1) then
            slam_move = 2
        end
        if slam_move ~= 0 and __psycoop_fx_slam[key] ~= slam_move then
            local bv = strsub and strsub(__psycoop_level or "", 1, 2) == "BV"
            if slam_move == 1 then
                __psycoop_burst_fx((bv and 'Global.Effects.BVRaz.BVPalmBombFX') or 'Global.Effects.PalmBombFX', x, y + 5, z, ry)
            else
                __psycoop_burst_fx((bv and 'Global.Effects.BVRaz.BVMeleeCraneFX') or 'Global.Effects.MeleeCraneFX', x + fxv * 40, y + 35, z + fzv * 40, ry)
            end
        end
        __psycoop_fx_slam[key] = slam_move
        -- Damage hit sparks
        if (hb(f, 8192) == 1 or (strfind and (strfind(a, "damage", 1, 1) or strfind(a, "flinch", 1, 1)))) and __psycoop_fx_ready(key, "dmg", 16) == 1 then
            __psycoop_burst_fx('Global.Effects.RazDamageFX', x, y + 75, z, ry)
        end
        -- Remote Cobweb Duster spinner prop + suction sparkles
        if hb(f, 4096) == 1 then
            local dst = __psycoop_fx_duster[key]
            if (not dst) or (IsDead and IsDead(dst) == 1) then
)lua"
R"lua(                dst = __psycoop_spawn_fx_prop('PsyCoopFxDuster_' .. key, 'GlobalModels/Objects/HeldObjects/Duster_Spinners.plb')
                __psycoop_fx_duster[key] = dst
                if dst and LoadAnim then LoadAnim(dst, 'anims/objects/duster/Duster_spinner_SpinCycle.jan', 0.04, 1) end
            end
            __psycoop_fx_duster_ticks[key] = 10
            if __psycoop_fx_ready(key, "dust", 14) == 1 then
                __psycoop_burst_fx('Global.Effects.DusterEndFX', x + fxv * 115, y + 82, z + fzv * 115, ry)
            end
        end
        local dt = __psycoop_fx_duster_ticks[key] or 0
        if __psycoop_fx_duster[key] and (not IsDead or IsDead(__psycoop_fx_duster[key]) ~= 1) then
            if dt > 0 then
                __psycoop_fx_duster_ticks[key] = dt - 1
                if SetPosition then SetPosition(__psycoop_fx_duster[key], x + fxv * 58, y + 78, z + fzv * 58) end
                if SetOrientation then SetOrientation(__psycoop_fx_duster[key], rx, ry, rz) end
                __psycoop_set_ent_visible(__psycoop_fx_duster[key], 1)
            else
                __psycoop_set_ent_visible(__psycoop_fx_duster[key], 0)
            end
        end
    end
)lua";

constexpr const char* kSharedLuaHelperChunk4 = R"lua(
    -- Multi-Player Boss Aggro, Cooperative Boss/Enemy Damage Sync, and Enemy Difficulty Engine (Lua 4.0)
    if __psycoop_is_area_host == nil then __psycoop_is_area_host = 0 end
    if __psycoop_local_slot == nil then __psycoop_local_slot = 0 end
    if __psycoop_enemy_dmg_pct == nil then __psycoop_enemy_dmg_pct = 100 end
    if __psycoop_enemy_hp_pct == nil then __psycoop_enemy_hp_pct = 100 end
    if __psycoop_enemy_spd_pct == nil then __psycoop_enemy_spd_pct = 100 end
    if __psycoop_coop_revive == nil then __psycoop_coop_revive = 1 end
    if __psycoop_shared_healing == nil then __psycoop_shared_healing = 1 end
    __psycoop_boss_hud_info = ""
    __psycoop_in_ff_dmg = 0
    __psycoop_in_player_dmg_hook = 0
    __psycoop_in_enemy_dmg_hook = 0
    __psycoop_bleeding_out = 0
    __psycoop_in_team_heal = 0
    __psycoop_team_heal_cd = 0
    __psycoop_local_downed = 0
    __psycoop_downed_ticks = 0
    __psycoop_puppet_downed = {}
    __psycoop_player_dmg_accum = 0.0
    __psycoop_boss_scan_ticks = 0
    __psycoop_boss_aggro_ticks = 0
    __psycoop_boss_rot_ticks = 0
    __psycoop_boss_rot_idx = 0
    __psycoop_boss_hit_iframes = 0
    __psycoop_tracked_enemies = {}
    __psycoop_enemy_threat = {}
    __psycoop_enemy_target_slot = {}
    __psycoop_enemy_last_local_hit = {}
    __psycoop_enemy_last_remote_hit = {}
    __psycoop_local_atk_pending_seq = ""
    __psycoop_local_atk_pending_anim = ""
    __psycoop_local_atk_pending_ticks = 0
    __psycoop_local_atk_last_seq = ""

    function __psycoop_reset_boss_combat()
        __psycoop_tracked_enemies = {}
        __psycoop_enemy_threat = {}
        __psycoop_enemy_target_slot = {}
        __psycoop_enemy_last_local_hit = {}
        __psycoop_enemy_last_remote_hit = {}
        __psycoop_boss_scan_ticks = 0
        __psycoop_boss_aggro_ticks = 0
        __psycoop_boss_rot_ticks = 0
        __psycoop_boss_hit_iframes = 0
        __psycoop_boss_hud_info = ""
        __psycoop_local_downed = 0
        __psycoop_downed_ticks = 0
        __psycoop_puppet_downed = {}
        __psycoop_player_dmg_accum = 0.0
        __psycoop_local_atk_pending_seq = ""
        __psycoop_local_atk_pending_anim = ""
        __psycoop_local_atk_pending_ticks = 0
        __psycoop_local_atk_last_seq = ""
    end

    function __psycoop_set_area_host(isHost)
        __psycoop_is_area_host = (isHost == 1) and 1 or 0
        if __psycoop_is_area_host == 1 and __psycoop_cleanup_npc_proxies then
            __psycoop_cleanup_npc_proxies()
        end
    end

    function __psycoop_set_local_slot(slot)
        if slot and slot >= 0 then __psycoop_local_slot = slot end
    end

    function __psycoop_note_enemy_attacker(slot, entName)
        if not entName or entName == "" then return end
        local key = entName .. ":" .. tostring(slot)
        local cur = __psycoop_enemy_threat[key] or 0.0
        cur = cur + 1400.0
        if cur > 4500.0 then cur = 4500.0 end
        __psycoop_enemy_threat[key] = cur
        __psycoop_enemy_last_remote_hit[entName] = __psycoop_level_age or 0
    end

    function __psycoop_is_boss_entity(ent)
        if not ent or type(ent) ~= "table" then return 0 end
        return PsyCoopTweakIsBoss(ent) and 1 or 0
    end

    function __psycoop_is_combat_enemy(ent)
        if not ent or type(ent) ~= "table" then return 0 end
        if ent == (Global and Global.player) or ent == __psycoop_local_avatar then return 0 end
        local ename = ent.Name
        if type(ename) ~= "string" or ename == "" then return 0 end
        if strfind and strfind(ename, "PsyCoop", 1, 1) then return 0 end
        if IsDead and IsDead(ent) == 1 then return 0 end
        if __psycoop_is_boss_entity(ent) == 1 then return 1 end
        local et = strlower and strlower(ent.Type or "") or ""
        if strfind and (strfind(et, "enemies.", 1, 1) or strfind(et, "enemy", 1, 1)
            or strfind(et, "censor", 1, 1) or strfind(et, "combat", 1, 1)) then
            return 1
        end
        if ent.takeDamage or ent.subtractHealthLevel or ent.onNewMoveMelee or ent.onPsiBlast then
            if not (strfind and (strfind(et, "props.", 1, 1) or strfind(et, "collectibles.", 1, 1) or strfind(et, "triggers.", 1, 1))) then
                if EntityHasSkeleton and EntityHasSkeleton(ent) == 1 then return 1 end
            end
        end
        return 0
    end

    function __psycoop_apply_enemy_scaling(ent)
        if not ent or type(ent) ~= "table" or (IsDead and IsDead(ent) == 1) then return end
        PsyCoopTweakScaleEnemy(ent, __psycoop_enemy_hp_pct or 100, __psycoop_enemy_spd_pct or 100)
    end

    function __psycoop_set_enemy_difficulty(dmgPct, hpPct, spdPct)
        if dmgPct and dmgPct >= 0 and dmgPct <= 400 then __psycoop_enemy_dmg_pct = dmgPct end
        if hpPct and hpPct >= 50 and hpPct <= 500 then __psycoop_enemy_hp_pct = hpPct end
        if spdPct and spdPct >= 50 and spdPct <= 250 then __psycoop_enemy_spd_pct = spdPct end
        if next then
            local k, ent = next(__psycoop_tracked_enemies, nil)
            while k ~= nil do
                __psycoop_apply_enemy_scaling(ent)
                k, ent = next(__psycoop_tracked_enemies, k)
            end
        end
    end

    if __psycoop_one_hit_ko == nil then __psycoop_one_hit_ko = 0 end
    if __psycoop_photo_mode == nil then __psycoop_photo_mode = 0 end

    function __psycoop_set_one_hit_ko(enabled)
        __psycoop_one_hit_ko = (enabled == 1) and 1 or 0
    end

    function __psycoop_set_photo_mode(enabled)
        __psycoop_photo_mode = (enabled == 1) and 1 or 0
    end

    function __psycoop_scale_incoming_dmg(posDmg)
        if not posDmg or posDmg <= 0 then return 0 end
        if (__psycoop_ghost_state or 0) ~= 0 or __psycoop_elim_rule == 2 then return 0 end
        if (__psycoop_in_ff_dmg or 0) ~= 1 and (__psycoop_enemies_attack == 0) then return 0 end
        if (__psycoop_in_ff_dmg or 0) ~= 1 and __psycoop_enemy_dmg_pct == 0 then return 0 end
        if (__psycoop_one_hit_ko or 0) == 1 then return 9999 end
        if (__psycoop_in_ff_dmg or 0) == 1 then return posDmg end
        local pct = __psycoop_enemy_dmg_pct or 100
        if pct == 100 then return posDmg end
        local raw = posDmg * (pct / 100.0)
        __psycoop_player_dmg_accum = (__psycoop_player_dmg_accum or 0.0) + raw
        local apply = floor and floor(__psycoop_player_dmg_accum + 0.0001) or __psycoop_player_dmg_accum
        if apply < 1 and pct >= 100 then apply = 1 end
        if apply < 1 then return 0 end
        __psycoop_player_dmg_accum = __psycoop_player_dmg_accum - apply
        if __psycoop_player_dmg_accum < 0.0 then __psycoop_player_dmg_accum = 0.0 end
        return apply
    end

    function __psycoop_try_enter_downed(p, incomingDmg)
        if (__psycoop_ghost_state or 0) ~= 0 then return 1 end
        -- Losing all health puts this player out of the round, or out for a few seconds, instead of costing a life
        if (__psycoop_elim_rule == 1 or __psycoop_elim_rule == 3) and p and p.stats and p.stats.psiHealth and p.stats.psiHealth > 0 and
           (p.stats.psiHealth - incomingDmg) <= 0 and __psycoop_start_dying and __psycoop_start_dying() == 1 then
            if __psycoop_elim_rule == 3 then __psycoop_hud_msg("Knocked out! Back in 5 seconds.") end
            return 1
        end
        if __psycoop_coop_revive ~= 1 or (__psycoop_local_downed or 0) == 1 or (__psycoop_bleeding_out or 0) == 1 then return 0 end
        if not p or not p.stats or not p.stats.psiHealth then return 0 end
        if (p.stats.psiHealth - incomingDmg) > 0 then return 0 end
        -- Only enter Psychic Stasis when at least 1 remote teammate is alive in this map
        local has_mate = 0
        if __psycoop_puppets and next then
            local k, pup = next(__psycoop_puppets, nil)
            while k ~= nil do
                if pup and (not IsDead or IsDead(pup) ~= 1) and (__psycoop_puppet_downed[k] or 0) == 0 then
                    has_mate = 1
                    break
                end
                k, pup = next(__psycoop_puppets, k)
            end
        end
        if has_mate == 0 then return 0 end
        __psycoop_local_downed = 1
        __psycoop_downed_ticks = 600
        p.stats.psiHealth = 1
        if PausePlayerControls then PausePlayerControls(1) end
        __psycoop_play_sfx("AlertDefault")
        __psycoop_hud_msg("DOWNED! A teammate can walk up to revive you (20s)!")
        if __psycoop_queue_world_event and (__psycoop_level or "") ~= "" then
            __psycoop_queue_world_event("REV", __psycoop_level, "DOWN", "", 0)
        end
        return 1
    end

    function __psycoop_maybe_share_heal(delta)
        if __psycoop_shared_healing ~= 1 or (__psycoop_in_team_heal or 0) == 1 then return end
        if not delta or delta <= 0 then return end
        if (__psycoop_team_heal_cd or 0) > 0 then return end
        if (__psycoop_level or "") == "" then return end
        __psycoop_team_heal_cd = 18
        if __psycoop_queue_world_event then
            __psycoop_queue_world_event("TH", __psycoop_level, "team", "1", 1)
        end
    end

    function __psycoop_hook_player_damage_scale()
        if not Global or not Global.player then return end
        local p = Global.player
        if p.subtractHealth and not p.__psycoop_orig_sub_health then
            p.__psycoop_orig_sub_health = p.subtractHealth
            p.subtractHealth = function(self, amt, a2, a3)
                local orig = self and self.__psycoop_orig_sub_health
                if not orig then return end
                if (__psycoop_in_player_dmg_hook or 0) == 1 then
                    return orig(self, amt, a2, a3)
                end
                if (__psycoop_local_downed or 0) == 1 then return end
                if type(amt) == "number" and amt > 0 then
                    local scaled = __psycoop_scale_incoming_dmg(amt)
                    if scaled <= 0 then return end
)lua"
R"lua(                    if __psycoop_try_enter_downed(self, scaled) == 1 then return end
                    __psycoop_in_player_dmg_hook = 1
                    local res = orig(self, scaled, a2, a3)
                    __psycoop_in_player_dmg_hook = 0
                    return res
                end
                return orig(self, amt, a2, a3)
            end
        end
        if p.adjustHealth and not p.__psycoop_orig_adj_health then
            p.__psycoop_orig_adj_health = p.adjustHealth
            p.adjustHealth = function(self, delta, a2, a3)
                local orig = self and self.__psycoop_orig_adj_health
                if not orig then return end
                if (__psycoop_in_player_dmg_hook or 0) == 1 then
                    return orig(self, delta, a2, a3)
                end
                if type(delta) == "number" and delta < 0 then
                    if (__psycoop_local_downed or 0) == 1 then return end
                    local scaled = __psycoop_scale_incoming_dmg(-delta)
                    if scaled <= 0 then return end
                    if __psycoop_try_enter_downed(self, scaled) == 1 then return end
                    __psycoop_in_player_dmg_hook = 1
                    local res = orig(self, -scaled, a2, a3)
                    __psycoop_in_player_dmg_hook = 0
                    return res
                elseif type(delta) == "number" and delta > 0 then
                    __psycoop_maybe_share_heal(delta)
                end
                return orig(self, delta, a2, a3)
            end
        end
        if p.addHealth and not p.__psycoop_orig_add_health then
            p.__psycoop_orig_add_health = p.addHealth
            p.addHealth = function(self, delta, a2, a3)
                local orig = self and self.__psycoop_orig_add_health
                if not orig then return end
                if (__psycoop_in_player_dmg_hook or 0) == 1 then
                    return orig(self, delta, a2, a3)
                end
                if type(delta) == "number" and delta < 0 then
                    if (__psycoop_local_downed or 0) == 1 then return end
                    local scaled = __psycoop_scale_incoming_dmg(-delta)
                    if scaled <= 0 then return end
                    if __psycoop_try_enter_downed(self, scaled) == 1 then return end
                    __psycoop_in_player_dmg_hook = 1
                    local res = orig(self, -scaled, a2, a3)
                    __psycoop_in_player_dmg_hook = 0
                    return res
                elseif type(delta) == "number" and delta > 0 then
                    __psycoop_maybe_share_heal(delta)
                end
                return orig(self, delta, a2, a3)
            end
        end
    end

    function __psycoop_scale_non_lua_hp_hit(ent, rawAmt)
        if not ent then return rawAmt end
        return PsyCoopTweakEnemyHits(ent, rawAmt or 1, __psycoop_enemy_hp_pct or 100)
    end

    function __psycoop_emit_enemy_damage(ent, valStr, isNum)
        if not ent or __psycoop_remote_event == 1 then return end
        local ename = ent.Name
        local lvl = __psycoop_level or ""
        if type(ename) ~= "string" or ename == "" or lvl == "" then return end
        __psycoop_enemy_last_local_hit[ename] = __psycoop_level_age or 0
        -- Local player also builds threat against this boss/enemy
        local tkey = ename .. ":-1"
        local cur = __psycoop_enemy_threat[tkey] or 0.0
        cur = cur + 1200.0
        if cur > 4500.0 then cur = 4500.0 end
        __psycoop_enemy_threat[tkey] = cur
        if __psycoop_queue_world_event then
            __psycoop_queue_world_event("ED", lvl, ename, valStr, isNum)
        end
    end

    function __psycoop_hook_enemy_combat(ent)
        if not ent or type(ent) ~= "table" then return end
        local ename = ent.Name
        if type(ename) ~= "string" or ename == "" then return end
        __psycoop_tracked_enemies[ename] = ent
        __psycoop_apply_enemy_scaling(ent)
        if ent.__psycoop_combat_hooked == 1 then return end
        ent.__psycoop_combat_hooked = 1

        if ent.takeDamage and not ent.__psycoop_orig_take_damage then
            ent.__psycoop_orig_take_damage = ent.takeDamage
            ent.takeDamage = function(self, dmg, a2, a3, a4)
                local orig = self and self.__psycoop_orig_take_damage
                if not orig then return end
                if (__psycoop_in_enemy_dmg_hook or 0) == 1 then
                    return orig(self, dmg, a2, a3, a4)
                end
                if __psycoop_is_protected_animal and __psycoop_is_protected_animal(self) == 1 then
                    return
                end
                local amt = (type(dmg) == "number" and dmg > 0) and dmg or 1
                if __psycoop_remote_event == 0 then
                    __psycoop_emit_enemy_damage(self, tostring(amt), 1)
                end
                local scaled = __psycoop_scale_non_lua_hp_hit(self, amt)
                if scaled <= 0 then return end
                __psycoop_in_enemy_dmg_hook = 1
                local res = orig(self, scaled, a2, a3, a4)
                __psycoop_in_enemy_dmg_hook = 0
                if self.setHealthBar and type(self.HP) == "number" and type(self.maxHP) == "number" then
                    self:setHealthBar(self.HP, self.maxHP)
                end
                return res
            end
        end

        if ent.subtractHealthLevel and not ent.__psycoop_orig_sub_hl then
            ent.__psycoop_orig_sub_hl = ent.subtractHealthLevel
            ent.subtractHealthLevel = function(self, amt, a2, a3)
                local orig = self and self.__psycoop_orig_sub_hl
                if not orig then return end
                if (__psycoop_in_enemy_dmg_hook or 0) == 1 then
                    return orig(self, amt, a2, a3)
                end
                if __psycoop_is_protected_animal and __psycoop_is_protected_animal(self) == 1 then
                    return
                end
                local delta = (type(amt) == "number" and amt > 0) and amt or 1
                if __psycoop_remote_event == 0 then
                    __psycoop_emit_enemy_damage(self, "hl:" .. tostring(delta), 0)
                end
                local scaled = __psycoop_scale_non_lua_hp_hit(self, delta)
                if scaled <= 0 then return end
                __psycoop_in_enemy_dmg_hook = 1
                local res = orig(self, scaled, a2, a3)
                __psycoop_in_enemy_dmg_hook = 0
                return res
            end
        end

        if ent.onNewMoveMelee and not ent.__psycoop_orig_melee then
            ent.__psycoop_orig_melee = ent.onNewMoveMelee
            ent.onNewMoveMelee = function(self, a1, a2, a3)
                local orig = self and self.__psycoop_orig_melee
                if not orig then return end
                if (__psycoop_in_enemy_dmg_hook or 0) == 1 then
                    return orig(self, a1, a2, a3)
                end
                if __psycoop_is_protected_animal and __psycoop_is_protected_animal(self) == 1 then
                    return
                end
                if __psycoop_remote_event == 0 and not self.__psycoop_orig_take_damage then
                    __psycoop_emit_enemy_damage(self, "melee", 0)
                end
                local hits = __psycoop_scale_non_lua_hp_hit(self, 1)
                if hits <= 0 then return end
                __psycoop_in_enemy_dmg_hook = 1
                local res = orig(self, a1, a2, a3)
                if hits >= 2 then
                    local prev_re = __psycoop_remote_event
                    __psycoop_remote_event = 1
                    orig(self, a1, a2, a3)
                    __psycoop_remote_event = prev_re
                end
                __psycoop_in_enemy_dmg_hook = 0
                return res
            end
        end

        if ent.onPsiBlast and not ent.__psycoop_orig_psiblast then
            ent.__psycoop_orig_psiblast = ent.onPsiBlast
            ent.onPsiBlast = function(self, a1, a2, a3)
                local orig = self and self.__psycoop_orig_psiblast
                if not orig then return end
                if (__psycoop_in_enemy_dmg_hook or 0) == 1 then
                    return orig(self, a1, a2, a3)
                end
                if __psycoop_is_protected_animal and __psycoop_is_protected_animal(self) == 1 then
                    return
                end
                if __psycoop_remote_event == 0 and not self.__psycoop_orig_take_damage then
                    __psycoop_emit_enemy_damage(self, "psiblast", 0)
                end
                local hits = __psycoop_scale_non_lua_hp_hit(self, 1)
                if hits <= 0 then return end
                __psycoop_in_enemy_dmg_hook = 1
                local res = orig(self, a1, a2, a3)
                if hits >= 2 then
                    local prev_re = __psycoop_remote_event
                    __psycoop_remote_event = 1
                    orig(self, a1, a2, a3)
                    __psycoop_remote_event = prev_re
                end
                __psycoop_in_enemy_dmg_hook = 0
                return res
            end
        end
    end

    function __psycoop_apply_enemy_damage(lvl, entName, val, isNum)
        if not entName or entName == "" then return end
        if lvl and lvl ~= "" and lvl ~= (__psycoop_level or "") then return end
        local ent = __psycoop_tracked_enemies[entName]
        if (not ent) and FindScriptObject then
            ent = FindScriptObject(entName)
        end
        if not ent or (IsDead and IsDead(ent) == 1) then return end
        if __psycoop_is_protected_animal and __psycoop_is_protected_animal(ent) == 1 then return end
        -- Only enemies take remote hits, never the player, a puppet or a prop.
        if not __psycoop_tracked_enemies[entName] and __psycoop_is_combat_enemy and __psycoop_is_combat_enemy(ent) ~= 1 then return end
        __psycoop_hook_enemy_combat(ent)
        __psycoop_enemy_last_remote_hit[entName] = __psycoop_level_age or 0
        if isNum == 1 then
            local amt = tonumber and tonumber(val) or 1
            if not amt or amt <= 0 then amt = 1 end
            -- The host refuses hits above this; a game hit is never this big.
            if amt > 1000 then return end
            if ent.takeDamage then
                ent:takeDamage(amt)
            elseif ent.onDamage then
                ent:onDamage(amt)
            elseif ent.onNewMoveMelee then
                ent:onNewMoveMelee()
            end
        elseif val and strfind and strfind(val, "hl:", 1, 1) == 1 then
            local num_s = strsub and strsub(val, 4) or "1"
            local delta = tonumber and tonumber(num_s) or 1
            if not delta or delta <= 0 or delta > 100 then return end
            if ent.subtractHealthLevel then
                ent:subtractHealthLevel(delta)
            elseif ent.takeDamage then
                ent:takeDamage(delta)
            end
        elseif val == "psiblast" then
            if ent.onPsiBlast then
                ent:onPsiBlast()
            elseif ent.takeDamage then
                ent:takeDamage(1)
            elseif ent.onNewMoveMelee then
                ent:onNewMoveMelee()
            end
        else
            if ent.onNewMoveMelee then
                ent:onNewMoveMelee()
            elseif ent.takeDamage then
                ent:takeDamage(1)
            elseif ent.onPsiBlast then
                ent:onPsiBlast()
            end
        end
        if ent.setHealthBar and type(ent.HP) == "number" and type(ent.maxHP) == "number" then
            ent:setHealthBar(ent.HP, ent.maxHP)
        end
    end

    function __psycoop_enemy_scan_cb(ent)
        local is_ce = __psycoop_is_combat_enemy(ent)
        local is_pa = (__psycoop_is_passive_animal and __psycoop_is_passive_animal(ent) == 1) and 1 or 0
        local is_aa = (__psycoop_is_aggressive_animal and __psycoop_is_aggressive_animal(ent) == 1) and 1 or 0
        if is_ce == 1 or is_pa == 1 or is_aa == 1 then
            __psycoop_hook_enemy_combat(ent)
            if __psycoop_hook_animal_protection then
                __psycoop_hook_animal_protection(ent)
            end
            if __psycoop_pacify_enemy and __psycoop_should_pacify_enemy and __psycoop_should_pacify_enemy(ent) == 1 then
                __psycoop_pacify_enemy(ent)
            end
        end
    end

    -- Teammate Spectate Mode (Ghost Follow Camera, Lua 4.0: sin/cos take DEGREES)
)lua";

constexpr const char* kSharedLuaHelperChunk4a = R"lua(
    __psycoop_spectating = 0

    function __psycoop_spectate_tick(tx, ty, tz, tryaw)
        local p = Global and Global.player
        if not p then return end
        __psycoop_spectating = 1
        if __psycoop_set_ent_visible then
            __psycoop_set_ent_visible(p, 0)
            if __psycoop_local_avatar then
                __psycoop_set_ent_visible(__psycoop_local_avatar, 0)
            end
        end
        if SetPhysicsFlag then
            if PHYSICS_APPLYGRAVITY then SetPhysicsFlag(p, PHYSICS_APPLYGRAVITY, 0) end
            if PHYSICS_COLLIDER then SetPhysicsFlag(p, PHYSICS_COLLIDER, 0) end
            if PHYSICS_COLLIDEE then SetPhysicsFlag(p, PHYSICS_COLLIDEE, 0) end
            if PHYSICS_CHECKTRIGGERS then SetPhysicsFlag(p, PHYSICS_CHECKTRIGGERS, 0) end
        end
        local yaw = tryaw or 0
        local sx = tx
        local sz = tz
        if sin and cos then
            sx = tx - sin(yaw) * 220
            sz = tz - cos(yaw) * 220
        end
        local sy = ty + 140
        if SetPosition then SetPosition(p, sx, sy, sz) end
        if SetVelocity then SetVelocity(p, 0, 0, 0) end
        if SetOrientation then SetOrientation(p, 0, yaw, 0) end
    end

    function __psycoop_spectate_stop()
        __psycoop_spectating = 0
        local p = Global and Global.player
        if not p then return end
        if SetPhysicsFlag then
            if PHYSICS_APPLYGRAVITY then SetPhysicsFlag(p, PHYSICS_APPLYGRAVITY, 1) end
            if PHYSICS_COLLIDER then SetPhysicsFlag(p, PHYSICS_COLLIDER, 1) end
            if PHYSICS_COLLIDEE then SetPhysicsFlag(p, PHYSICS_COLLIDEE, 1) end
            if PHYSICS_CHECKTRIGGERS then SetPhysicsFlag(p, PHYSICS_CHECKTRIGGERS, 1) end
        end
        if __psycoop_set_ent_visible then
            if __psycoop_local_avatar then
                __psycoop_set_ent_visible(p, 0)
                __psycoop_set_ent_visible(__psycoop_local_avatar, 1)
            else
                __psycoop_set_ent_visible(p, 1)
            end
        end
        if __psycoop_ghost_state == 2 then __psycoop_ghost_body(1) end
    end

    -- Wake Collective Unconscious Domain inside CASA and move Raz to PlayerCULocator with all 10 doors open
    function __psycoop_finish_cu_entry()
        if (__psycoop_level or "") ~= "CASA" then return 0 end
        if (__psycoop_cu_entry_done or 0) == 1 then return 1 end
        if saved then
            if not saved.CA then saved.CA = {} end
            saved.CA.bPlayerLastInCU = 1
            if not saved.CASA then saved.CASA = {} end
            saved.CASA.SawCUIntro = 1
        end
        if Global and Global.save then
            Global:save('bPlayerLastInCU', 1, 'CA')
            Global:save('SawCUIntro', 1, 'CASA')
        end
        local p = Global and Global.player
        if not p or not FindScriptObject then return 0 end
        local loc = FindScriptObject('PlayerCULocator')
        if not loc then loc = FindScriptObject('CU_BBdoor') end
        if not loc then return 0 end
        local dom = GetEntityDomain and GetEntityDomain(loc) or nil
        if dom then
            if DomainSleep then DomainSleep(dom, 0) end
            if SetEntityDomain then
                SetEntityDomain(p, dom)
                if __psycoop_local_avatar then SetEntityDomain(__psycoop_local_avatar, dom) end
            end
        end
        if __psycoop_open_all_cu_doors then __psycoop_open_all_cu_doors() end
        if p.setEverything then
            p:setEverything(loc)
        elseif GetPosition and SetPosition then
            local lx, ly, lz = GetPosition(loc)
            if lx then SetPosition(p, lx, ly + 15, lz) end
        end
        if GetPosition and SetPosition then
            local lx, ly, lz = GetPosition(loc)
            if lx then
                SetPosition(p, lx, ly + 15, lz)
                if __psycoop_local_avatar then SetPosition(__psycoop_local_avatar, lx, ly + 15, lz) end
            end
        end
        if SetVelocity then SetVelocity(p, 0, 0, 0) end
        if Global.levelScript then
            local already_in_cu = (Global.levelScript.bPlayerInCU == 1)
            Global.levelScript.bPlayerInCU = 1
            if (not already_in_cu) and Global.levelScript.setState and Global.levelScript.stateGoToCU then
                Global.levelScript:setState('GoToCU')
            end
        end
        __psycoop_cu_entry_done = 1
        return 1
    end

    -- Spawn a synced visual proxy on Clients when Area Host syncs a dynamically-spawned enemy (e.g. Censor Portal)
    if __psycoop_npc_proxies == nil then __psycoop_npc_proxies = {} end
    function __psycoop_cleanup_npc_proxies()
        if __psycoop_npc_proxies and next then
            local k, pr = next(__psycoop_npc_proxies, nil)
            while k ~= nil do
                if pr and KillScript and (not IsDead or IsDead(pr) ~= 1) then
                    KillScript(pr)
                end
                k, pr = next(__psycoop_npc_proxies, k)
            end
        end
        __psycoop_npc_proxies = {}
        __psycoop_npc_targets = {}
    end

    function __psycoop_ensure_npc_proxy(name)
        if not name or name == "" or not SpawnScript or not LoadMesh then return nil end
        local low = strlower and strlower(name) or name
        local is_en = (strfind and (strfind(low, "censor", 1, 1) or strfind(low, "cougar", 1, 1)
            or strfind(low, "bear", 1, 1) or strfind(low, "demon", 1, 1) or strfind(low, "rat", 1, 1)
            or strfind(low, "enemy", 1, 1) or strfind(low, "hench", 1, 1) or strfind(low, "nightmare", 1, 1)))
        if not is_en then return nil end
        local ex = __psycoop_npc_proxies[name]
        if ex and (not IsDead or IsDead(ex) ~= 1) then return ex end
        local proxy = SpawnScript('Global.OtherEntities.Mover', 'PsyCoopEn_' .. name)
        if not proxy then proxy = SpawnScript('Global.Props.Geometry', 'PsyCoopEn_' .. name) end
        if not proxy then return nil end
        if LoadMesh(proxy, 'characters/censorlevel1.plb') then
            if LoadAnim then LoadAnim(proxy, 'anims/censor1l/idle1.jan', 0.1, 1) end
            __psycoop_make_visual_only(proxy)
            __psycoop_set_ent_visible(proxy, 1)
            __psycoop_npc_proxies[name] = proxy
            return proxy
        end
        if KillScript then KillScript(proxy) end
        return nil
    end

    -- Server-Wide Character Scale Modifier (50..175%)
    if __psycoop_player_scale_pct == nil then __psycoop_player_scale_pct = 100 end
    if __psycoop_ohko_prev_hp == nil then __psycoop_ohko_prev_hp = nil end

    function __psycoop_scale_entity(ent, sc)
        if ent then PsyCoopTweakSize(ent, sc) end
    end

)lua"
R"lua(    -- Some animations put the character below the ground: Jasper is made to sit in an opera box.
    -- This is how far to raise the model, in its own units before scaling, for each of them.
    __psycoop_lift_now = {}
    __psycoop_anim_lift = {
        ["anims/birdies/firestarting.jan"] = 15,
        ["anims/birdies/flinch.jan"] = 8,
        ["anims/birdies/flying.jan"] = 7,
        ["anims/birdies/flyingchirping.jan"] = 7,
        ["anims/boyd/boydmilkcrate/asmi_tk.jan"] = 32,
        ["anims/bull/damagedwhilerunning.jan"] = 9,
        ["anims/bunnydemon/damagefront.jan"] = 4,
        ["anims/bunnydemon/idle.jan"] = 6,
        ["anims/butcher/cleaverpulloutofground.jan"] = 13,
        ["anims/campkids/crying_maloof.jan"] = 34,
        ["anims/censor1l/burly_overheadattack.jan"] = 5,
        ["anims/censor1l/jump_loop.jan"] = 5,
        ["anims/censor2l/jump_end.jan"] = 6,
        ["anims/censor2l/jump_loop.jan"] = 9,
        ["anims/censor2l/shoot_attack.jan"] = 6,
        ["anims/coach/psycoop_walk.jan"] = 6,
        ["anims/cougar/walk.jan"] = 6,
        ["anims/crows/fly_loop.jan"] = 4,
        ["anims/demon/censor_take_damage_arms.jan"] = 33,
        ["anims/demon/demon_arms_out.jan"] = 33,
        ["anims/demon/demon_attack_arms.jan"] = 33,
        ["anims/demon/demon_breathe_arms.jan"] = 33,
        ["anims/demon/demon_walk_fwd.jan"] = 33,
        ["anims/edgar_teglee/psycoop_walk.jan"] = 39,
        ["anims/flamencodancer/fldancer_dance.jan"] = 14,
        ["anims/flowers/flowerflinch.jan"] = 6,
        ["anims/gloria/freakout_grabtrophy.jan"] = 5,
        ["anims/harpies/harpiesflying.jan"] = 5,
        ["anims/harpies/harpiesscreamloop.jan"] = 29,
        ["anims/jasper/breathidle.jan"] = 166,
        ["anims/jasper/breathidle_2.jan"] = 166,
        ["anims/jasper/confusion.jan"] = 166,
        ["anims/jasper/falling.jan"] = 798,
        ["anims/jasper/flyidle.jan"] = 478,
        ["anims/jasper/shoot.jan"] = 537,
        ["anims/jasper/talk_angry.jan"] = 166,
        ["anims/jasper/talk_calm.jan"] = 166,
        ["anims/luchalibre/tigercrouch_swipe.jan"] = 5,
        ["anims/lungfish/swim.jan"] = 95,
        ["anims/lungfish_citizens/psycoop_woman_jump.jan"] = 5,
        ["anims/lungfish_citizens/psycoop_woman_point.jan"] = 2,
        ["anims/lungfish_citizens/psycoop_woman_talk.jan"] = 2,
        ["anims/lungfish_citizens/zealot_jump.jan"] = 3,
        ["anims/meatcircus_bunny/alert_idle.jan"] = 7,
        ["anims/meatcircus_bunny/confusion.jan"] = 4,
        ["anims/meatcircus_bunny/eartwitch_idle.jan"] = 8,
        ["anims/meatcircus_bunny/pickupidle_eartwitch.jan"] = 7,
        ["anims/phantom/blocklight_loop.jan"] = 5,
        ["anims/phantom/psycoop_walk.jan"] = 29,
        ["anims/pokeylope/pokeylopebrainless.jan"] = 4,
        ["anims/rainbow_squirts/psireaction_combined.jan"] = 6,
        ["anims/razdad/evildad_unfold.jan"] = 12,
        ["anims/seagull/confusion_loop.jan"] = 24,
        ["anims/squirrel/punch_reaction.jan"] = 4,
        ["anims/squirrel/pushed_loop.jan"] = 11,
        ["anims/thistles/act1_loop.jan"] = 5,
        ["anims/ultracoach/ultracoachflycycle.jan"] = 7
    }

)lua"
R"lua(    -- who: "local" or a puppet id. Moves a third of the way each time, so a change of animation
    -- doesn't make the character jump.
    function __psycoop_ground_lift(who, anim, visualScale)
        local pct = __psycoop_player_scale_pct or 100
        if pct < 50 then pct = 50 elseif pct > 175 then pct = 175 end
        local want = (__psycoop_anim_lift[anim or ""] or 0) * (visualScale or 1.0) * pct / 100.0
        local now = __psycoop_lift_now[who]
        if now then
            now = now + (want - now) * 0.34
            if now - want < 0.5 and want - now < 0.5 then now = want end
        else
            now = want
        end
        __psycoop_lift_now[who] = now
        return now
    end

    function __psycoop_apply_player_scale()
        if not SetScale and not SetSkeletonScale then return end
        local sc = (__psycoop_player_scale_pct or 100) / 100.0
        if sc < 0.50 then sc = 0.50 elseif sc > 1.75 then sc = 1.75 end
        if Global and Global.player then
            __psycoop_scale_entity(Global.player, sc)
        end
        if __psycoop_local_avatar and (not IsDead or IsDead(__psycoop_local_avatar) ~= 1) then
            __psycoop_scale_entity(__psycoop_local_avatar, sc * (__psycoop_local_visual_scale or 1.0))
        end
        if __psycoop_puppets and next then
            local k, pup = next(__psycoop_puppets, nil)
            while k ~= nil do
                if pup and (not IsDead or IsDead(pup) ~= 1) then
                    __psycoop_scale_entity(pup, sc * (__psycoop_puppet_visual_scale[k] or 1.0))
                end
                k, pup = next(__psycoop_puppets, k)
            end
        end
    end

    function __psycoop_set_player_scale(scalePct)
        local s = scalePct or 100
        if s < 50 then s = 50 elseif s > 175 then s = 175 end
        __psycoop_player_scale_pct = s
        __psycoop_phys_dirty = 1
        __psycoop_apply_player_scale()
    end

    function __psycoop_tick_one_hit_ko()
        if not Global or not Global.player or not Global.player.stats then return end
        local p = Global.player
        local hp = p.stats.psiHealth
        if type(hp) ~= "number" then return end
        if (__psycoop_one_hit_ko or 0) ~= 1 or (__psycoop_local_downed or 0) == 1 or (__psycoop_ghost_state or 0) ~= 0 then
            __psycoop_ohko_prev_hp = hp
            return
        end
        if __psycoop_ohko_prev_hp ~= nil and hp < __psycoop_ohko_prev_hp and hp > 0 then
            __psycoop_ohko_prev_hp = 0
            if __psycoop_try_enter_downed and __psycoop_try_enter_downed(p, 9999) == 1 then
                return
            end
            __psycoop_in_player_dmg_hook = 1
            if p.__psycoop_orig_sub_health then p:__psycoop_orig_sub_health(9999)
            elseif p.subtractHealth then p:subtractHealth(9999)
            elseif p.__psycoop_orig_adj_health then p:__psycoop_orig_adj_health(-9999)
            elseif p.adjustHealth then p:adjustHealth(-9999)
            else p.stats.psiHealth = 0 end
            __psycoop_in_player_dmg_hook = 0
            return
        end
        __psycoop_ohko_prev_hp = hp
    end

    function __psycoop_stop_fx_slot(slot)
        local fx = __psycoop_fx_live and __psycoop_fx_live[slot]
        local pool = __psycoop_fx_pool and __psycoop_fx_pool[slot]
        if fx then
            if not IsDead or IsDead(fx) ~= 1 then
                if fx.stop then fx:stop() end
                if fx.attachTo then fx:attachTo(nil) end
                if pool and pool.put then
                    pool:put(fx)
                elseif fx.killSelf then
                    fx:killSelf()
                elseif KillScript then
                    KillScript(fx)
                end
            end
        end
        if __psycoop_fx_live then __psycoop_fx_live[slot] = nil end
        if __psycoop_fx_exp then __psycoop_fx_exp[slot] = nil end
        if __psycoop_fx_pool then __psycoop_fx_pool[slot] = nil end
    end

    function __psycoop_reap_fx(forceAll)
        if not __psycoop_fx_live then return end
        local age = __psycoop_level_age or 0
        local i = 1
        while i <= 4 do
            local fx = __psycoop_fx_live[i]
            if fx and (forceAll == 1 or age >= (__psycoop_fx_exp[i] or 0)) then
                __psycoop_stop_fx_slot(i)
            end
            i = i + 1
        end
    end

    function __psycoop_burst_fx(fxClass, x, y, z, ry)
        if not fxClass or fxClass == "" then return end
        __psycoop_reap_fx(0)
        if not __psycoop_fx_live then __psycoop_fx_live = {} end
        if not __psycoop_fx_exp then __psycoop_fx_exp = {} end
        if not __psycoop_fx_pool then __psycoop_fx_pool = {} end
        local slot = (__psycoop_fx_ring or 0) + 1
        if slot > 4 then slot = 1 end
        __psycoop_fx_ring = slot
        -- Always stop and recycle/kill the previous occupant of this ring slot so
        -- continuous emitters such as FireStartFX do not leak on the ground.
        __psycoop_stop_fx_slot(slot)
        local fx = nil
        local pool = nil
        if Global and Global.levelScript and Global.levelScript.getPool then
            local p = Global.levelScript:getPool(fxClass)
            if p and p.get then
                fx = p:get()
                if fx then pool = p end
            end
        end
        if (not fx) and SpawnScript then
            fx = SpawnScript(fxClass, 'PsyCoopPFX')
        end
        if not fx then return end
        __psycoop_fx_live[slot] = fx
        __psycoop_fx_pool[slot] = pool
        __psycoop_fx_exp[slot] = (__psycoop_level_age or 0) + 26
        if SetPosition then SetPosition(fx, x, y, z) end
        if SetOrientation and ry then SetOrientation(fx, 0, ry, 0) end
        if fx.run then
            fx:run()
        elseif fx.runThenPool then
            fx:runThenPool()
        end
    end

    -- Per-Mode / Per-Role 3-Slot PSI Power Loadout (binary-verified MapPowerToButton + kQUICKPICK_*)
    if __psycoop_pending_loadout == nil then __psycoop_pending_loadout = nil end
    if __psycoop_sky_drop == nil then __psycoop_sky_drop = 0 end
    if __psycoop_sky_drop_ticks == nil then __psycoop_sky_drop_ticks = 0 end

    function __psycoop_tick_power_loadout()
        local lo = __psycoop_pending_loadout
        if not lo or not MapPowerToButton or not Global or not Global.player then return end
        local lvl = __psycoop_level or ""
        if lvl == "" or lvl == "STMU" or lvl == "MENU" or lvl == "INIT" or lvl == "ST00" then return end
        if (__psycoop_level_age or 0) < 15 then return end
        local slots = { kQUICKPICK_TRIGR or 2, kQUICKPICK_WHITE or 1, kQUICKPICK_BLACK or 0 }
        local pwrs = { lo[1], lo[2], lo[3] }
        local forceUnlock = lo[4] or 0
        local i = 1
        while i <= 3 do
            local p = pwrs[i]
            if type(p) == "number" and p >= 0 and p <= 7 then
                if forceUnlock == 1 and EnablePower then
                    if not IsPowerEnabled or IsPowerEnabled(p) ~= 1 then
                        EnablePower(p, 0)
                    end
                end
                if forceUnlock == 1 or (not IsPowerEnabled) or IsPowerEnabled(p) == 1 then
                    MapPowerToButton(p, slots[i])
                end
            end
            i = i + 1
        end
        __psycoop_pending_loadout = nil
    end

    function __psycoop_set_power_loadout(p1, p2, p3, forceUnlock)
        __psycoop_pending_loadout = { p1, p2, p3, forceUnlock or 0 }
        __psycoop_tick_power_loadout()
    end

    -- Battle Royale Slow Sky-Drop: lifts player above drop zone and slows fall velocity so everyone glides in!
    function __psycoop_set_sky_drop(active, dx, dy, dz)
        if active == 1 then
            __psycoop_sky_drop = 1
            __psycoop_sky_drop_ticks = 0
            if Global and Global.player then
                local p = Global.player
                if SetPosition and dx and dy and dz and (dx ~= 0 or dy ~= 0 or dz ~= 0) then
)lua"
R"lua(                    SetPosition(p, dx, dy, dz)
                end
                if SetVelocity then SetVelocity(p, 0, -90, 0) end
                if SetPhysicsFlag and PHYSICS_ENHANCED_GRAVITY then
                    PsyCoopTweakGravityOff = 1
                    SetPhysicsFlag(p, PHYSICS_ENHANCED_GRAVITY, 0)
                end
                if SetPhysicsConstant and PHYSICS_GRAVITY then
                    SetPhysicsConstant(p, PHYSICS_GRAVITY, -210.0)
                end
            end
        else
            if __psycoop_sky_drop == 1 then
                __psycoop_sky_drop = 0
                __psycoop_phys_dirty = 1
                if __psycoop_apply_player_physics then __psycoop_apply_player_physics() end
            end
        end
    end

    function __psycoop_tick_sky_drop()
        if (__psycoop_sky_drop or 0) ~= 1 then return end
        if not Global or not Global.player then return end
        local p = Global.player
        __psycoop_sky_drop_ticks = (__psycoop_sky_drop_ticks or 0) + 1
        if SetPhysicsFlag and PHYSICS_ENHANCED_GRAVITY then
            SetPhysicsFlag(p, PHYSICS_ENHANCED_GRAVITY, 0)
        end
        if SetPhysicsConstant and PHYSICS_GRAVITY then
            SetPhysicsConstant(p, PHYSICS_GRAVITY, -210.0)
        end
        if GetVelocity and SetVelocity then
            local vx, vy, vz = GetVelocity(p)
            if vy then
                if vy < -150.0 then
                    SetVelocity(p, vx or 0, -150.0, vz or 0)
                elseif __psycoop_sky_drop_ticks > 35 and vy > -8.0 and vy < 8.0 then
                    -- Landed cleanly on terrain: release slow-fall early so player can fight immediately!
                    __psycoop_set_sky_drop(0, 0, 0, 0)
                end
            end
        end
    end

    if __psycoop_enemies_attack == nil then __psycoop_enemies_attack = 1 end
    if __psycoop_attack_passive_animals == nil then __psycoop_attack_passive_animals = 1 end
    if __psycoop_peaceful_aggressive_animals == nil then __psycoop_peaceful_aggressive_animals = 0 end

    function __psycoop_set_enemies_attack(enabled)
        __psycoop_enemies_attack = (enabled == 1) and 1 or 0
    end

    function __psycoop_set_wildlife_rules(atkPassive, peacefulAgg)
        __psycoop_attack_passive_animals = (atkPassive == 1) and 1 or 0
        __psycoop_peaceful_aggressive_animals = (peacefulAgg == 1) and 1 or 0
    end

    function __psycoop_is_passive_animal(ent)
        if not ent or type(ent) ~= "table" then return 0 end
        if ent == (Global and Global.player) or ent == __psycoop_local_avatar then return 0 end
        local en = strlower and strlower(ent.Name or "") or ""
        local et = strlower and strlower(ent.Type or "") or ""
        if en == "" and et == "" then return 0 end
        if not strfind then return 0 end
        if strfind(en, "psycoop", 1, 1) or strfind(en, "lungfish", 1, 1) or strfind(et, "lungfish", 1, 1)
           or strfind(en, "demonbunny", 1, 1) or strfind(et, "demonbunny", 1, 1)
           or strfind(en, "whistle", 1, 1) or strfind(en, "feather", 1, 1)
           or strfind(en, "statue", 1, 1) or strfind(en, "dinner", 1, 1)
           or strfind(et, "scavengersquirrel", 1, 1)
           or strfind(en, "gibs", 1, 1) or strfind(en, "hat", 1, 1)
           or strfind(et, "props.", 1, 1) or strfind(et, "collectibles.", 1, 1) or strfind(et, "triggers.", 1, 1) then
            return 0
        end
        local s = en .. " " .. et
        if strfind(s, "squirrel", 1, 1) or strfind(s, "birdie", 1, 1) or strfind(s, "cutebird", 1, 1)
           or strfind(s, "ca_bird", 1, 1) or strfind(s, "seagull", 1, 1) or strfind(s, "crow", 1, 1) or strfind(s, "bunny", 1, 1)
           or strfind(s, "rabbit", 1, 1) or strfind(s, "frog", 1, 1) or strfind(s, "deer", 1, 1)
           or strfind(s, "butterfly", 1, 1) or strfind(s, "turtle", 1, 1) or strfind(s, "duck", 1, 1)
           or strfind(s, "chipmunk", 1, 1) or strfind(s, "critter", 1, 1) or strfind(s, "gopher", 1, 1)
           or strfind(s, "pigeon", 1, 1) or strfind(s, "fish", 1, 1) then
            return 1
        end
        return 0
    end

    function __psycoop_is_aggressive_animal(ent)
        if not ent or type(ent) ~= "table" then return 0 end
        if ent == (Global and Global.player) or ent == __psycoop_local_avatar then return 0 end
        local en = strlower and strlower(ent.Name or "") or ""
        local et = strlower and strlower(ent.Type or "") or ""
        if en == "" and et == "" then return 0 end
        if not strfind then return 0 end
        if strfind(en, "psycoop", 1, 1) or strfind(en, "teddybear", 1, 1) or strfind(et, "teddybear", 1, 1)
           or strfind(en, "lungfish", 1, 1) or strfind(et, "lungfish", 1, 1)
           or strfind(et, "props.", 1, 1) or strfind(et, "collectibles.", 1, 1) or strfind(et, "triggers.", 1, 1) then
            return 0
        end
        local s = en .. " " .. et
        if strfind(s, "bear", 1, 1) or strfind(s, "cougar", 1, 1) or strfind(s, "as_rat", 1, 1)
           or strfind(s, "confusionrat", 1, 1) or strfind(s, "enemies.rat", 1, 1) or strfind(s, "rat_", 1, 1)
           or strfind(s, "_rat", 1, 1) or strfind(s, "demonbunny", 1, 1) or strfind(s, "spider", 1, 1)
           or strfind(s, "wolf", 1, 1) or strfind(s, "snake", 1, 1) or strfind(s, "shark", 1, 1)
           or strfind(s, "wasp", 1, 1) or strfind(s, "beehive", 1, 1) then
            return 1
        end
        return 0
    end

    function __psycoop_is_protected_animal(ent)
        if not ent then return 0 end
        if (__psycoop_attack_passive_animals or 1) == 0 and __psycoop_is_passive_animal(ent) == 1 then
            return 1
        end
        if (__psycoop_peaceful_aggressive_animals or 0) == 1 and __psycoop_is_aggressive_animal(ent) == 1 then
            return 1
        end
        return 0
    end

    function __psycoop_should_pacify_enemy(ent)
        if not ent then return 0 end
        if (__psycoop_enemies_attack or 1) == 0 then return 1 end
        if (__psycoop_peaceful_aggressive_animals or 0) == 1 and __psycoop_is_aggressive_animal(ent) == 1 then
            return 1
        end
        return 0
    end

    function __psycoop_wrap_ani(ent, mname)
        local orig_fn = ent[mname]
        if type(orig_fn) ~= "function" then return end
        ent[mname] = function(self, a1, a2, a3, a4)
            if __psycoop_is_protected_animal and __psycoop_is_protected_animal(self) == 1 then
                return
            end
            return %orig_fn(self, a1, a2, a3, a4)
        end
    end

    function __psycoop_hook_animal_protection(ent)
        if not ent or type(ent) ~= "table" then return end
        if ent.__psycoop_animal_hooked == 1 then return end
        if __psycoop_is_passive_animal(ent) ~= 1 and __psycoop_is_aggressive_animal(ent) ~= 1 then return end
        ent.__psycoop_animal_hooked = 1
        local methods = {
            "onDamage", "onFirestart", "onFireStart", "onPyrokinesis",
            "onConfusion", "onTelekinesis", "onTKPickup", "onTKThrow",
            "onMelee", "onAttack", "onPlayerCollide"
        }
        local i = 1
        while i <= 11 do
            __psycoop_wrap_ani(ent, methods[i])
            i = i + 1
        end
    end

    -- Hooks an animal before the shared Lua changes it, so that putting it back keeps the hooks.
    function PsyCoopTweakBeforeChange(ent)
        if type(ent.Name) == "string" and ent.Name ~= "" then
            __psycoop_hook_enemy_combat(ent)
            __psycoop_hook_animal_protection(ent)
        end
    end

    function __psycoop_set_shared_tweaks(list)
        PsyCoopTweakTweaks = list
    end

    -- About once a second, like the launcher.
    function __psycoop_tick_shared_tweaks()
        __psycoop_shared_ticks = (__psycoop_shared_ticks or 0) + 1
        if __psycoop_shared_ticks < 60 and PsyCoopTweakRead == PsyCoopTweakTweaks then return end
        __psycoop_shared_ticks = 0
        if PsyCoopTweakTweaks then PsyCoopTweakRun() end
    end

    function __psycoop_pacify_enemy(ent)
        if not ent or __psycoop_should_pacify_enemy(ent) ~= 1 then return 0 end
        -- The shared Lua calms bears and cougars, because they need to keep their target.
        if not (type(ent.Type) == "string" and PsyCoopTweakPredators[strlower(ent.Type)]) then
            PsyCoopTweakCalmEnemy(ent)
        end
        return 1
    end
)lua";

constexpr const char* kSharedLuaHelperChunkMenu = R"lua(
    -- The multiplayer main menu: the brain level's own doors, with our labels (src/ui/brain_menu.h).
    -- Doors count from New Game, left to right: 1 Join, 2 Player, 3 Host, 4 the game's own Options.
    __psycoop_menu_door = 0
    __psycoop_menu_jump = 0
    __psycoop_menu_paused = 0

    -- The game leaves out the Continue and Load doors until there's a saved game
    function __psycoop_brain_menu_add_door(ls, n, name, mesh, trigger)
        if ls.Doors[n] then return end
        ls.Doors[n] = SpawnScript('Global.Props.Geometry', name, "self.meshName = 'Levels/Menu/Props/" .. mesh .. "' self.firestartResistance = 1")
        if ls.Doors[n] and SetPhysicsFlag and PHYSICS_COLLIDEE then SetPhysicsFlag(ls.Doors[n], PHYSICS_COLLIDEE, 0) end
        RegisterTriggerVolume(ls, trigger)
    end

    function __psycoop_brain_menu_install(ls)
        if not (ls.onItemSelected and ls.setState and ls.Doors and ls.Doors[1] and ls.DoorCrackedIdleAnim and ls.DoorCrackedIdleAnim[4]) then return end
        ls.__psycoop_brain = 1
        __psycoop_menu_door = 0
        __psycoop_menu_jump = 0
        __psycoop_menu_paused = 0
        -- Put the camera and Raz back first, or the next turn would save the turned Raz and the
        -- lowered camera as the originals
        if __psycoop_brain_menu_turn then __psycoop_brain_menu_turn(-1) end
        __psycoop_menu_turn = 0
        __psycoop_menu_turning = 0
        __psycoop_menu_turn_from = nil
        __psycoop_brain_menu_add_door(ls, 2, 'mainDoor2', 'Door2.plb', 'tv_door3')
        __psycoop_brain_menu_add_door(ls, 3, 'mainDoor1', 'Door1.plb', 'tv_door2')
        ls.bProfileExist = 1
        ls.__psycoop_orig_item = ls.onItemSelected
        ls.onItemSelected = function(self, x)
            local door = self.currentDoor
            if door == 4 then
                self.__psycoop_orig_item(self, x)
            elseif door and __psycoop_menu_paused ~= 1 and __psycoop_menu_jump == 0 then
                __psycoop_menu_door = door
            end
        end
        if not __psycoop_orig_menu_pick then
            -- The jump ends here. Only Options goes on to the game: the other doors are ours.
            __psycoop_orig_menu_pick = MainMenuProcessSelection
            MainMenuProcessSelection = function(n)
                if n == 4 then
                    __psycoop_orig_menu_pick(n)
                else
                    __psycoop_menu_jump = 2
                end
            end
        end
    end

    -- pause: 1 keeps Raz and the doors still under a panel, 0 lets go, -1 leaves both as they are
    function __psycoop_brain_menu_tick(pause)
        local text = Global and Global.StringTable and Global.StringTable.Global
        if text and text.GLZZ001TO ~= "Press /AButton/ to Join a Game" then
            text.GLZZ001TO = "Press /AButton/ to Join a Game"
            text.GLZZ002TO = "Press /AButton/ for Profile & Options"
            text.GLZZ003TO = "Press /AButton/ to Host a Game"
        end
        local ls = Global and Global.levelScript
        if not ls then return end
        if ls.__psycoop_brain ~= 1 then __psycoop_brain_menu_install(ls) end
        if ls.__psycoop_brain ~= 1 or pause == -1 or pause == __psycoop_menu_paused then return end
        if ls.bStartPressed ~= 1 or not Global.player then return end
        __psycoop_menu_paused = pause
        PauseMenuControlHandler(pause)
        if pause == 1 then
            Global.player:doNothing()
        else
            Global.player:setNewAction('Stand')
        end
    end

    -- Turns the character on show in Choose a Character so it can be seen from every side. deg is
    -- 0 to 359, or -1 to face the way it was. It turns upright around the vertical, without the tilt
    -- of the curved brain, or it would swing into the surface. A model in place of Raz is turned as
    -- it follows him; Raz himself is turned here, and put back afterwards.
    __psycoop_menu_turn = 0
    __psycoop_menu_turning = 0

    -- Choose a Character shows the character close up, to the right of the list, through a scripted
    -- camera on a slot of its own. The brain's walking camera is left alone and is back as soon as
    -- the panel closes. on: 1 or 0.
    -- The camera type must be kCAMERA_SCRIPT (1), as the game's own title shot uses. Type 0 is the
    -- developers' fly camera: while it is on, the game ignores every camera call from a script, so
    -- it can be neither aimed nor switched off again.
    -- It looks along the same line as the walking camera, only from nearer: that line is known to
    -- be clear, while from a lower camera the curve of the brain hides whoever stands on it.
    __psycoop_menu_cam = nil
    function __psycoop_brain_menu_camera(on)
        if on == 1 then
            if __psycoop_menu_cam then return end
            local p = Global and Global.player
            if not p or (IsDead and IsDead(p) == 1) then return end
            if not (sqrt and GetCurrentCamera and SetCurrentCamera and SetCamera and SetCameraPosition
               and SetCameraOrientation and GetPosition and GetCameraPosition) then return end
            local prev = GetCurrentCamera()
            local px, py, pz = GetPosition(p)
            local cx, cy, cz = GetCameraPosition()
            if not (prev and px and py and pz and cx and cy and cz) then return end
            -- From the walking camera to the middle of the character
            local dx, dy, dz = px - cx, py + 95 - cy, pz - cz
            local flat = sqrt(dx * dx + dz * dz)
            local far = sqrt(flat * flat + dy * dy)
            if flat < 50 then return end -- straight overhead: no way round to tell
            -- atan in degrees for 0 to 1, good to a fraction of a degree
            local atan01 = function(v) return v * (45 - (v - 1) * (14 + 3.83 * v)) end
            local angle = function(o, a, f) -- of a right triangle with sides o and a, both 0 or more
                if o <= a then return f(o / a) end
                return 90 - f(a / o)
            end
            local ax, ay, az = dx, dy, dz
            if ax < 0 then ax = -ax end
            if ay < 0 then ay = -ay end
            if az < 0 then az = -az end
            -- At yaw 0 a camera looks along -z, and it turns towards -x as yaw grows
            local yaw = angle(ax, az, atan01)
            if dz > 0 then yaw = 180 - yaw end
            if dx > 0 then yaw = 360 - yaw end
            local pitch = angle(ay, flat, atan01)
            if dy < 0 then pitch = -pitch end
            -- At the game's usual field of view this shows about 350 units from top to bottom, with
            -- the character midway between the middle and the right edge
            local dist, side = 360, 155
            if dist > far * 0.9 then
                side = side * far * 0.9 / dist
                dist = far * 0.9
            end
            local fov = GetCameraFieldOfView and GetCameraFieldOfView()
            __psycoop_menu_cam = {prev = prev}
            SetCurrentCamera((prev == 2) and 3 or 2)
            SetCamera(1, 1)
            if fov and SetCameraFieldOfView then SetCameraFieldOfView(fov) end
            SetCameraOrientation(pitch, yaw, 0)
            -- Back from the character along the line of sight, then left, which puts them on the right
            SetCameraPosition(px - dx / far * dist + dz / flat * side, py + 95 - dy / far * dist,
                              pz - dz / far * dist - dx / flat * side)
        elseif __psycoop_menu_cam then
            local prev = __psycoop_menu_cam.prev
            __psycoop_menu_cam = nil
            SetCurrentCamera(prev)
        end
    end

    -- How solid the character on the brain is, 0 to 100, for fading between characters
    function __psycoop_brain_menu_fade(pct)
        if not SetEntityAlpha or not Global or not Global.player then return end
        if __psycoop_local_avatar then
            SetEntityAlpha(__psycoop_local_avatar, pct / 100, 0)
            pct = 100 -- Raz is hidden, and must be solid when he comes back
        end
        SetEntityAlpha(Global.player, pct / 100, 0)
    end

    function __psycoop_brain_menu_turn(deg)
        __psycoop_brain_menu_camera(deg >= 0 and 1 or 0)
        local p = Global and Global.player
        if not p or not GetOrientation or not SetOrientation then return end
        local from = __psycoop_menu_turn_from
        if deg < 0 or __psycoop_local_avatar then
            if from then SetOrientation(p, from[1], from[2], from[3]) end
            __psycoop_menu_turn_from = nil
            __psycoop_menu_turn = 0
            __psycoop_menu_turning = 0
            if deg >= 0 then
                __psycoop_menu_turn = deg
                __psycoop_menu_turning = 1
            end
            return
        end
        if not from then
            local rx, ry, rz = GetOrientation(p)
            if not ry then return end
            from = {rx, ry, rz}
            __psycoop_menu_turn_from = from
        end
        local ty = from[2] + deg
        if ty >= 360 then ty = ty - 360 end
        SetOrientation(p, 0, ty, 0)
    end

    function __psycoop_brain_menu_jump()
        __psycoop_brain_menu_camera(0)
        __psycoop_menu_jump = 2
        local ls = Global and Global.levelScript
        if ls and ls.__psycoop_brain == 1 and ls.currentDoor and ls.currentDoor ~= 4 then
            __psycoop_menu_jump = 1
            __psycoop_menu_paused = 0
            ls:setState('JumpToDoor')
        end
    end
)lua";

// Floor Is Lava's surface. The game has no lava model that every map loads, so this is the thought
// bubble, which every map does load, squashed into a wide red sheet that follows the camera. The
// bubble is see-through from above, so two more sheets under it thicken the red while it can hurt.
constexpr const char* kSharedLuaHelperChunkLava = R"lua(
    __psycoop_lava_ents = {}

    -- y is the height that eliminates players. hot is 1 while it can, and 0 between waves.
    -- out lists the players who are already out, as ",1,3,".
    function __psycoop_set_lava(y, hot, out)
        if not __psycoop_lava_y then
            __psycoop_lava_show_y = y - 120
            __psycoop_lava_tries = 0
        end
        __psycoop_lava_y = y
        __psycoop_lava_hot = hot
        __psycoop_lava_out = out or ","
        __psycoop_lava_paint = 0
    end

    function __psycoop_clear_lava()
        local i = 1
        while i <= 3 do
            __psycoop_safe_kill(__psycoop_lava_ents[i])
            i = i + 1
        end
        __psycoop_lava_ents = {}
        __psycoop_lava_y = nil
    end

    -- Collectibles are where the game means players to go, so the highest one shows how high they can get,
    -- and the lowest ones where a round could start
    function __psycoop_heights_cb(ent)
        if not ent or type(ent) ~= "table" or not strfind or not strlower then return end
        if IsDead and IsDead(ent) == 1 then return end
        local n = strlower(ent.Name or "")
        if strfind(n, "psycoop", 1, 1) then return end
        if not (strfind(strlower(ent.Type or ""), "collectibles.", 1, 1) or strfind(n, "figment", 1, 1)
           or strfind(n, "psicard", 1, 1) or strfind(n, "arrowhead", 1, 1) or strfind(n, "baggage", 1, 1)) then
            return
        end
        local x, y, z = GetPosition(ent)
        if not x or (x * x + y * y + z * z) < 10.0 then return end
        if not __psycoop_heights_top or y > __psycoop_heights_top then __psycoop_heights_top = y end
        -- The five lowest, lowest first, at least 3 m apart
        local low = __psycoop_heights_low
        local i = 1
        while low[i] do
            local dx, dz = low[i].x - x, low[i].z - z
            if dx * dx + dz * dz < 90000 then
                if y >= low[i].y then return end
                while low[i] do
                    low[i] = low[i + 1]
                    i = i + 1
                end
                i = 0
            end
            i = i + 1
        end
        i = 5
        while i >= 1 and (not low[i] or low[i].y > y) do
            low[i + 1] = low[i]
            i = i - 1
        end
        if i < 5 then low[i + 1] = {x = x, y = y, z = z} end
        low[6] = nil
    end

    function __psycoop_scan_heights()
        __psycoop_highest_item = ""
        __psycoop_heights_top = nil
        __psycoop_heights_low = {}
        if not Global or not Global.player or not GetPosition or not ForEachEntityInRadius then return end
        local px, py, pz = GetPosition(Global.player)
        if not px then return end
        ForEachEntityInRadius(px, py, pz, 8000, __psycoop_heights_cb)
        if not __psycoop_heights_top then return end
        __psycoop_highest_item = "" .. __psycoop_heights_top
        local i = 1
        while __psycoop_heights_low[i] do
            local s = __psycoop_heights_low[i]
            __psycoop_highest_item = __psycoop_highest_item .. ";" .. s.x .. "," .. s.y .. "," .. s.z
            i = i + 1
        end
    end

    function __psycoop_make_lava(i)
        local ent = __psycoop_spawn_fx_prop('PsyCoopLava_' .. i, 'characters/thoughtbubble.plb')
        if not ent then return nil end
        if LoadAnim then LoadAnim(ent, 'anims/thought_bubble/ballstatic.jan', 0, 1) end
        -- Measure the model at its normal size, then make it 300 m across and 12 cm thick
        local ex, ey, ez
        if GetBoundingBox then
            local cx, cy, cz
            cx, cy, cz, ex, ey, ez = GetBoundingBox(ent)
        end
        if not ex or ex < 5 or ex > 500 then ex = 60 end
        if not ey or ey < 5 or ey > 500 then ey = 60 end
        if not ez or ez < 5 or ez > 500 then ez = 60 end
        if SetScale then SetScale(ent, 15000 / ex, 6 / ey, 15000 / ez) end
        return ent
    end

    function __psycoop_tick_lava()
        if not __psycoop_lava_y or not SetScale or not SetPosition then return end
        if (__psycoop_level_age or 0) < 30 then return end
        local i = 1
        while i <= 3 do
            local ent = __psycoop_lava_ents[i]
            if not ent or (IsDead and IsDead(ent) == 1) then
                __psycoop_lava_ents[i] = nil
                -- If one can't be made, the others still move
                if __psycoop_lava_tries < 9 then
                    __psycoop_lava_tries = __psycoop_lava_tries + 1
                    __psycoop_lava_ents[i] = __psycoop_make_lava(i)
                    __psycoop_lava_paint = 0
                end
            end
            i = i + 1
        end
        -- Rise into place between waves. While it can hurt, it is exactly where the host says.
        local gap = __psycoop_lava_y - __psycoop_lava_show_y
        if __psycoop_lava_hot == 1 or (gap < 0.5 and gap > -0.5) then
            __psycoop_lava_show_y = __psycoop_lava_y
        else
            __psycoop_lava_show_y = __psycoop_lava_show_y + gap * 0.05
        end
        local x, y, z
        if GetCameraPosition then x, y, z = GetCameraPosition() end
        if not x and Global and Global.player and GetPosition then x, y, z = GetPosition(Global.player) end
        if not x then return end
        i = 1
        while i <= 3 do
            local ent = __psycoop_lava_ents[i]
            -- The top sheet is 6 units thick above its middle, and the others are just under it
            if ent then SetPosition(ent, x, __psycoop_lava_show_y - 6 - (i - 1) * 4, z) end
            if ent and __psycoop_lava_paint <= 0 then
                if __psycoop_lava_hot == 1 then
                    if SetEntityColor then SetEntityColor(ent, 1.0, 0.10, 0.0) end
                    if SetEntityAlpha then SetEntityAlpha(ent, 0.9, 0) end
                    __psycoop_set_ent_visible(ent, 1)
                else
                    if SetEntityColor then SetEntityColor(ent, 0.8, 0.15, 0.05) end
                    if SetEntityAlpha then SetEntityAlpha(ent, 0.45, 0) end
                    __psycoop_set_ent_visible(ent, i == 1 and 1 or 0)
                end
            end
            i = i + 1
        end
        if __psycoop_lava_paint <= 0 then __psycoop_lava_paint = 60 end
        __psycoop_lava_paint = __psycoop_lava_paint - 1
    end
)lua";

// Keeps players on the round's map. A script that leaves a map has often faded the screen and taken the
// controls away by the time it asks for the next one, so ignoring it could leave the player stuck. It
// gets the round's map instead, and the player goes back to where they were before the exit.
constexpr const char* kSharedLuaHelperChunkExits = R"lua(
    if __psycoop_locked_map == nil then __psycoop_locked_map = "" end
    if __psycoop_own_warp == nil then __psycoop_own_warp = 0 end
    if __psycoop_trail == nil then __psycoop_trail = {} end

    function __psycoop_norm_map(m)
        if type(m) ~= "string" then return "" end
        if strupper then m = strupper(m) end
        if gsub then m = gsub(m, "_NIGHT$", "") end
        return m
    end

    if LoadNewLevel and not __psycoop_orig_load_level then
        __psycoop_orig_load_level = LoadNewLevel
        LoadNewLevel = function(...)
            local lock = __psycoop_locked_map or ""
            local to = arg[1]
            if type(to) == "string" and strupper then to = strupper(to) end
            -- The main menu (STMU) is always open, so anyone can quit
            local lockNorm = __psycoop_norm_map(lock)
            local toNorm = __psycoop_norm_map(to)
            if lockNorm ~= "" and __psycoop_own_warp ~= 1 and type(to) == "string" and
               toNorm ~= lockNorm and not (strfind and strfind(__psycoop_round_maps or "", "," .. toNorm .. ",", 1, 1)) and
               not (strfind and strfind(to, "STMU", 1, 1)) then
                local cur = __psycoop_level or ""
                local curNorm = __psycoop_norm_map(cur)
                local target = (curNorm == lockNorm and cur ~= "") and cur or lock
                local back = __psycoop_trail[3] or __psycoop_trail[2]
                if back and saved and curNorm == lockNorm then
                    if not saved.Global then saved.Global = {} end
                    saved.Global.psycoopBackMap = target
                    saved.Global.psycoopBackX = back.x
                    saved.Global.psycoopBackY = back.y
                    saved.Global.psycoopBackZ = back.z
                end
                arg[1] = target
            end
            return __psycoop_call_exact(__psycoop_orig_load_level, arg)
        end
    end

    -- Remembers the last three places the player stood, each at least 3 m from the one before
    function __psycoop_tick_exits()
        if not Global or not Global.player or not GetPosition or (__psycoop_level_age or 0) < 40 then return end
        local g = saved and saved.Global
        if g and g.psycoopBackMap then
            if __psycoop_norm_map(g.psycoopBackMap) == __psycoop_norm_map(__psycoop_level) and g.psycoopBackX and g.psycoopBackY and g.psycoopBackZ then
                __psycoop_teleport_local(g.psycoopBackX, g.psycoopBackY + 20, g.psycoopBackZ)
                __psycoop_hud_msg("You can't leave the map during this round.")
            end
            g.psycoopBackMap = nil
            g.psycoopBackX = nil
            g.psycoopBackY = nil
            g.psycoopBackZ = nil
            return
        end
        if (__psycoop_locked_map or "") == "" or (__psycoop_ghost_state or 0) ~= 0 then return end
        local x, y, z = GetPosition(Global.player)
        if not x then return end
        if y ~= __psycoop_trail_y then
            __psycoop_trail_y = y
            __psycoop_trail_still = 0
            return
        end
        __psycoop_trail_still = (__psycoop_trail_still or 0) + 1
        if __psycoop_trail_still < 3 then return end
        local last = __psycoop_trail[1]
        if last then
            local dx, dy, dz = x - last.x, y - last.y, z - last.z
            if dx * dx + dy * dy + dz * dz < 90000 then return end
        end
        __psycoop_trail[3] = __psycoop_trail[2]
        __psycoop_trail[2] = last
        __psycoop_trail[1] = {x = x, y = y, z = z}
    end
)lua";

// Players who are out of a round: they run out of health, then fly around as a flat figment until the
// host's round is nearly over. C++ says who is out. It says so again after a level change, which wipes this.
constexpr const char* kSharedLuaHelperChunkGhost = R"lua(
    __psycoop_ghost_state = 0          -- 0 playing, 1 dying, 2 ghost
    __psycoop_ghost_want = 0
    __psycoop_ghost_skip = 0
    __psycoop_ghost_t = 0
    __psycoop_puppet_ghost = {}        -- 1 ghost, 2 also hidden
    if __psycoop_elim_rule == nil then __psycoop_elim_rule = 0 end   -- Losing all health: 1 is out, 2 can't happen, 3 comes back

    function __psycoop_ghost_look(ent, on, slot)
        if not ent or (IsDead and IsDead(ent) == 1) then return end
        if on == 1 then
            local r, g, b = 0.2, 0.95, 1.0
            local n = slot or 0
            while n >= 4 do n = n - 4 end
            if n == 1 then r, g, b = 1.0, 0.35, 0.9
            elseif n == 2 then r, g, b = 0.6, 1.0, 0.25
            elseif n == 3 then r, g, b = 1.0, 0.8, 0.2 end
            if SetEntitySolidColor then SetEntitySolidColor(ent, r, g, b, 1.0) end
            if SetEntitySolidColorIntensity then SetEntitySolidColorIntensity(ent, 0.75, 0) end
            if SetEntityAlpha then SetEntityAlpha(ent, 0.6, 0) end
        else
            if SetEntitySolidColorIntensity then SetEntitySolidColorIntensity(ent, 0, 0) end
            if SetEntityAlpha then SetEntityAlpha(ent, 1.0, 0) end
        end
        -- SetScale can change how the real player's physics works, so Raz gets his bones scaled instead
        if Global and ent == Global.player then
            if SetSkeletonScale then
                local sc = (__psycoop_player_scale_pct or 100) / 100.0
                SetSkeletonScale(ent, sc, sc, (on == 1) and sc * 0.12 or sc)
            end
        elseif SetScale then
            SetScale(ent, 1.0, 1.0, (on == 1) and 0.12 or 1.0)
        end
    end

    function __psycoop_ghost_body(on)
        local p = Global and Global.player
        if not p then return end
        if SetPhysicsFlag then
            local v = (on == 1) and 0 or 1
            if PHYSICS_APPLYGRAVITY then SetPhysicsFlag(p, PHYSICS_APPLYGRAVITY, v) end
            if PHYSICS_COLLIDER then SetPhysicsFlag(p, PHYSICS_COLLIDER, v) end
            if PHYSICS_COLLIDEE then SetPhysicsFlag(p, PHYSICS_COLLIDEE, v) end
            if PHYSICS_CHECKTRIGGERS then SetPhysicsFlag(p, PHYSICS_CHECKTRIGGERS, v) end
        end
        __psycoop_ghost_look(p, on, __psycoop_local_slot)
        if __psycoop_local_avatar then __psycoop_ghost_look(__psycoop_local_avatar, on, __psycoop_local_slot) end
        if on ~= 1 and __psycoop_apply_player_scale then __psycoop_apply_player_scale() end
    end

    function __psycoop_ghost_fx(name)
        if not __psycoop_burst_fx or not GetPosition or not Global or not Global.player then return end
        local x, y, z = GetPosition(Global.player)
        if x then __psycoop_burst_fx(name, x, y, z, 0) end
    end

    function __psycoop_ghost_anim(anim, ticks)
        __psycoop_action_seq = (__psycoop_action_seq or 0) + 1
        __psycoop_last_action_anim = anim
        __psycoop_last_action_ticks = ticks
        if LoadAnim and not __psycoop_local_avatar then LoadAnim(Global.player, anim, 0.10, 0) end
    end

    -- Where to come back: the last place the player stood
    function __psycoop_ghost_keep_home()
        local spot = __psycoop_trail and __psycoop_trail[1]
        if spot then
            __psycoop_ghost_home = {x = spot.x, y = spot.y, z = spot.z}
            return
        end
        local x, y, z = GetPosition(Global.player)
        if x then __psycoop_ghost_home = {x = x, y = y, z = z} end
    end

    function __psycoop_start_dying()
        local p = Global and Global.player
        if not p or not p.stats or not p.stats.psiHealth or not GetPosition then return 0 end
        __psycoop_ghost_state = 1
        __psycoop_ghost_t = 0
        __psycoop_ghost_clock = nil
        __psycoop_ghost_keep_home()
        if (__psycoop_local_downed or 0) == 1 then
            __psycoop_local_downed = 0
            __psycoop_downed_ticks = 0
            __psycoop_game_paused = nil
            if __psycoop_controls_held ~= 1 and PausePlayerControls then PausePlayerControls(0) end
            if __psycoop_queue_world_event and (__psycoop_level or "") ~= "" then
                __psycoop_queue_world_event("REV", __psycoop_level, "UP", tostring(__psycoop_local_slot or 0), 0)
            end
        end
        __psycoop_ghost_hp = p.stats.psiHealth
        -- Already dying the game's own way. Let that finish.
        __psycoop_ghost_native = (p.stats.psiHealth <= 0) and 1 or 0
        if __psycoop_ghost_native == 1 then return 1 end
        __psycoop_ghost_paused = (__psycoop_controls_held ~= 1) and 1 or 0
        if __psycoop_set_controls_paused then __psycoop_set_controls_paused(1) end
        if SetVelocity then SetVelocity(p, 0, 0, 0) end
        __psycoop_ghost_anim("anims/dartnew/death.jan", 60)
        __psycoop_ghost_fx("Global.Effects.RazPreDeathFX")
        return 1
    end

    -- Gives back the controls that dying took. When the host says a player is out, C++ does it.
    function __psycoop_ghost_let_go()
        if __psycoop_ghost_paused == 1 and __psycoop_ghost_want ~= 1 and __psycoop_set_controls_paused then
            __psycoop_set_controls_paused(0)
        end
        __psycoop_ghost_paused = 0
    end

    -- How far to move on, in 30ths of a second. This runs more than once in some frames, and how many
    -- frames there are depends on the computer, so only the game's clock is right.
    function __psycoop_ghost_dt()
        if not GetGameTimeSecs then return 1 end
        local now = GetGameTimeSecs()
        local last = __psycoop_ghost_clock or now
        __psycoop_ghost_clock = now
        local dt = (now - last) * 30
        if dt < 0 then return 0 end
        if dt > 6 then return 6 end
        return dt
    end

    function __psycoop_become_ghost()
        local p = Global and Global.player
        if not p or not GetPosition then return end
        local x, y, z = GetPosition(p)
        if not x then return end
        if __psycoop_ghost_state == 0 then __psycoop_ghost_keep_home() end
        __psycoop_ghost_state = 2
        __psycoop_ghost_t = 0
        __psycoop_ghost_vx, __psycoop_ghost_vy, __psycoop_ghost_vz = 0, 0, 0
        __psycoop_ghost_let_go()
        if p.stats and p.stats.psiHealth then p.stats.psiHealth = 0.01 end
        __psycoop_ghost_x0, __psycoop_ghost_y0, __psycoop_ghost_z0 = x, y, z
        __psycoop_ghost_x, __psycoop_ghost_y, __psycoop_ghost_z = x, y + 120, z
        if SetPosition then SetPosition(p, x, y + 120, z) end
        __psycoop_ghost_body(1)
        __psycoop_ghost_paint = 0
        __psycoop_ghost_fx("Global.Effects.FigmentFX")
    end

    function __psycoop_ghost_revive()
        local was = __psycoop_ghost_state
        __psycoop_ghost_state = 0
        __psycoop_ghost_want = 0
        local p = Global and Global.player
        if was == 0 or not p then return end
        if was == 1 then __psycoop_ghost_let_go() end
        __psycoop_last_action_ticks = 0
        if was == 1 and __psycoop_ghost_native == 1 then return end
        if p.stats and p.stats.psiHealth then
            p.stats.psiHealth = p.stats.maxHealth or __psycoop_ghost_hp or 1
        end
        if was == 1 then return end
        __psycoop_ghost_body(0)
        local h = __psycoop_ghost_home
        if h and __psycoop_teleport_local then __psycoop_teleport_local(h.x, h.y + 20, h.z) end
        __psycoop_ghost_fx("Global.Effects.RazRespawnFX")
    end

    -- skip is 1 for someone who joined late or changed level: a ghost, but nobody killed them
    function __psycoop_set_ghost(on, skip)
        if on ~= 1 then
            __psycoop_ghost_revive()
            return
        end
        __psycoop_ghost_want = 1
        __psycoop_ghost_skip = skip or 0
    end

    function __psycoop_set_puppet_ghost(id, v)
        local old = __psycoop_puppet_ghost[id] or 0
        __psycoop_puppet_ghost[id] = v
        local pup = __psycoop_puppets and __psycoop_puppets[id]
        if not pup or (IsDead and IsDead(pup) == 1) then return end
        if v == 0 and old == 0 then return end
        __psycoop_ghost_look(pup, (v > 0) and 1 or 0, id)
        if v == 0 and __psycoop_apply_player_scale then __psycoop_apply_player_scale() end
        if v == 2 then
            __psycoop_set_ent_visible(pup, 0)
        elseif old == 2 then
            __psycoop_set_ent_visible(pup, 1)
        end
        local x = __psycoop_puppet_last_x and __psycoop_puppet_last_x[id]
        if v == 1 and old == 0 and x and __psycoop_burst_fx then
            __psycoop_burst_fx("Global.Effects.FigmentFX", x, __psycoop_puppet_last_y[id], __psycoop_puppet_last_z[id], 0)
        end
    end

    -- moves is 0 for someone who will be back in a moment. They wait where they went down.
    function __psycoop_ghost_fly(p, dt, moves)
        local x, y, z = GetPosition(p)
        if not x then return end
        local gx, gy, gz = __psycoop_ghost_x, __psycoop_ghost_y, __psycoop_ghost_z
        local jx, jy, jz = x - gx, y - gy, z - gz
        if jx * jx + jy * jy + jz * jz > 250000 then gx, gy, gz = x, y, z end   -- moved by something else
        local tx, ty, tz = 0, 0, 0
        if moves == 1 and GetPlayerControlCameraRelativeVector and __psycoop_controls_held ~= 1 then
            local mx, my, mz = GetPlayerControlCameraRelativeVector(p)
            mx, mz = mx or 0, mz or 0
            local len = sqrt(mx * mx + mz * mz)
            if len > 0.15 then
                mx, mz = mx / len, mz / len
                if len > 1 then len = 1 end
                local speed = 23 * len     -- 7 m a second, about as fast as running
                tx = mx * speed
                tz = mz * speed
                -- Fly where the camera looks. It normally looks down a little, and that counts as level.
                if GetCameraViewVector then
                    local vx, vy, vz = GetCameraViewVector()
                    local flat = vx and sqrt(vx * vx + vz * vz) or 0
                    if flat > 0.05 then
                        local ahead = (mx * vx + mz * vz) / flat
                        local tilt = vy + 0.25
                        if tilt > 0.2 then tilt = tilt - 0.2 elseif tilt < -0.2 then tilt = tilt + 0.2 else tilt = 0 end
                        ty = tilt * ahead * speed
                        if ty > 12 then ty = 12 elseif ty < -12 then ty = -12 end
                    end
                end
                if __psycoop_atan2_deg and SetOrientation then SetOrientation(p, 0, __psycoop_atan2_deg(mx, mz), 0) end
            end
        end
        -- Speed up and slow down over about a fifth of a second
        local ease = dt * 0.2
        if ease > 1 then ease = 1 end
        __psycoop_ghost_vx = __psycoop_ghost_vx + (tx - __psycoop_ghost_vx) * ease
        __psycoop_ghost_vy = __psycoop_ghost_vy + (ty - __psycoop_ghost_vy) * ease
        __psycoop_ghost_vz = __psycoop_ghost_vz + (tz - __psycoop_ghost_vz) * ease
        gx = gx + __psycoop_ghost_vx * dt
        gy = gy + __psycoop_ghost_vy * dt
        gz = gz + __psycoop_ghost_vz * dt
        -- Stay near the round: 80 m across, 50 m up, never under the lava
        local dx, dz = gx - __psycoop_ghost_x0, gz - __psycoop_ghost_z0
        local far = sqrt(dx * dx + dz * dz)
        if far > 8000 then
            gx = __psycoop_ghost_x0 + dx * 8000 / far
            gz = __psycoop_ghost_z0 + dz * 8000 / far
        end
        local low = __psycoop_ghost_y0 - 1000
        if __psycoop_lava_y and low < __psycoop_lava_y + 60 then low = __psycoop_lava_y + 60 end
        if gy > __psycoop_ghost_y0 + 5000 then gy = __psycoop_ghost_y0 + 5000 end
        if gy < low then gy = low end
        __psycoop_ghost_x, __psycoop_ghost_y, __psycoop_ghost_z = gx, gy, gz
        local bob = sin and sin(__psycoop_ghost_t * 6) * 8 or 0
        SetPosition(p, gx, gy + bob, gz)
        if SetVelocity then SetVelocity(p, 0, 0, 0) end
    end

    function __psycoop_tick_ghost()
        local st = __psycoop_ghost_state
        if st == 0 and __psycoop_ghost_want ~= 1 then return end
        local p = Global and Global.player
        if not p or (IsDead and IsDead(p) == 1) or not GetPosition or not SetPosition or not sqrt then return end
        if __psycoop_in_cutscene == 1 or __psycoop_level == "STMU" or (__psycoop_level_age or 0) < 30 then return end
        if st == 0 then
            __psycoop_ghost_clock = nil
            if __psycoop_ghost_skip == 1 or __psycoop_start_dying() ~= 1 then __psycoop_become_ghost() end
            return
        end
        local dt = __psycoop_ghost_dt()
        __psycoop_ghost_t = __psycoop_ghost_t + dt
        local t = __psycoop_ghost_t
        if st == 1 then
            local stats = p.stats
            if __psycoop_ghost_native == 1 then
                if __psycoop_ghost_want == 1 and t >= 60 and (stats.psiHealth or 1) > 0 then __psycoop_become_ghost() end
                return
            end
            if __psycoop_ghost_want ~= 1 and __psycoop_elim_rule == 2 then     -- the round ended first
                __psycoop_ghost_revive()
                return
            end
            local left = __psycoop_ghost_hp * (1 - t / 40.0)
            if left < 0.01 then left = 0.01 end     -- at 0 the game would take a life and reload
            stats.psiHealth = left
            if t >= 60 and (__psycoop_ghost_want == 1 or __psycoop_elim_rule == 3) then
                __psycoop_become_ghost()
            elseif t >= 150 then
                -- The host never agreed that this player is out
                __psycoop_ghost_state = 0
                stats.psiHealth = __psycoop_ghost_hp
                if __psycoop_set_controls_paused then __psycoop_set_controls_paused(0) end
            end
            return
        end
        if __psycoop_ghost_want ~= 1 and (t >= 90 or __psycoop_elim_rule ~= 3) then
            __psycoop_ghost_revive()
            return
        end
        if (__psycoop_spectating or 0) == 1 then return end
        __psycoop_ghost_paint = (__psycoop_ghost_paint or 0) - dt
        if __psycoop_ghost_paint <= 0 then
            __psycoop_ghost_paint = 30
            __psycoop_ghost_body(1)     -- the character may have been made again
            __psycoop_last_action_anim = "anims/dartnew/psifloata.jan"
            __psycoop_last_action_ticks = 40
            if LoadAnim and not __psycoop_local_avatar then LoadAnim(p, "anims/dartnew/psifloata.jan", 0.10, 1) end
        end
        __psycoop_ghost_fly(p, dt, __psycoop_ghost_want)
    end
)lua";

constexpr const char* kSharedLuaHelperChunk4b = R"lua(
    function __psycoop_client_check_local_hit()
        if __psycoop_is_area_host == 1 or __psycoop_in_cutscene == 1 or (__psycoop_ghost_state or 0) ~= 0 then return end
        if not Global or not Global.player or not GetPosition or not sqrt then return end
        local anim = __psycoop_anim or ""
        local aseq = __psycoop_anim_seq_tag and __psycoop_anim_seq_tag(anim) or ""
        if aseq ~= "" and aseq ~= __psycoop_local_atk_last_seq and __psycoop_is_combat_or_psi_anim and __psycoop_is_combat_or_psi_anim(anim) == 1 then
            __psycoop_local_atk_last_seq = aseq
            __psycoop_local_atk_pending_seq = aseq
            __psycoop_local_atk_pending_anim = anim
            __psycoop_local_atk_pending_ticks = 3
        end
        if (__psycoop_local_atk_pending_ticks or 0) <= 0 then return end
        __psycoop_local_atk_pending_ticks = __psycoop_local_atk_pending_ticks - 1
        if __psycoop_local_atk_pending_ticks > 0 then return end

        local px, py, pz = GetPosition(Global.player)
        if not px then return end
        local a = strlower and strlower(__psycoop_local_atk_pending_anim or "") or ""
        local is_ranged = (strfind and (strfind(a, "psiblast", 1, 1) or strfind(a, "firestart", 1, 1) or strfind(a, "pyro", 1, 1))) and 1 or 0
        local is_slam = (strfind and (strfind(a, "palmbomb", 1, 1) or strfind(a, "bubblebomb", 1, 1) or strfind(a, "slam", 1, 1))) and 1 or 0
        -- Psychonauts Lua 4.0 sin()/cos() take DEGREES directly!
        local ry = __psycoop_ry or 0
        local fx = sin and sin(ry) or 0.0
        local fz = cos and cos(ry) or 1.0
        local age = __psycoop_level_age or 0

        local k, ent = next(__psycoop_tracked_enemies, nil)
        while k ~= nil do
            if ent and (not IsDead or IsDead(ent) ~= 1) and (not __psycoop_is_protected_animal or __psycoop_is_protected_animal(ent) ~= 1) then
                local last_hit = __psycoop_enemy_last_local_hit[k] or -999
                if (age - last_hit) > 5 then
                    local ex, ey, ez = GetPosition(ent)
                    if ex then
                        local dx = ex - px
                        local dy = ey - py
                        local dz = ez - pz
                        local dist = sqrt(dx * dx + dy * dy + dz * dz)
                        local is_boss = __psycoop_is_boss_entity(ent)
                        local melee_r = (is_boss == 1) and 420.0 or 280.0
                        local hit = 0
                        if is_slam == 1 and dist <= (melee_r + 120.0) then
                            hit = 1
                        elseif is_ranged == 1 and dist <= 1200.0 and dist > 1.0 then
                            local dot = (dx * fx + dz * fz) / dist
                            if dot >= 0.78 then hit = 1 end
                        elseif dist <= melee_r then
                            hit = 1
                        end
                        if hit == 1 then
                            if is_ranged == 1 then
                                __psycoop_emit_enemy_damage(ent, "psiblast", 0)
                            elseif ent.takeDamage then
                                __psycoop_emit_enemy_damage(ent, is_slam == 1 and "2" or "1", 1)
                            else
                                __psycoop_emit_enemy_damage(ent, "melee", 0)
                            end
                            __psycoop_remote_event = 1
                            if is_ranged == 1 and ent.onPsiBlast then
                                ent:onPsiBlast()
                            elseif ent.takeDamage then
                                ent:takeDamage(is_slam == 1 and 2 or 1)
                            elseif ent.onNewMoveMelee then
                                ent:onNewMoveMelee()
                            end
                            __psycoop_remote_event = 0
                            __psycoop_play_sfx("MeleeFistImpact")
                            return
                        end
                    end
                end
            end
            k, ent = next(__psycoop_tracked_enemies, k)
        end
    end

    function __psycoop_client_check_boss_attack(ent, name, bx, by, bz, anim)
        if __psycoop_is_area_host == 1 or __psycoop_in_cutscene == 1 or __psycoop_enemies_attack == 0 then return end
        if __psycoop_should_pacify_enemy and __psycoop_should_pacify_enemy(ent) == 1 then return end
        if (__psycoop_boss_hit_iframes or 0) > 0 then return end
        if __psycoop_is_combat_enemy and __psycoop_is_combat_enemy(ent) ~= 1 then return end
        if not Global or not Global.player or not GetPosition or not sqrt then return end
        if not anim or anim == "" then return end
        local a = strlower and strlower(anim) or anim
        local is_atk = 0
        if strfind and (strfind(a, "attack", 1, 1) or strfind(a, "swing", 1, 1) or strfind(a, "claw", 1, 1)
            or strfind(a, "slam", 1, 1) or strfind(a, "charge", 1, 1) or strfind(a, "bite", 1, 1)
            or strfind(a, "punch", 1, 1) or strfind(a, "swipe", 1, 1) or strfind(a, "smash", 1, 1)
            or strfind(a, "strike", 1, 1) or strfind(a, "stamp", 1, 1) or strfind(a, "bash", 1, 1)
            or strfind(a, "slash", 1, 1) or strfind(a, "lunge", 1, 1) or strfind(a, "stomp", 1, 1)) then
            is_atk = 1
        end
        if is_atk == 0 then return end
        local lx, ly, lz = GetPosition(Global.player)
        if not lx then return end
        local dx = lx - bx
        local dy = ly - by
        local dz = lz - bz
        local dist = sqrt(dx * dx + dy * dy + dz * dz)
        local is_boss = __psycoop_is_boss_entity(ent)
        local strike_r = (is_boss == 1) and 320.0 or 200.0
        if dist <= strike_r then
            __psycoop_boss_hit_iframes = 42
            local dmg = (is_boss == 1) and 2 or 1
            local p = Global.player
            if __psycoop_hurt_local_player then
                __psycoop_hurt_local_player(dmg, 0)
            elseif p.subtractHealth then
                p:subtractHealth(dmg)
            elseif p.addHealth then
                p:addHealth(-dmg)
            end
            if SetVelocity then
                local nx = (dist > 1.0) and (dx / dist) or 1.0
                local nz = (dist > 1.0) and (dz / dist) or 0.0
                SetVelocity(p, nx * 460.0, 280.0, nz * 460.0)
            end
            local tgt = __psycoop_local_avatar or p
            if tgt and SetEntityAuraColor then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(tgt, 1.0, 0.14, 0.10, 1.0)
                __psycoop_emote_aura_ticks = 16
            end
            __psycoop_play_sfx("raz_melee_hit")
        end
    end

    function __psycoop_assign_enemy_target(ent, targetEnt)
        if not ent or not targetEnt then return end
        if ent.rTarget ~= nil or __psycoop_is_boss_entity(ent) == 1 then
            ent.rTarget = targetEnt
        end
        if ent.target ~= nil then
            ent.target = targetEnt
        end
        if type(ent.currentMode) == "table" then
            ent.currentMode.rTarget = targetEnt
            if ent.currentMode.target ~= nil then ent.currentMode.target = targetEnt end
        end
        if type(ent.modes) == "table" and next then
            local mk, mv = next(ent.modes, nil)
            while mk ~= nil do
                if type(mv) == "table" then
                    mv.rTarget = targetEnt
                    if mv.target ~= nil then mv.target = targetEnt end
                end
                mk, mv = next(ent.modes, mk)
            end
        end
    end

    function __psycoop_tick_boss_aggro()
        if __psycoop_is_area_host ~= 1 or __psycoop_in_cutscene == 1 then return end
        if not Global or not Global.player or not GetPosition or not sqrt then return end
        -- Build list of alive player targets in this level (Host = slot -1, remote puppets = slot id)
        local cands_slot = {}
        local cands_ent = {}
        local cands_x = {}
        local cands_y = {}
        local cands_z = {}
        local n = 0
        local hx, hy, hz = GetPosition(Global.player)
        if hx then
            n = n + 1
            cands_slot[n] = -1
            cands_ent[n] = Global.player
            cands_x[n] = hx
            cands_y[n] = hy
            cands_z[n] = hz
        end
        local remote_cnt = 0
        local pid, puppet = next(__psycoop_puppets, nil)
        while pid ~= nil do
            if puppet and (not IsDead or IsDead(puppet) ~= 1) then
                local px = __psycoop_puppet_last_x[pid]
                local py = __psycoop_puppet_last_y[pid]
                local pz = __psycoop_puppet_last_z[pid]
                if px and py and pz then
                    n = n + 1
                    remote_cnt = remote_cnt + 1
                    cands_slot[n] = pid
                    cands_ent[n] = puppet
                    cands_x[n] = px
                    cands_y[n] = py
                    cands_z[n] = pz
                end
            end
            pid, puppet = next(__psycoop_puppets, pid)
        end
        if n == 0 then return end

        -- Rotate fair aggro focus every ~8 seconds across all players in the arena
        __psycoop_boss_rot_ticks = (__psycoop_boss_rot_ticks or 0) + 15
        if __psycoop_boss_rot_ticks >= 240 then
            __psycoop_boss_rot_ticks = 0
            __psycoop_boss_rot_idx = (__psycoop_boss_rot_idx or 0) + 1
        end
        local rot_pick = __psycoop_boss_rot_idx
        while rot_pick >= n do rot_pick = rot_pick - n end
        rot_pick = rot_pick + 1

        -- Decay threat gently every 0.5s
        local tk, tv = next(__psycoop_enemy_threat, nil)
        while tk ~= nil do
            local nv = (tv or 0) * 0.88
            if nv < 10.0 then nv = nil end
            __psycoop_enemy_threat[tk] = nv
            tk, tv = next(__psycoop_enemy_threat, tk)
        end

        local boss_hud = ""
        local k, ent = next(__psycoop_tracked_enemies, nil)
        while k ~= nil do
            if ent and (not IsDead or IsDead(ent) ~= 1) then
                if __psycoop_pacify_enemy and __psycoop_should_pacify_enemy and __psycoop_should_pacify_enemy(ent) == 1 then
                    __psycoop_pacify_enemy(ent)
                else
                local chosen_slot = -1
                if remote_cnt == 0 then
                    __psycoop_assign_enemy_target(ent, Global.player)
                    __psycoop_enemy_target_slot[k] = -1
                else
                    local ex, ey, ez = GetPosition(ent)
                    if ex then
                        local best_i = 1
                        local best_score = -999999.0
                        local i = 1
                        while i <= n do
                            local dx = cands_x[i] - ex
                            local dy = cands_y[i] - ey
                            local dz = cands_z[i] - ez
                            local dist = sqrt(dx * dx + dy * dy + dz * dz)
                            local prox = 3200.0 - dist
                            if prox < 0.0 then prox = 0.0 end
                            local threat = __psycoop_enemy_threat[k .. ":" .. tostring(cands_slot[i])] or 0.0
                            local rot_bonus = (i == rot_pick) and 700.0 or 0.0
                            local score = prox * 0.65 + threat + rot_bonus
                            if score > best_score then
                                best_score = score
                                best_i = i
                            end
                            i = i + 1
                        end
                        __psycoop_assign_enemy_target(ent, cands_ent[best_i])
                        chosen_slot = cands_slot[best_i]
                        __psycoop_enemy_target_slot[k] = chosen_slot
                    end
                end
                if boss_hud == "" and __psycoop_is_boss_entity(ent) == 1 then
                    local hp_pct = 100
                    if type(ent.HP) == "number" and type(ent.maxHP) == "number" and ent.maxHP > 0 then
                        hp_pct = floor and floor((ent.HP * 100.0) / ent.maxHP + 0.5) or 100
                        if hp_pct < 0 then hp_pct = 0 elseif hp_pct > 100 then hp_pct = 100 end
                    end
                    local tname = "Host"
                    if chosen_slot >= 0 then
                        tname = __psycoop_puppet_names[chosen_slot] or ("Player " .. chosen_slot)
                    end
                    boss_hud = __psycoop_clean_field(k) .. "|" .. tostring(hp_pct) .. "|" .. __psycoop_clean_field(tname)
                end
                end
            else
                __psycoop_tracked_enemies[k] = nil
                __psycoop_enemy_target_slot[k] = nil
            end
            k, ent = next(__psycoop_tracked_enemies, k)
        end
        __psycoop_boss_hud_info = boss_hud
    end

    function __psycoop_atan2_deg(dx, dz)
        local ax = (dx < 0) and (-dx) or dx
        local az = (dz < 0) and (-dz) or dz
        if ax < 0.001 and az < 0.001 then return 0.0 end
        local ang = 0.0
        if az >= ax then
            local t = ax / az
            ang = t * (45.0 - (t - 1.0) * (14.0 + 3.83 * t))
        else
            local t = az / ax
            ang = 90.0 - t * (45.0 - (t - 1.0) * (14.0 + 3.83 * t))
        end
        if dz < 0 then ang = 180.0 - ang end
        if dx < 0 then ang = -ang end
        if ang < 0 then ang = ang + 360.0 end
        return ang
    end

    function __psycoop_tick_boss_steer()
        if __psycoop_is_area_host ~= 1 or __psycoop_in_cutscene == 1 or __psycoop_enemies_attack == 0 then return end
        if not GetPosition or not GetOrientation or not SetOrientation then return end
        local k, slot = next(__psycoop_enemy_target_slot, nil)
        while k ~= nil do
            if slot and slot >= 0 then
)lua"
R"lua(                local ent = __psycoop_tracked_enemies[k]
                local puppet = __psycoop_puppets[slot]
                if ent and puppet and (not IsDead or (IsDead(ent) ~= 1 and IsDead(puppet) ~= 1)) then
                    local tx = __psycoop_puppet_last_x[slot]
                    local tz = __psycoop_puppet_last_z[slot]
                    local ex, ey, ez = GetPosition(ent)
                    if tx and ex then
                        local dx = tx - ex
                        local dz = tz - ez
                        local d2 = dx * dx + dz * dz
                        if d2 > 22500.0 and d2 < 10240000.0 then
                            local rx, ry, rz = GetOrientation(ent)
                            if ry then
                                local want = __psycoop_atan2_deg(dx, dz)
                                local diff = want - ry
                                while diff > 180.0 do diff = diff - 360.0 end
                                while diff < -180.0 do diff = diff + 360.0 end
                                if diff > 12.0 then diff = 12.0
                                elseif diff < -12.0 then diff = -12.0 end
                                SetOrientation(ent, rx, ry + diff, rz)
                            end
                        end
                    end
                end
            end
            k, slot = next(__psycoop_enemy_target_slot, k)
        end
    end

    function __psycoop_set_coop_revive(enabled)
        __psycoop_coop_revive = (enabled == 1) and 1 or 0
        if __psycoop_coop_revive == 0 and (__psycoop_local_downed or 0) == 1 then
            __psycoop_local_downed = 0
            __psycoop_downed_ticks = 0
            if PausePlayerControls then PausePlayerControls(0) end
        end
    end

    function __psycoop_set_shared_healing(enabled)
        __psycoop_shared_healing = (enabled == 1) and 1 or 0
    end

    function __psycoop_apply_team_heal(lvl, val)
        if __psycoop_shared_healing ~= 1 then return end
        if lvl and lvl ~= "" and lvl ~= (__psycoop_level or "") then return end
        if not Global or not Global.player then return end
        local p = Global.player
        local amt = tonumber and tonumber(val) or 1
        if not amt or amt <= 0 then amt = 1 end
        if amt > 3 then amt = 3 end
        __psycoop_in_team_heal = 1
        if p.addHealth then
            p:addHealth(amt)
        elseif p.adjustHealth then
            p:adjustHealth(amt)
        elseif p.stats and p.stats.psiHealth and p.stats.maxHealth then
            local nh = p.stats.psiHealth + amt
            if nh > p.stats.maxHealth then nh = p.stats.maxHealth end
            p.stats.psiHealth = nh
        end
        __psycoop_in_team_heal = 0
        local tgt = __psycoop_local_avatar or p
        if tgt and SetEntityAuraColor then
            if EnableAuras then EnableAuras(1) end
            SetEntityAuraColor(tgt, 0.25, 0.98, 0.55, 1.0)
            __psycoop_emote_aura_ticks = 20
        end
    end

    function __psycoop_clear_enemy_target_slot(slot)
        if not __psycoop_enemy_target_slot or not next then return end
        local k, s = next(__psycoop_enemy_target_slot, nil)
        while k ~= nil do
            if s == slot then
                local ent = __psycoop_tracked_enemies and __psycoop_tracked_enemies[k]
                if ent and Global and Global.player and (not IsDead or IsDead(ent) ~= 1) then
                    __psycoop_assign_enemy_target(ent, Global.player)
                end
                __psycoop_enemy_target_slot[k] = -1
            end
            k, s = next(__psycoop_enemy_target_slot, k)
        end
    end

    function __psycoop_apply_revive_event(lvl, action, slotStr)
        if lvl and lvl ~= "" and lvl ~= (__psycoop_level or "") then return end
        local slot = tonumber and tonumber(slotStr) or -1
        if action == "DOWN" then
            if slot >= 0 then __psycoop_puppet_downed[slot] = 1 end
        elseif action == "BLEED" then
            if slot >= 0 then __psycoop_puppet_downed[slot] = 0 end
        elseif action == "UP" then
            if slot >= 0 then __psycoop_puppet_downed[slot] = 0 end
            local is_for_me = (slot < 0 or slot == (__psycoop_local_slot or -2))
            if is_for_me and (__psycoop_local_downed or 0) == 1 then
                __psycoop_local_downed = 0
                __psycoop_downed_ticks = 0
                if PausePlayerControls then PausePlayerControls(0) end
                local p = Global and Global.player
                if p and p.stats then
                    local mh = p.stats.maxHealth or 8
                    local target_hp = floor and floor(mh * 0.5 + 0.5) or 4
                    if target_hp < 2 then target_hp = 2 end
                    local cur = p.stats.psiHealth or 1
                    if target_hp > cur then
                        __psycoop_in_team_heal = 1
                        if p.addHealth then p:addHealth(target_hp - cur)
                        else p.stats.psiHealth = target_hp end
                        __psycoop_in_team_heal = 0
                    end
                end
                local tgt = __psycoop_local_avatar or (Global and Global.player)
                if tgt and SetEntityAuraColor then
                    if EnableAuras then EnableAuras(1) end
                    SetEntityAuraColor(tgt, 0.25, 1.0, 0.70, 1.0)
                    __psycoop_emote_aura_ticks = 35
                end
                __psycoop_play_sfx("RankUpPsi")
                __psycoop_hud_msg("You were REVIVED by a teammate!")
            end
        end
    end

    function __psycoop_tick_coop_revive()
        if (__psycoop_team_heal_cd or 0) > 0 then
            __psycoop_team_heal_cd = __psycoop_team_heal_cd - 1
        end
        if not Global or not Global.player or not GetPosition or not sqrt then return end
        local lx, ly, lz = GetPosition(Global.player)
        if not lx then return end

        -- If local player is downed in Psychic Stasis, pulse distress aura and check teammate proximity
        if (__psycoop_local_downed or 0) == 1 then
            __psycoop_downed_ticks = (__psycoop_downed_ticks or 1) - 1
            local tgt = __psycoop_local_avatar or Global.player
            if tgt and SetEntityAuraColor then
                if EnableAuras then EnableAuras(1) end
                SetEntityAuraColor(tgt, 1.0, 0.45, 0.10, 1.0)
            end
            if DrawText and (__psycoop_photo_mode or 0) ~= 1 then
                local secs = floor and floor((__psycoop_downed_ticks + 29) / 30) or 1
                DrawText(lx, ly + 210, lz, "[ DOWNED! " .. secs .. "s - TEAMMATE WALK CLOSE TO REVIVE ]", 1.0)
            end
            -- Check if any alive remote puppet walked within 240 cm -> revive!
            local k, pup = next(__psycoop_puppets, nil)
            while k ~= nil do
                if pup and (not IsDead or IsDead(pup) ~= 1) and (__psycoop_puppet_downed[k] or 0) == 0 then
                    local px = __psycoop_puppet_last_x[k]
                    local py = __psycoop_puppet_last_y[k]
                    local pz = __psycoop_puppet_last_z[k]
                    if px and py and pz then
                        local dx = lx - px
                        local dy = ly - py
                        local dz = lz - pz
                        if (dx * dx + dy * dy + dz * dz) <= 57600.0 then
                            __psycoop_apply_revive_event(__psycoop_level or "", "UP", "-1")
                            if __psycoop_queue_world_event and (__psycoop_level or "") ~= "" then
                                __psycoop_queue_world_event("REV", __psycoop_level, "UP", tostring(__psycoop_local_slot or 0), 0)
                            end
                            return
                        end
                    end
                end
                k, pup = next(__psycoop_puppets, k)
            end
            -- Bleedout timeout -> release controls and bypass downed hook so normal death/respawn happens
            if __psycoop_downed_ticks <= 0 then
                __psycoop_local_downed = 0
                if PausePlayerControls then PausePlayerControls(0) end
                if __psycoop_queue_world_event and (__psycoop_level or "") ~= "" then
                    __psycoop_queue_world_event("REV", __psycoop_level, "BLEED", tostring(__psycoop_local_slot or 0), 0)
                end
                if Global.player.subtractHealth then
                    __psycoop_bleeding_out = 1
                    __psycoop_in_ff_dmg = 1
                    Global.player:subtractHealth(99)
                    __psycoop_in_ff_dmg = 0
                    __psycoop_bleeding_out = 0
                end
            end
            return
        end

        -- Draw overhead revive prompts above any downed teammate puppets
        local dk, dflag = next(__psycoop_puppet_downed, nil)
        while dk ~= nil do
            if dflag == 1 and __psycoop_puppets[dk] then
                local px = __psycoop_puppet_last_x[dk]
                local py = __psycoop_puppet_last_y[dk]
                local pz = __psycoop_puppet_last_z[dk]
                if px and py and pz then
                    if DrawText and (__psycoop_photo_mode or 0) ~= 1 then
                        DrawText(px, py + 230, pz, "[ DOWNED! WALK CLOSE TO REVIVE ]", 1.0)
                    end
                    local dx = lx - px
                    local dy = ly - py
                    local dz = lz - pz
                    if (dx * dx + dy * dy + dz * dz) <= 57600.0 then
                        __psycoop_puppet_downed[dk] = 0
                        __psycoop_play_sfx("RankUpPsi")
                        local mname = __psycoop_puppet_names[dk] or ("Player " .. dk)
                        __psycoop_hud_msg("You revived " .. mname .. "!")
                        if __psycoop_queue_world_event and (__psycoop_level or "") ~= "" then
                            __psycoop_queue_world_event("REV", __psycoop_level, "UP", tostring(dk), 0)
                        end
                    end
                end
            end
            dk, dflag = next(__psycoop_puppet_downed, dk)
        end
    end

    -- Server-Wide Fun Physics Modifiers (Gravity & Player Speed) using binary-verified
    -- GetPhysicsConstant(constId) & SetPhysicsConstant(ent, constId, val)
    if __psycoop_gravity_pct == nil then __psycoop_gravity_pct = 100 end
    if __psycoop_player_speed_pct == nil then __psycoop_player_speed_pct = 100 end
    if __psycoop_phys_ticks == nil then __psycoop_phys_ticks = 0 end
    if __psycoop_phys_dirty == nil then __psycoop_phys_dirty = 0 end
    if __psycoop_team_cp == nil then __psycoop_team_cp = nil end

    function __psycoop_apply_player_physics()
        if not Global or not Global.player or not SetPhysicsConstant then return end
        local lvl = __psycoop_level or ""
        if lvl == "" or lvl == "STMU" or lvl == "MENU" or lvl == "INIT" then return end
        local speed = __psycoop_player_speed_pct or 100
        PsyCoopTweakPhysics(Global.player, __psycoop_gravity_pct or 100, speed, (__psycoop_sky_drop or 0) == 1)
        if SetEntityAnimSpeedScale and __psycoop_local_avatar and (not IsDead or IsDead(__psycoop_local_avatar) ~= 1) then
            SetEntityAnimSpeedScale(__psycoop_local_avatar, speed / 100.0)
        end
        if __psycoop_apply_player_scale then __psycoop_apply_player_scale() end
    end

    function __psycoop_set_physics_modifiers(gravPct, spdPct)
        local g = gravPct or 100
        local s = spdPct or 100
        if g < 25 then g = 25 elseif g > 200 then g = 200 end
        if s < 50 then s = 50 elseif s > 250 then s = 250 end
        __psycoop_gravity_pct = g
        __psycoop_player_speed_pct = s
        __psycoop_phys_dirty = 1
        __psycoop_apply_player_physics()
    end

    function __psycoop_set_team_checkpoint(lvl, owner, x, y, z)
        __psycoop_team_cp = { lvl = lvl or "", owner = owner or "Team", x = x or 0, y = y or 0, z = z or 0 }
        if (__psycoop_level or "") == __psycoop_team_cp.lvl and __psycoop_show_ping then
            __psycoop_show_ping(92, __psycoop_team_cp.x, __psycoop_team_cp.y, __psycoop_team_cp.z, "TEAM CP (" .. __psycoop_team_cp.owner .. ")")
        elseif __psycoop_hide_ping then
            __psycoop_hide_ping(92)
        end
    end

    function __psycoop_clear_team_checkpoint()
        __psycoop_team_cp = nil
        if __psycoop_hide_ping then __psycoop_hide_ping(92) end
    end

    function __psycoop_tick_team_checkpoint()
        local cp = __psycoop_team_cp
        if not cp then return end
        if (__psycoop_level or "") ~= cp.lvl then return end
        if DrawText and (__psycoop_photo_mode or 0) ~= 1 then
            DrawText(cp.x, cp.y + 195, cp.z, "[ TEAM CHECKPOINT: " .. cp.owner .. " (/returncp) ]", 1.0)
        end
        if (__psycoop_phys_ticks or 0) == 0 and __psycoop_show_ping then
            __psycoop_show_ping(92, cp.x, cp.y, cp.z, "TEAM CP (" .. cp.owner .. ")")
        end
    end

    function __psycoop_tick_boss_combat()
        if __psycoop_boss_hit_iframes and __psycoop_boss_hit_iframes > 0 then
            __psycoop_boss_hit_iframes = __psycoop_boss_hit_iframes - 1
        end
        __psycoop_hook_player_damage_scale()
        __psycoop_tick_shared_tweaks()
        if __psycoop_tick_one_hit_ko then __psycoop_tick_one_hit_ko() end
        if __psycoop_tick_power_loadout then __psycoop_tick_power_loadout() end
        if __psycoop_reap_fx then __psycoop_reap_fx(0) end
        if __psycoop_tick_sky_drop then __psycoop_tick_sky_drop() end
        __psycoop_tick_coop_revive()
        __psycoop_phys_ticks = (__psycoop_phys_ticks or 0) + 1
        if __psycoop_phys_dirty == 1 or __psycoop_phys_ticks >= 30 then
            __psycoop_phys_ticks = 0
            if __psycoop_phys_dirty == 1 or (__psycoop_gravity_pct or 100) ~= 100 or (__psycoop_player_speed_pct or 100) ~= 100 or (__psycoop_player_scale_pct or 100) ~= 100 then
                __psycoop_phys_dirty = 0
                __psycoop_apply_player_physics()
            end
        end
        __psycoop_tick_team_checkpoint()
        __psycoop_boss_scan_ticks = (__psycoop_boss_scan_ticks or 0) + 1
        if __psycoop_boss_scan_ticks >= 30 then
            __psycoop_boss_scan_ticks = 0
            if ForEachEntityInRadius and Global and Global.player and GetPosition then
                local px, py, pz = GetPosition(Global.player)
                if px then
                    ForEachEntityInRadius(px, py, pz, 5500, __psycoop_enemy_scan_cb)
                end
            end
        end
        if __psycoop_is_area_host == 1 then
            __psycoop_boss_aggro_ticks = (__psycoop_boss_aggro_ticks or 0) + 1
            if __psycoop_boss_aggro_ticks >= 15 then
                __psycoop_boss_aggro_ticks = 0
                __psycoop_tick_boss_aggro()
            end
            __psycoop_tick_boss_steer()
        else
            __psycoop_client_check_local_hit()
        end
    end
    __psycoop_helpers_loaded = 1
)lua";

constexpr const char* kSharedLuaHelperChunks[] = {
    kSharedLuaHelperChunk0,
    kSharedLuaHelperChunk0b,
    kSharedLuaHelperChunkScenes,
    kSharedLuaHelperChunk1,
    kSharedLuaHelperChunk1a,
    kSharedLuaHelperChunk1b,
    kSharedLuaHelperChunk2,
    kSharedLuaHelperChunk2b,
    kSharedLuaHelperChunk3,
    kSharedLuaHelperChunk3b,
    kSharedTweaksLua,
    kSharedLuaHelperChunk4,
    kSharedLuaHelperChunk4a,
    kSharedLuaHelperChunkMenu,
    kSharedLuaHelperChunkLava,
    kSharedLuaHelperChunkExits,
    kSharedLuaHelperChunkGhost,
    kSharedLuaHelperChunk4b,
};

} // namespace psycoop
