#pragma once

// The Rules list in the in-game Host panel: the match settings from the launchers' Host page.
// Values and steps match the launchers. See docs/in-game-menu.md.

#include "core/config.h"
#include "core/shared_options.h"
#include "mods/gamemode_manager.h"
#include "mods/world_registry.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace psycoop {

struct MenuRule {
    const char* label;
    const char* key;               // the brain-tumbler.ini key, also used in in-game-menu.ini
    bool CoopConfig::*flag = nullptr;
    int CoopConfig::*number = nullptr;
    std::string CoopConfig::*text = nullptr;
    std::vector<std::pair<std::string, std::string>> choices; // value, what's shown. Empty for an on/off.
    std::vector<std::string> modes; // shown for these game modes only. Empty for all.
    const char* setting = nullptr;  // a /modeset number, by its name in CoopConfig::mode_settings
};

inline std::string mode_setting_text(float value) {
    char num[32];
    std::snprintf(num, sizeof(num), "%g", static_cast<double>(value));
    return num;
}

// The /modeset numbers, each shown for its own mode
inline std::vector<MenuRule> mode_setting_rules() {
    static const std::vector<std::string> kKeys = [] {
        std::vector<std::string> out;
        for (const auto& def : GameModeManager::mode_settings()) out.push_back(std::string("modeset_") + def.key);
        return out;
    }();
    std::vector<MenuRule> out;
    for (std::size_t i = 0; i < kKeys.size(); ++i) {
        const auto& def = GameModeManager::mode_settings()[i];
        MenuRule rule{def.label, kKeys[i].c_str()};
        const int steps = static_cast<int>((def.max - def.min) / def.step + 0.5f);
        for (int n = 0; n <= steps; ++n) {
            const std::string value = mode_setting_text(def.min + def.step * static_cast<float>(n));
            const bool on_off = def.min == 0.0f && def.max == 1.0f;
            rule.choices.emplace_back(value, on_off ? (n ? "ON" : "OFF") : value + def.unit);
        }
        rule.modes = {GameModeManager::builtin_modes()[static_cast<std::size_t>(def.mode)].id};
        rule.setting = def.key;
        out.push_back(std::move(rule));
    }
    return out;
}

inline const std::vector<MenuRule>& menu_rules() {
    static const std::vector<std::string> kStory = {"coop"};
    static const std::vector<std::string> kTeam = {"coop", "boss_rush"};
    static const std::vector<std::string> kTimed = {"hide_and_seek", "figment_hunt", "king_of_the_mind",
                                                    "mental_race", "keep_away", "floor_is_lava",
                                                    "freeze_tag", "battle_royale", "capture_brain"};
    static const std::vector<std::string> kRounds = [] {
        std::vector<std::string> out = kTimed;
        for (const char* id : {"hot_potato", "scavenger_hunt"}) out.push_back(id);
        return out;
    }();
    // Every world, as the launchers' Seeker Starting Map list offers
    static const std::vector<std::pair<std::string, std::string>> kWorlds = [] {
        std::vector<std::pair<std::string, std::string>> out;
        for (const auto& w : WorldRegistry::builtins()) out.emplace_back(w.code, w.display_name);
        return out;
    }();
    static const std::vector<std::pair<std::string, std::string>> kTimes = {
        {"60", "1:00"}, {"90", "1:30"}, {"120", "2:00"}, {"180", "3:00"}, {"240", "4:00"}, {"300", "5:00"}};
    static const std::vector<MenuRule> kRules = [] {
    std::vector<MenuRule> rules = {
        {"Save Slot", "coop_save_slot", nullptr, nullptr, &CoopConfig::coop_save_slot,
         {{"", "Latest Story"}, {"slot1", "Slot 1"}, {"slot2", "Slot 2"}, {"slot3", "Slot 3"}, {"none", "Don't Save"}}, kStory},
        {"Unlock All PSI Powers", "unlock_all_powers", &CoopConfig::unlock_all_powers, nullptr, nullptr, {}, kStory},
        {"Unlock All Key Items", "unlock_all_items", &CoopConfig::unlock_all_items, nullptr, nullptr, {}, kStory},
        {"Unlock All 48 Areas", "free_roam_override", &CoopConfig::free_roam_override, nullptr, nullptr, {}, kStory},
        {"Opening Story Movie", "show_story_intro", &CoopConfig::show_story_intro, nullptr, nullptr, {}, kStory},
        {"Wait for Everyone", "wait_for_players", &CoopConfig::wait_for_players, nullptr, nullptr, {}, kStory},

        {"Round Length", "round_time_sec", nullptr, &CoopConfig::round_time_sec, nullptr, kTimes, kTimed},
        {"Start a Round", "auto_start_players", nullptr, &CoopConfig::auto_start_players, nullptr,
         {{"0", "Host Starts"}, {"2", "2 Players"}, {"3", "3 Players"}, {"4", "4 Players"}, {"6", "6 Players"},
          {"8", "8 Players"}, {"12", "12 Players"}, {"16", "16 Players"}}, kRounds},
        {"Break Between Rounds", "round_break_sec", nullptr, &CoopConfig::round_break_sec, nullptr,
         {{"0", "Host Starts"}, {"15", "15 s"}, {"30", "30 s"}, {"45", "45 s"}, {"60", "60 s"}, {"90", "90 s"}, {"120", "2:00"}}, kRounds},
        {"Hiding Countdown", "hide_time_sec", nullptr, &CoopConfig::hide_time_sec, nullptr,
         {{"5", "5 s"}, {"10", "10 s"}, {"15", "15 s"}, {"20", "20 s"}, {"30", "30 s"}, {"45", "45 s"}, {"60", "60 s"}}, {"hide_and_seek"}},
        {"Starting Seekers", "initial_seekers", nullptr, &CoopConfig::initial_seekers, nullptr,
         {{"1", "1"}, {"2", "2"}, {"3", "3"}}, {"hide_and_seek", "freeze_tag"}},
        {"Seeker Start Map", "seeker_start_map", nullptr, nullptr, &CoopConfig::seeker_start_map, kWorlds,
         {"hide_and_seek"}},
        {"Caught Hiders Become Seekers", "caught_join_seekers", &CoopConfig::caught_join_seekers, nullptr, nullptr, {},
         {"hide_and_seek"}},
        {"Target Score", "score_goal", nullptr, &CoopConfig::score_goal, nullptr,
         {{"100", "100"}, {"150", "150"}, {"200", "200"}, {"300", "300"}},
         {"figment_hunt", "king_of_the_mind", "keep_away"}},

        {"Psychic Revive", "coop_revive", &CoopConfig::coop_revive, nullptr, nullptr, {}, kTeam},
        {"Shared Healing", "shared_healing", &CoopConfig::shared_healing, nullptr, nullptr, {}, kTeam},

        {"Friendly Fire", "friendly_fire", &CoopConfig::friendly_fire, nullptr, nullptr, {}, {}},
        {"Player Collision", "player_collision", &CoopConfig::player_collision, nullptr, nullptr, {}, {}},
        {"One-Hit KO", "one_hit_ko", &CoopConfig::one_hit_ko, nullptr, nullptr, {}, {}},
        {"Enemies Attack", "enemies_attack", &CoopConfig::enemies_attack, nullptr, nullptr, {}, {}},
        {"Attack Passive Animals", "attack_passive_animals", &CoopConfig::attack_passive_animals, nullptr, nullptr, {}, {}},
        {"Peaceful Aggressive Animals", "peaceful_aggressive_animals", &CoopConfig::peaceful_aggressive_animals, nullptr,
         nullptr, {}, {}},
        {"Enemy Damage", "enemy_damage_pct", nullptr, &CoopConfig::enemy_damage_pct, nullptr,
         {{"0", "None"}, {"50", "0.5x"}, {"100", "1x"}, {"150", "1.5x"}, {"200", "2x"}, {"300", "3x"}, {"400", "4x"}}, {}},
        {"Enemy Health", "enemy_health_pct", nullptr, &CoopConfig::enemy_health_pct, nullptr,
         {{"50", "0.5x"}, {"100", "1x"}, {"150", "1.5x"}, {"200", "2x"}, {"300", "3x"}, {"500", "5x"}}, {}},
        {"Enemy Speed", "enemy_speed_pct", nullptr, &CoopConfig::enemy_speed_pct, nullptr,
         {{"75", "0.75x"}, {"100", "1x"}, {"125", "1.25x"}, {"150", "1.5x"}, {"200", "2x"}}, {}},
        {"Gravity", "gravity_pct", nullptr, &CoopConfig::gravity_pct, nullptr,
         {{"50", "Moon"}, {"75", "Low"}, {"100", "Normal"}, {"150", "Heavy"}}, {}},
        {"Player Speed", "player_speed_pct", nullptr, &CoopConfig::player_speed_pct, nullptr,
         {{"75", "Slow"}, {"100", "Normal"}, {"125", "Fast"}, {"150", "Turbo"}, {"200", "Hyper"}}, {}},
        {"Player Size", "player_scale_pct", nullptr, &CoopConfig::player_scale_pct, nullptr,
         {{"55", "Tiny"}, {"75", "Small"}, {"100", "Normal"}, {"135", "Big"}, {"165", "Giant"}}, {}},

        {"Rules Pop-Up", "rules_popup", &CoopConfig::rules_popup, nullptr, nullptr, {}, {}},
        {"New Host When You Leave", "host_migration", &CoopConfig::host_migration, nullptr, nullptr, {}, {}},
        {"Always-On Host", "dedicated_host", &CoopConfig::dedicated_host, nullptr, nullptr, {}, {}},
    };
    const auto team_rules = std::find_if(rules.begin(), rules.end(),
                                         [](const MenuRule& r) { return std::string(r.key) == "coop_revive"; });
    const auto settings = mode_setting_rules();
    rules.insert(team_rules, settings.begin(), settings.end());
    for (const auto& o : shared_options()) {
        rules.insert(rules.end() - 3, {o.label, o.key, o.flag, nullptr, nullptr, {}, {}});
    }
    return rules;
    }();
    return kRules;
}

// The on/off Options that are CoopConfig fields, saved like the rules
inline std::vector<std::pair<std::string, std::string>> ui_scale_choices() {
    std::vector<std::pair<std::string, std::string>> out;
    for (int c : kUiScaleChoices) out.emplace_back(std::to_string(c), ui_scale_text(c));
    return out;
}

inline const std::vector<MenuRule>& menu_option_rules() {
    static const std::vector<MenuRule> kOptions = {
        {"Psychic Compass Radar", "show_radar", &CoopConfig::show_radar, nullptr, nullptr, {}, {}},
        {"My Character in Cutscenes", "cutscene_character", &CoopConfig::cutscene_character, nullptr, nullptr, {}, {}},
        {"Compact HUD", "compact_hud", &CoopConfig::compact_hud, nullptr, nullptr, {}, {}},
        {"Discord Status", "discord_presence", &CoopConfig::discord_presence, nullptr, nullptr, {}, {}},
        {"Discord Join Buttons", "discord_invites", &CoopConfig::discord_invites, nullptr, nullptr, {}, {}},
        {"Invites Include Password", "invite_password", &CoopConfig::invite_password, nullptr, nullptr, {}, {}},
        {"UI Scale", "ui_scale", nullptr, &CoopConfig::ui_scale, nullptr, ui_scale_choices(), {}},
    };
    return kOptions;
}

inline bool rule_applies(const MenuRule& r, const std::string& mode_id) {
    if (r.modes.empty()) return true;
    for (const auto& m : r.modes) {
        if (m == mode_id) return true;
    }
    return false;
}

// The group a rule is shown under
inline const char* rule_group(const MenuRule& r) {
    const std::string key = r.key;
    if (key == "dedicated_host" || key == "host_migration" || key == "rules_popup") return "HOST";
    for (const auto& o : shared_options()) {
        if (key == o.key) return "CHEATS AND FIXES";
    }
    if (key.rfind("enem", 0) == 0 || key.find("animals") != std::string::npos) return "ENEMIES";
    if (key == "gravity_pct" || key.rfind("player_s", 0) == 0) return "SPEED AND SIZE";
    if (!r.modes.empty() && key != "coop_revive" && key != "shared_healing") return "THIS MODE";
    return "PLAYERS";
}

// One line about what a rule does. Empty when its name says it all.
inline std::string rule_help(const MenuRule& r) {
    static const std::vector<std::pair<std::string, std::string>> kHelp = {
        {"coop_save_slot", "Where the story is saved. Latest Story goes on with the one you played last, or starts your first."},
        {"unlock_all_powers", "Everyone has every PSI power from the start."},
        {"unlock_all_items", "Everyone has the key items and tools from the start."},
        {"free_roam_override", "Opens every world, and lets you pick where the story starts."},
        {"show_story_intro", "Plays the game's opening movie when a new story starts."},
        {"wait_for_players", "A new story waits at camp until everyone is ready, then starts for all. When off, it starts at once."},
        {"round_time_sec", "How long a round lasts."},
        {"auto_start_players", "The host starts the round, or it starts by itself once this many are here."},
        {"round_break_sec", "Time before the next round starts by itself, or the host starts each one."},
        {"hide_time_sec", "How long hiders get before the seekers can move."},
        {"initial_seekers", "How many players start on the other side."},
        {"seeker_start_map", "Where seekers wait while everyone hides."},
        {"caught_join_seekers", "Hiders who are caught help look for the rest."},
        {"score_goal", "The points that win a round."},
        {"coop_revive", "Players who go down wait for a teammate instead of dying at once."},
        {"shared_healing", "A health pickup also heals teammates in the same world."},
        {"friendly_fire", "Players can hurt each other."},
        {"player_collision", "Players can't walk through each other."},
        {"one_hit_ko", "Any hit knocks a player out."},
        {"enemies_attack", "When off, enemies and bosses leave players alone."},
        {"attack_passive_animals", "Players can hurt squirrels, birds and other harmless animals."},
        {"peaceful_aggressive_animals", "Bears, cougars and other dangerous animals leave players alone."},
        {"enemy_damage_pct", "How much players are hurt by anything but each other."},
        {"enemy_health_pct", "How many hits enemies and bosses take."},
        {"enemy_speed_pct", "How fast enemies and bosses move."},
        {"gravity_pct", "How fast players fall. Lower also means higher jumps."},
        {"player_speed_pct", "How fast players run."},
        {"player_scale_pct", "How big players are."},
        {"rules_popup", "Shows players the rules when they join, or when the mode or rules change."},
        {"host_migration", "When you leave, another player becomes the host and the game goes on."},
        {"dedicated_host", "Changes modes by itself and lets players vote for the next one."},
    };
    for (const auto& [key, text] : kHelp) {
        if (key == r.key) return text;
    }
    for (const auto& o : shared_options()) {
        if (std::string(o.key) == r.key) return o.help;
    }
    return {};
}

inline std::string rule_value(const MenuRule& r, const CoopConfig& cfg) {
    if (r.flag) return cfg.*r.flag ? "1" : "0";
    if (r.number) return std::to_string(cfg.*r.number);
    if (r.setting) {
        const auto set = cfg.mode_settings.find(r.setting);
        if (set != cfg.mode_settings.end()) return mode_setting_text(set->second);
        for (const auto& def : GameModeManager::mode_settings()) {
            if (std::string(def.key) == r.setting) return mode_setting_text(def.standard);
        }
        return {};
    }
    return cfg.*r.text;
}

// The choice the value is on, or the nearest one below it, so a value set elsewhere still has a place
inline std::size_t rule_choice(const MenuRule& r, const CoopConfig& cfg) {
    const std::string v = rule_value(r, cfg);
    const bool number = r.number || r.setting;
    std::size_t best = 0;
    for (std::size_t i = 0; i < r.choices.size(); ++i) {
        if (r.choices[i].first == v) return i;
        if (number && std::strtof(r.choices[i].first.c_str(), nullptr) <= std::strtof(v.c_str(), nullptr)) best = i;
    }
    return best;
}

inline std::string rule_shown(const MenuRule& r, const CoopConfig& cfg) {
    if (r.flag) return cfg.*r.flag ? "ON" : "OFF";
    const auto& c = r.choices[rule_choice(r, cfg)];
    // A value set elsewhere that isn't a choice is shown as it is
    return c.first == rule_value(r, cfg) ? c.second : rule_value(r, cfg);
}

// Moves a rule one step. On/off rules flip whatever the step.
inline void step_rule(const MenuRule& r, CoopConfig& cfg, int step) {
    if (r.flag) {
        cfg.*r.flag = !(cfg.*r.flag);
        return;
    }
    const std::size_t n = r.choices.size();
    const std::size_t i = (rule_choice(r, cfg) + n + static_cast<std::size_t>(step + static_cast<int>(n))) % n;
    if (r.number) cfg.*r.number = std::stoi(r.choices[i].first);
    else if (r.setting) cfg.mode_settings[r.setting] = std::strtof(r.choices[i].first.c_str(), nullptr);
    else cfg.*r.text = r.choices[i].first;
}

// Sets a rule from saved text. False, and nothing changed, when the text isn't one of its values.
inline bool set_rule(const MenuRule& r, CoopConfig& cfg, const std::string& value) {
    if (r.flag) {
        if (value != "0" && value != "1") return false;
        cfg.*r.flag = value == "1";
        return true;
    }
    for (const auto& c : r.choices) {
        if (c.first != value) continue;
        if (r.number) cfg.*r.number = std::stoi(value);
        else if (r.setting) cfg.mode_settings[r.setting] = std::strtof(value.c_str(), nullptr);
        else cfg.*r.text = value;
        return true;
    }
    return false;
}

} // namespace psycoop
