#include "mods/gamemode_manager.h"
#include "mods/gamemode_helpers.h"
#include "mods/character_registry.h"
#include "mods/world_registry.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <optional>
#include <random>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>
#include <vector>

namespace psycoop {

namespace {

// The same attack animations as __psycoop_is_combat_or_psi_anim in lua_bridge_script.h.
bool is_attack_anim(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* word : {"chop", "jab", "crane", "uppercut", "palmbomb", "bubblebomb", "melee", "punch", "psiblast",
                             "firestart", "pyro", "confusion", "shield", "clair", "throw", "tk", "dustershoot", "slam",
                             "swipe", "eagleattack"}) {
        if (name.find(word) != std::string::npos) return true;
    }
    return false;
}

// "<slot>:<hit count>", "-" for nobody, or empty from a game that doesn't report hits
std::string last_hit_by(const CoopNetworkManager& net, std::uint8_t idx) {
    const auto v = net.session().player_sync_table(idx).get("hitBy");
    return v && std::holds_alternative<std::string>(*v) ? std::get<std::string>(*v) : std::string();
}

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

constexpr std::int64_t kCrownBaseValue = 25;
constexpr std::int64_t kCrownMaxValue = 150;
constexpr float kRoyaleHitSafeSec = 1.5f;   // one blast can't count twice

} // namespace

const std::array<GameModeInfo, GameModeManager::kBuiltinModes>& GameModeManager::builtin_modes() {
    static const std::array<GameModeInfo, GameModeManager::kBuiltinModes> kModes = {{
        {"coop", "Co-op Campaign", "Play the story together."},
        {"hide_and_seek", "Hide & Seek", "Hide, then stay hidden until time runs out."},
        {"figment_hunt", "Figment Hunt", "Collect more than anyone else."},
        {"king_of_the_mind", "King of the Mind", "Hold the golden beacon and shove the others out."},
        {"mental_race", "Mental Race", "First through every checkpoint wins."},
        {"boss_rush", "Boss Rush", "Beat one boss after another as a team."},
        {"keep_away", "Psychic Crown", "Take the crown and keep it."},
        {"floor_is_lava", "Floor Is Lava", "Get high before each wave of lava."},
        {"freeze_tag", "Psychic Freeze Tag", "Thaw your team before you're all frozen."},
        {"hot_potato", "Psychic Hot Potato", "Pass the bomb before it goes off."},
        {"battle_royale", "Psychic Battle Royale", "Drop in and be the last one standing."},
        {"freeroam", "Free-Roam Hangout", "Explore every map with all powers."},
        {"capture_brain", "Capture the Brain", "Steal the other team's brain and bring it home."},
        {"scavenger_hunt", "Scavenger Hunt", "Find every item around camp before anyone else."},
    }};
    return kModes;
}

std::vector<GameModeInfo> GameModeManager::list_modes(const CoopNetworkManager& net) const {
    std::vector<GameModeInfo> out;
    for (std::size_t row = 0; row < builtin_modes().size(); ++row) out.push_back(builtin_modes()[mode_at_row(row)]);
    if (net.role() == NetworkRole::Host) {
        for (const auto& m : custom_modes_) out.push_back({m.id, m.name, m.blurb});
        return out;
    }
    // Guests get "id:Name;id:Name" from the host.
    const auto v = net.session().global_sync_table().get("customModes");
    if (!v || !std::holds_alternative<std::string>(*v)) return out;
    std::istringstream list(std::get<std::string>(*v));
    std::string item;
    while (out.size() < builtin_modes().size() + kMaxCustomModes && std::getline(list, item, ';')) {
        const auto colon = item.find(':');
        if (colon == std::string::npos || item.rfind("mod_", 0) != 0) continue;
        out.push_back({item.substr(0, colon), item.substr(colon + 1), "Added by a mod."});
    }
    return out;
}

std::string GameModeManager::mode_label(const CoopNetworkManager& net) const {
    const GameMode mode = current_mode(net);
    if (mode != GameMode::Custom) return builtin_modes()[static_cast<std::size_t>(mode)].name;
    const auto v = net.session().global_sync_table().get("modeName");
    if (v && std::holds_alternative<std::string>(*v) && !std::get<std::string>(*v).empty()) return std::get<std::string>(*v);
    return "Mod Game Mode";
}

std::string GameModeManager::resolve_mode(const CoopNetworkManager& net, const std::string& typed) const {
    const std::string low = to_lower_ascii(typed);
    if (const auto mode = mode_from_name(low)) return builtin_modes()[static_cast<std::size_t>(*mode)].id;
    for (const auto& m : list_modes(net)) {
        if (m.id == low || m.id == "mod_" + low) return m.id;
    }
    return {};
}

const std::array<ModeSetting, GameModeManager::kSettingCount>& GameModeManager::mode_settings() {
    // In SettingId order. Distances are game units, 100 to a metre.
    static const std::array<ModeSetting, kSettingCount> kSettings = {{
        {"potato_fuse", GameMode::HotPotato, "First Fuse", "s", 8, 30, 1, 15},
        {"potato_shrink", GameMode::HotPotato, "Fuse Shrinks Each Wave By", "s", 0, 5, 0.5f, 2.5f},
        {"koth_move", GameMode::KingOfTheMind, "Beacon Moves Every", "s", 10, 90, 5, 30},
        {"lava_rise", GameMode::FloorIsLava, "Lava Rise Per Wave (0 Fits the Map)", " units", 0, 600, 10, 0},
        {"lava_rest", GameMode::FloorIsLava, "Rest Between Waves", "s", 3, 15, 1, 6},
        {"lava_time", GameMode::FloorIsLava, "Lava Stays For", "s", 3, 15, 1, 5},
        {"zone_start", GameMode::BattleRoyale, "Safe Zone Starts At", " units", 1000, 6000, 200, 2800},
        {"zone_end", GameMode::BattleRoyale, "Safe Zone Ends At", " units", 150, 900, 50, 260},
        {"crown_step", GameMode::PsychicCrown, "Crown Worth More Every 10s By", " pts", 0, 50, 5, 15},
        {"hunt_maps", GameMode::FigmentHunt, "New Map Each Round", "", 0, 1, 1, 1},   // 1 is on
        {"potato_pass", GameMode::HotPotato, "Bomb Passes Within", " units", 80, 300, 5, 145},
        {"race_laps", GameMode::MentalRace, "Laps", " laps", 1, 5, 1, 1},
        {"boss_count", GameMode::BossRush, "Bosses per Run", " bosses", 1, kBossRushStageCount, 1, kBossRushStageCount},
        {"boss_lives", GameMode::BossRush, "Shared Lives (0 Is Unlimited)", " lives", 0, 15, 1, 0},
        // One for each of boss_rush_stages(), in order
        {"boss_linda", GameMode::BossRush, "Fight Linda the Lungfish", "", 0, 1, 1, 1},
        {"boss_tank", GameMode::BossRush, "Fight the Brain Tank", "", 0, 1, 1, 1},
        {"boss_kochamara", GameMode::BossRush, "Fight Kochamara", "", 0, 1, 1, 1},
        {"boss_den_mother", GameMode::BossRush, "Fight the Den Mother", "", 0, 1, 1, 1},
        {"boss_jasper", GameMode::BossRush, "Fight Jasper Rolls", "", 0, 1, 1, 1},
        {"boss_odio", GameMode::BossRush, "Fight El Odio", "", 0, 1, 1, 1},
        {"boss_butcher", GameMode::BossRush, "Fight The Butcher", "", 0, 1, 1, 1},
        {"koth_teams", GameMode::KingOfTheMind, "Red and Blue Teams", "", 0, 1, 1, 0},
        {"crown_teams", GameMode::PsychicCrown, "Red and Blue Teams", "", 0, 1, 1, 0},
        {"brain_goal", GameMode::CaptureBrain, "Brains to Win", " brains", 1, 10, 1, 3},
        {"scav_items", GameMode::ScavengerHunt, "Items to Find", " items", 4, 16, 2, 16},
        {"br_hits", GameMode::BattleRoyale, "Hits Until You're Out (0 Uses Health)", " hits", 0, 10, 1, 0},
        {"br_teams", GameMode::BattleRoyale, "Red and Blue Teams", "", 0, 1, 1, 0},
        {"hide_censors", GameMode::HideAndSeek, "Seekers Look Like Censors", "", 0, 1, 1, 0},
        {"hide_sight", GameMode::HideAndSeek, "Seekers See Through a Hider's Eyes Every (0 Is Never)", "s", 0, 120, 10, 0},
        {"race_air", GameMode::MentalRace, "Checkpoints Float This High", " units", 0, 600, 50, 0},
    }};
    return kSettings;
}

std::array<float, GameModeManager::kSettingCount> GameModeManager::default_settings() {
    std::array<float, kSettingCount> out{};
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = mode_settings()[i].standard;
    return out;
}

void GameModeManager::set_setting(CoopNetworkManager& net, SettingId id, float value) {
    if (net.role() != NetworkRole::Host || id < 0 || id >= kSettingCount || !std::isfinite(value)) return;
    const auto& def = mode_settings()[id];
    settings_[id] = std::clamp(value, def.min, def.max);
    if (id == PotatoFuse) potato_base_fuse_sec_ = settings_[id];
    if (id == PotatoPass) potato_pass_radius_ = settings_[id];
    if (id == KothMove) koth_rotate_sec_ = std::min(koth_rotate_sec_, settings_[id]);
}

const std::array<BossRushStage, GameModeManager::kBossRushStageCount>& GameModeManager::boss_rush_stages() {
    static const std::array<BossRushStage, kBossRushStageCount> kStages = {{
        {"LLLL", "Linda the Lungfish", "LOMA"},   // she stays in the lair until someone enters her mind
        {"NIBA", "Brain Tank"},
        {"LOCB", "Kochamara"},
        {"MMDM", "Den Mother"},
        {"THFB", "Jasper Rolls"},
        {"BVMA", "El Odio"},
        {"MCBB", "The Butcher"},
    }};
    return kStages;
}

const std::array<PsychicMeritDef, GameModeManager::kMeritCount>& GameModeManager::merit_catalog() {
    static const std::array<PsychicMeritDef, kMeritCount> kMerits = {{
        {MeritId::FirstCatch, "first_catch", "First Catch", "Land a tag, catch, pass, or knockout"},
        {MeritId::CrownThief, "crown_thief", "Crown Thief", "Take the Psychic Crown when it's worth 70 or more"},
        {MeritId::Untouchable, "untouchable", "Untouchable", "Hold the Psychic Crown for 30s or survive Hot Potato"},
        {MeritId::MindDuelist, "mind_duelist", "Mind Duelist", "Win a 1v1 Psychic Duel"},
        {MeritId::MindCollector, "mind_collector", "Mind Collector", "Collect 10+ items in a session"},
        {MeritId::PsychicChampion, "psychic_champion", "Psychic Champion", "Win 2+ rounds or duels in a session"},
        {MeritId::PsychicMedic, "psychic_medic", "Psychic Medic", "Rally teammates with F4 or revive an ally"},
        {MeritId::AstralSprinter, "astral_sprinter", "Astral Sprinter", "Finish all 5 Mental Race checkpoints"},
        {MeritId::BossSlayer, "boss_slayer", "Boss Slayer", "Clear a Boss Rush Gauntlet stage"},
        {MeritId::CampLegend, "camp_legend", "Camp Legend", "Use the Emote Wheel or open a World Portal"},
    }};
    return kMerits;
}

const PsychicMeritDef* GameModeManager::find_merit_by_slug(const std::string& slug) {
    const std::string low = to_lower_ascii(slug);
    for (const auto& m : merit_catalog()) {
        if (low == m.slug || low == to_lower_ascii(m.title)) {
            return &m;
        }
    }
    for (const auto& m : merit_catalog()) {
        if (std::string(m.slug).find(low) != std::string::npos ||
            to_lower_ascii(m.title).find(low) != std::string::npos) {
            return &m;
        }
    }
    return nullptr;
}

std::int64_t GameModeManager::count_player_merits(const CoopNetworkManager& net, std::uint8_t player_idx) {
    if (player_idx >= kMaxPlayers) return 0;
    const std::int64_t mask = read_player_int(net, player_idx, "meritMask");
    std::int64_t cnt = 0;
    for (int b = 0; b < kMeritCount; ++b) {
        if ((mask & (static_cast<std::int64_t>(1) << b)) != 0) ++cnt;
    }
    return cnt;
}

bool GameModeManager::has_player_merit(const CoopNetworkManager& net, std::uint8_t player_idx, MeritId merit) {
    if (player_idx >= kMaxPlayers) return false;
    const int bit = static_cast<int>(merit);
    if (bit < 0 || bit >= kMeritCount) return false;
    const std::int64_t mask = read_player_int(net, player_idx, "meritMask");
    return (mask & (static_cast<std::int64_t>(1) << bit)) != 0;
}

bool GameModeManager::award_merit(CoopNetworkManager& net,
                                  std::uint8_t player_idx,
                                  MeritId merit,
                                  EngineAdapter* adapter) {
    if (player_idx >= kMaxPlayers) return false;
    const int bit = static_cast<int>(merit);
    if (bit < 0 || bit >= kMeritCount) return false;
    const auto& players = net.session().network_players();
    if (!mode_player(net, player_idx)) return false;
    // Guests may only write their own player_sync_table; Host can award any connected player
    if (net.role() != NetworkRole::Host && player_idx != net.local_global_index()) return false;

    const std::int64_t cur_mask = read_player_int(net, player_idx, "meritMask");
    const std::int64_t bit_flag = (static_cast<std::int64_t>(1) << bit);
    if ((cur_mask & bit_flag) != 0) return false;

    const std::int64_t new_mask = cur_mask | bit_flag;
    std::int64_t new_cnt = 0;
    for (int b = 0; b < kMeritCount; ++b) {
        if ((new_mask & (static_cast<std::int64_t>(1) << b)) != 0) ++new_cnt;
    }
    const auto& def = merit_catalog()[static_cast<std::size_t>(bit)];
    auto& pst = net.session().player_sync_table(player_idx);
    pst.set("meritMask", new_mask);
    pst.set("meritCount", new_cnt);
    auto cur_title = pst.get("meritTitle");
    if (!cur_title || !std::holds_alternative<std::string>(*cur_title) ||
        std::get<std::string>(*cur_title).empty()) {
        pst.set("meritTitle", std::string(def.title));
    }
    if (adapter && player_idx == net.local_global_index()) {
        adapter->play_sound_cue("YouWin");
        adapter->show_hud_message(std::string("[multiplayer] MERIT UNLOCKED: [") + def.title + "] - " + def.description);
    }
    if (net.role() == NetworkRole::Host) {
        net.send_chat("MERIT UNLOCKED: " + players[player_idx].display_name +
                      " earned [" + def.title + "] (" + def.description + ")!");
    }
    return true;
}

float GameModeManager::distance_3d(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

std::int64_t GameModeManager::read_player_int(const CoopNetworkManager& net,
                                              std::uint8_t idx,
                                              const std::string& key) {
    auto val = net.session().player_sync_table(idx).get(key);
    if (val.has_value() && std::holds_alternative<std::int64_t>(*val)) {
        return std::get<std::int64_t>(*val);
    }
    return 0;
}

void GameModeManager::add_player_int(CoopNetworkManager& net,
                                     std::uint8_t idx,
                                     const std::string& key,
                                     std::int64_t delta) {
    const std::int64_t cur = read_player_int(net, idx, key);
    const std::int64_t next = cur + delta;
    net.session().player_sync_table(idx).set(key, next);
    if (delta > 0 && net.role() == NetworkRole::Host) {
        if (key == "tags" && next >= 1) {
            award_merit(net, idx, MeritId::FirstCatch);
        } else if (key == "wins" && next >= 2) {
            award_merit(net, idx, MeritId::PsychicChampion);
        } else if (key == "items" && next >= 10) {
            award_merit(net, idx, MeritId::MindCollector);
        }
    }
}

std::int64_t GameModeManager::collectible_points_for_name(const std::string& entity_name) {
    const std::string low = to_lower_ascii(entity_name);
    if (low.find("vault") != std::string::npos ||
        low.find("bag") != std::string::npos ||
        low.find("brain") != std::string::npos ||
        low.find("scav") != std::string::npos ||
        low.find("psicard") != std::string::npos ||
        low.find("card") != std::string::npos ||
        low.find("marker") != std::string::npos ||
        low.find("core") != std::string::npos ||
        low.find("cobweb") != std::string::npos) {
        return 25;
    }
    return 10;
}

std::uint8_t GameModeManager::pick_next_rotated_player(const CoopNetworkManager& net) const {
    const auto& players = net.session().network_players();
    std::vector<std::uint8_t> connected_ids;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) connected_ids.push_back(i);
    }
    if (connected_ids.empty()) return 0;
    for (std::uint8_t id : connected_ids) {
        if (id > last_seeker_index_) {
            return id;
        }
    }
    return connected_ids.front();
}

std::string GameModeManager::find_top_scorer_and_award_win(CoopNetworkManager& net,
                                                           std::int64_t& out_score) const {
    const auto& players = net.session().network_players();
    if (teams_on(net)) {
        publish_team_scores(net);   // this tick's points count too
        const std::int64_t red = team_score(net, 1), blue = team_score(net, 2);
        out_score = std::max(red, blue);
        if (out_score <= 0) return "NO ONE";
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            const int team = mode_player(net, i) ? team_of(net, i) : 0;
            if ((team == 1 && red >= blue) || (team == 2 && blue >= red)) add_player_int(net, i, "wins", 1);
        }
        return red == blue ? "TIE: RED & BLUE" : std::string(team_name(red > blue ? 1 : 2)) + " TEAM";
    }
    std::int64_t best_score = -1;
    std::vector<std::uint8_t> winners;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        const std::int64_t sc = read_player_int(net, i, "score");
        if (sc > best_score) {
            best_score = sc;
            winners.clear();
            winners.push_back(i);
        } else if (sc == best_score) {
            winners.push_back(i);
        }
    }
    out_score = std::max<std::int64_t>(0, best_score);
    if (winners.empty() || best_score <= 0) return "NO ONE";
    if (winners.size() == 1) {
        const std::uint8_t w = winners.front();
        add_player_int(net, w, "wins", 1);
        return players[w].display_name;
    }
    // Tie: award win to all tied leaders
    std::string label;
    for (std::size_t k = 0; k < winners.size(); ++k) {
        const std::uint8_t w = winners[k];
        add_player_int(net, w, "wins", 1);
        if (k > 0) label += " & ";
        label += players[w].display_name;
    }
    return "TIE: " + label;
}

std::string GameModeManager::build_podium_summary(const CoopNetworkManager& net) {
    struct Entry {
        std::uint8_t idx = 0;
        std::string name;
        std::int64_t score = 0;
        std::int64_t wins = 0;
    };
    std::vector<Entry> entries;
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        entries.push_back(Entry{
            i,
            players[i].display_name,
            read_player_int(net, i, "score"),
            read_player_int(net, i, "wins"),
        });
    }
    if (entries.empty()) return {};
    if (teams_on(net)) {
        const int first = team_score(net, 1) >= team_score(net, 2) ? 1 : 2;
        const auto line = [&](int team) { return std::string(team_name(team)) + " (" + std::to_string(team_score(net, team)) + "pts)"; };
        return "Podium: 1st " + line(first) + " | 2nd " + line(3 - first);
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.wins != b.wins) return a.wins > b.wins;
        return a.idx < b.idx;
    });
    static constexpr const char* kPlaces[3] = {"1st", "2nd", "3rd"};
    const std::size_t n = std::min<std::size_t>(entries.size(), 3);
    std::string out = "Podium: ";
    for (std::size_t k = 0; k < n; ++k) {
        if (k > 0) out += " | ";
        out += std::string(kPlaces[k]) + " " + entries[k].name + " (" +
               std::to_string(entries[k].score) + "pts)";
    }
    return out;
}

void GameModeManager::capture_round_roster(CoopNetworkManager& net) {
    const auto& players = net.session().network_players();
    round_roster_mask_ = 0;
    late_join_handled_mask_ = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        round_roster_names_[i].clear();
        if (net.session().network_players()[i].connected) net.session().player_sync_table(i).set("joinedLate", false);
        if (mode_player(net, i)) {   // a dedicated server isn't in the round
            round_roster_mask_ |= (1u << i);
            round_roster_names_[i] = players[i].display_name;
        }
    }
}

// A player who joins an elimination round after it started would otherwise arrive alive and
// could win once everyone who played was out. They sit the round out instead, and play from the
// next round. Hide & Seek makes them a Seeker if caught hiders join them.
void GameModeManager::enforce_round_roster(CoopNetworkManager& net) {
    if (round_roster_mask_ == 0) return;
    if (mode_ != GameMode::FloorIsLava && mode_ != GameMode::HotPotato &&
        mode_ != GameMode::BattleRoyale && mode_ != GameMode::HideAndSeek) return;
    const bool join_seekers = mode_ == GameMode::HideAndSeek && rules_.caught_join_seekers;
    const RoundState rs = round_state(net);
    if (rs != RoundState::Hiding && rs != RoundState::Active) return;
    if (mode_ == GameMode::HideAndSeek && rs == RoundState::Hiding) {
        capture_round_roster(net);   // there's still time to hide
        return;
    }
    const auto& players = net.session().network_players();
    std::uint32_t connected_mask = 0;
    int roster_connected = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) {
            late_join_handled_mask_ &= ~(1u << i); // the slot can be reused by someone new
            continue;
        }
        connected_mask |= (1u << i);
        // A slot can be freed and given to someone new between two ticks.
        if ((round_roster_mask_ & (1u << i)) && players[i].display_name != round_roster_names_[i]) {
            round_roster_mask_ &= ~(1u << i);
        }
        if (round_roster_mask_ & (1u << i)) ++roster_connected;
    }
    // A slot whose player left is free for the next joiner, who is not that player.
    round_roster_mask_ &= connected_mask;
    if (roster_connected < 2) {
        // Not enough of the original players left to keep going without them, so take the
        // joiners in. Those who joined the Seekers stay there; elsewhere they're back in play.
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            const std::uint32_t bit = 1u << i;
            if (!(connected_mask & bit)) continue;
            if (join_seekers) {
                if (!(round_roster_mask_ & bit) && !(late_join_handled_mask_ & bit)) {
                    net.session().player_sync_table(i).set("isSeeker", true);
                    net.session().player_sync_table(i).set("isCaught", false);
                }
            } else if (late_join_handled_mask_ & bit) {
                net.session().player_sync_table(i).set("isCaught", false);
                net.session().player_sync_table(i).set("joinedLate", false);
            }
            round_roster_names_[i] = players[i].display_name;
        }
        late_join_handled_mask_ = 0;
        round_roster_mask_ = connected_mask;
        return;
    }
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const std::uint32_t bit = 1u << i;
        if (!(connected_mask & bit) || (round_roster_mask_ & bit) || (late_join_handled_mask_ & bit)) continue;
        late_join_handled_mask_ |= bit;
        auto& pst = net.session().player_sync_table(i);
        if (join_seekers) {
            pst.set("isSeeker", true);
            pst.set("isCaught", false);
            net.send_chat(players[i].display_name + " joined mid-round as a Seeker.");
        } else {
            pst.set("isSeeker", false);
            pst.set("isCaught", true);
            pst.set("joinedLate", true);
            net.send_chat(players[i].display_name + " joined mid-round and will play next round.");
        }
    }
}

std::uint8_t GameModeManager::pick_replacement_seeker(const CoopNetworkManager& net) const {
    const auto& players = net.session().network_players();
    const std::string arena = play_level(net);
    std::uint8_t best = pick_next_rotated_player(net);
    int best_rank = -1;
    for (std::size_t k = 1; k <= kMaxPlayers; ++k) {
        const auto i = static_cast<std::uint8_t>((last_seeker_index_ + k) % kMaxPlayers);
        if (!mode_player(net, i)) continue;
        const int rank = (players[i].level_code == arena ? 2 : 0) + (is_player_caught(net, i) ? 1 : 0);
        if (rank > best_rank) {
            best = i;
            best_rank = rank;
        }
    }
    return best;
}

// A round of chasing stalls when everyone who chases has walked out of the arena.
void GameModeManager::replace_missing_seeker(CoopNetworkManager& net, float dt_seconds) {
    constexpr float kAwayLimitSec = 45.0f;
    const bool chasing = mode_ == GameMode::FreezeTag || mode_ == GameMode::HideAndSeek;
    const auto& players = net.session().network_players();
    const std::string arena = play_level(net);
    int here = 0;
    bool seeker_here = false, seeker_away = false;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        const bool in_arena = players[i].level_code == arena;
        if (in_arena) ++here;
        if (is_player_seeker(net, i)) (in_arena ? seeker_here : seeker_away) = true;
    }
    // Someone alone there would have nobody to chase, so they keep their role.
    if (!chasing || round_state(net) != RoundState::Active || arena.empty() || here < 2 || seeker_here || !seeker_away) {
        seeker_missing_sec_ = 0.0f;
        return;
    }
    seeker_missing_sec_ += dt_seconds;
    if (seeker_missing_sec_ < kAwayLimitSec) return;
    seeker_missing_sec_ = 0.0f;
    const std::uint8_t repl = pick_replacement_seeker(net);
    last_seeker_index_ = repl;
    net.session().player_sync_table(repl).set("isSeeker", true);
    net.session().player_sync_table(repl).set("isCaught", false);
    net.send_chat(players[repl].display_name + (mode_ == GameMode::FreezeTag ? " is now a Tagger" : " is now a Seeker") +
                  ", because nobody chasing was left in the arena.");
}

// The game's own exits are turned off by each player's game during a round. This brings in anyone who
// is somewhere else anyway: a player who joined late, or whose version still has working exits.
void GameModeManager::keep_players_on_map(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    const auto several = net.round_maps();
    const std::string arena = several.empty() ? net.locked_map() : several.front();
    if (arena != on_map_arena_) {
        on_map_arena_ = arena;
        on_map_mask_ = 0;
        off_map_sec_.fill(0.0f);
    }
    if (arena.empty()) return;
    // A camp map by night is the same map
    const auto base = [](const std::string& level) { return level.substr(0, level.find("_NIGHT")); };
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const std::uint32_t bit = 1u << i;
        const std::string& level = players[i].level_code;
        if (!mode_player(net, i)) on_map_mask_ &= ~bit;
        // Hide & Seek's Seekers can wait on another map while everyone hides
        const bool waiting = mode_ == GameMode::HideAndSeek && round_state(net) == RoundState::Hiding && is_player_seeker(net, i);
        const bool here = base(level) == base(arena) || std::find(several.begin(), several.end(), base(level)) != several.end();
        if (here) on_map_mask_ |= bit;
        if (!mode_player(net, i) || waiting || here || level.empty() || level == "STMU" || level == "MENU" ||
            level == "INIT" || level == "ST00") {
            off_map_sec_[i] = 0.0f;
            continue;
        }
        // A player who is still loading in shows their old map, so give them time before asking again
        off_map_sec_[i] += dt_seconds;
        if (off_map_sec_[i] < ((on_map_mask_ & bit) ? 2.0f : 30.0f)) continue;
        off_map_sec_[i] = 0.0f;
        on_map_mask_ &= ~bit;
        net.warp_player_to_level(i, arena, adapter);
        net.send_chat(players[i].display_name + (net.story_waiting() ? " was brought back to wait for the story."
                                                                     : " was brought back to the round."));
    }
}

// Leaving the arena is not a way to outlast everyone, and one missing player must not hold up the rest.
void GameModeManager::drop_players_who_left_arena(CoopNetworkManager& net, float dt_seconds) {
    constexpr float kAwayLimitSec = 45.0f;   // long enough to load in
    const bool watched = round_state(net) == RoundState::Active && pending_arena_reanchor_level_.empty() &&
        (mode_ == GameMode::FloorIsLava || mode_ == GameMode::HotPotato || mode_ == GameMode::BattleRoyale ||
         mode_ == GameMode::HideAndSeek);
    const bool chased = mode_ == GameMode::HideAndSeek;
    const bool join_seekers = chased && rules_.caught_join_seekers;
    if (!watched) {
        away_sec_.fill(0.0f);
        return;
    }
    const auto& players = net.session().network_players();
    const std::string arena = play_level(net);
    if (arena.empty()) return;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i) || is_player_caught(net, i) || players[i].level_code == arena ||
            (chased && is_player_seeker(net, i))) {
            away_sec_[i] = 0.0f;
            continue;
        }
        away_sec_[i] += dt_seconds;
        if (away_sec_[i] < kAwayLimitSec) continue;
        away_sec_[i] = 0.0f;
        if (join_seekers) {
            net.session().player_sync_table(i).set("isSeeker", true);
            net.send_chat(players[i].display_name + " left the arena and is now a Seeker.");
            continue;
        }
        net.session().player_sync_table(i).set("isSeeker", false);
        net.session().player_sync_table(i).set("isCaught", true);
        net.send_chat(players[i].display_name + " left the arena and is out of this round.");
    }
}

std::uint8_t GameModeManager::nearest_player(const CoopNetworkManager& net, const Vec3& to, float radius,
                                             const std::function<bool(std::uint8_t)>& eligible) const {
    std::uint8_t best = 0xFF;
    float best_dist = radius;
    for (std::size_t k = 0; k < kMaxPlayers; ++k) {
        const auto i = static_cast<std::uint8_t>((k + static_cast<std::size_t>(round_number_)) % kMaxPlayers);
        if (!mode_player(net, i) || !net.has_player_state(i) || knocked_down_[i] || !eligible(i)) continue;
        const float d = distance_3d(net.latest_player_state(i).position, to);
        if (d < best_dist || (best == 0xFF && d <= radius)) {
            best = i;
            best_dist = d;
        }
    }
    return best;
}

void GameModeManager::configure_rules(const GameModeRules& rules) {
    rules_ = rules;
    rules_.hide_time_sec = std::clamp(rules_.hide_time_sec, 5.0f, 120.0f);
    rules_.round_time_sec = std::clamp(rules_.round_time_sec, 30.0f, 600.0f);
    rules_.initial_seekers = std::clamp(rules_.initial_seekers, 1, 3);
    rules_.score_goal = std::clamp<std::int64_t>(rules_.score_goal, 50, 1000);
    rules_.auto_start_players = rules_.auto_start_players < 2 ? 0 : std::min(rules_.auto_start_players, static_cast<int>(kMaxPlayers));
    rules_.round_break_sec = rules_.round_break_sec <= 0 ? 0 : std::clamp(rules_.round_break_sec, 10, 120);
    if (rules_.seeker_start_map.empty()) {
        rules_.seeker_start_map = "CAMA";
    }
    hide_duration_sec_ = rules_.hide_time_sec;
    round_duration_sec_ = rules_.round_time_sec;
    hunt_round_duration_sec_ = rules_.round_time_sec;
    hunt_score_goal_ = rules_.score_goal;
    koth_round_duration_sec_ = rules_.round_time_sec;
    koth_score_goal_ = std::min<std::int64_t>(rules_.score_goal, 500);
    race_round_duration_sec_ = rules_.round_time_sec;
    crown_round_duration_sec_ = rules_.round_time_sec;
    crown_score_goal_ = std::min<std::int64_t>(rules_.score_goal, 500);
    lava_round_duration_sec_ = rules_.round_time_sec;
    freeze_round_duration_sec_ = rules_.round_time_sec;
    // Same limits as start_battle_royale().
    br_round_duration_sec_ = std::clamp(rules_.round_time_sec, 60.0f, 360.0f);
    brain_round_duration_sec_ = std::max(60.0f, rules_.round_time_sec);
}

void GameModeManager::reset_session() {
    mode_ = GameMode::Coop;
    settings_ = default_settings();
    rules_.match_wins = 0;
    match_over_ = false;
    custom_id_.clear();
    custom_end_pending_ = false;
    custom_modes_changed_ = true;   // a new session needs the list again
    round_stats_.fill({});
    observed_round_ = 0;
    present_.fill({});
    left_.clear();
    party_deck_.clear();
    lava_stood_y_.clear();
    lava_start_.clear();
    lava_low_stood_.clear();
    lava_bad_.clear();
    lava_scouting_ = false;
    race_hold_ = false;
    auto_start_sec_ = -1.0f;
    auto_start_held_ = false;
    had_health_.fill(false);
    knocked_down_.fill(false);
    hunt_deck_.clear();
    playlist_skipped_.clear();
    playlist_doubled_.clear();
    second_chaos_mutator_ = 0;
    chaos_vote_ = false;
    chaos_vote_options_.clear();
    potato_pass_radius_ = settings_[PotatoPass];
    boss_rush_order_.clear();
    boss_rush_splits_.clear();
    boss_rush_lives_ = 0;
    active_arena_level_.clear();
    timer_sec_ = 0.0f;
    koth_rotate_sec_ = settings_[KothMove];
    koth_score_accum_ = 0.0f;
    last_published_timer_ = -1;
    last_published_cooldown_ = -1;
    last_published_koth_rotate_ = -1;
    round_number_ = 0;
    total_coop_collected_ = 0;
    initial_seeker_mask_ = 0;
    koth_leader_index_ = 0xFF;
    koth_zone_index_ = 0;
    first_find_awarded_ = false;
    last_hider_announced_ = false;
    all_ready_announced_ = false;
    boss_rush_stage_ = 0;
    boss_rush_defeated_ = 0;
    boss_rush_elapsed_sec_ = 0.0f;
    boss_rush_stage_elapsed_sec_ = 0.0f;
    boss_rush_advance_delay_sec_ = 0.0f;
    boss_rush_boss_seen_ = false;
    crown_holder_idx_ = 0xFF;
    crown_cooldown_sec_ = 0.0f;
    crown_score_accum_ = 0.0f;
    crown_pos_sync_accum_ = 0.0f;
    lava_active_ = false;
    lava_wave_ = 1;
    lava_phase_sec_ = 6.0f;
    last_published_lava_phase_ = -1;
    freeze_grace_sec_.fill(0.0f);
    potato_base_fuse_sec_ = 15.0f;
    potato_fuse_sec_ = 15.0f;
    potato_shield_sec_ = 0.0f;
    potato_wave_ = 1;
    potato_holder_idx_ = 0xFF;
    last_published_potato_fuse_ = -1;
    saved_ff_ = false;
    ff_override_active_ = false;
    readycheck_active_ = false;
    readycheck_id_ = 0;
    readycheck_remaining_sec_ = 0.0f;
    last_published_readycheck_sec_ = -1;
    last_chaos_mutator_ = 0;
    chaos_restore_valid_ = false;
    held_vote_kind_.clear();
    held_vote_target_.clear();
    round_roster_mask_ = 0;
    late_join_handled_mask_ = 0;
    playlist_enabled_ = false;
    playlist_leaves_hangout_ = false;
    playlist_chaos_ = false;
    playlist_cursor_ = 0;
    vote_active_ = false;
    vote_id_ = 0;
    vote_kind_.clear();
    vote_target_.clear();
    vote_label_.clear();
    vote_proposer_ = 0xFF;
    vote_remaining_sec_ = 0.0f;
    last_published_vote_sec_ = -1;
    local_vote_req_seq_ = 0;
    last_seen_vote_req_.fill("");
    vote_propose_cd_sec_.fill(0.0f);
    duel_state_ = 0;
    duel_id_ = 0;
    duel_p1_ = 0xFF;
    duel_p2_ = 0xFF;
    duel_level_.clear();
    duel_remaining_sec_ = 0.0f;
    last_published_duel_sec_ = -1;
    duel_saved_ff_ = false;
    local_duel_req_seq_ = 0;
    last_seen_duel_req_.fill("");
    duel_cd_sec_.fill(0.0f);
    last_observed_round_state_ = RoundState::Waiting;
    pending_arena_reanchor_level_.clear();
    br_zone_radius_ = 1600.0f;
    br_zone_center_ = Vec3{0.0f, 0.0f, 0.0f};
    br_storm_tick_accum_ = 0.0f;
    br_survive_accum_ = 0.0f;
    br_shrink_half_announced_ = false;
    br_shrink_final_announced_ = false;
    br_prev_hp_.fill(-1.0f);
}

std::vector<std::uint8_t> GameModeManager::pick_initial_seekers(const CoopNetworkManager& net,
                                                                int desired_count,
                                                                bool first_round) {
    const auto& players = net.session().network_players();
    std::vector<std::uint8_t> connected;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) connected.push_back(i);
    }
    std::vector<std::uint8_t> picked;
    if (connected.empty()) return picked;
    const int max_seekers = std::max(1, static_cast<int>(connected.size()) - 1);
    const int count = std::clamp(desired_count, 1, max_seekers);

    std::size_t start_pos = 0;
    if (first_round && random_roles_) {
        start_pos = round_rng_() % connected.size();   // otherwise the host always goes first
    } else if (!first_round) {
        const std::uint8_t rot = pick_next_rotated_player(net);
        for (std::size_t k = 0; k < connected.size(); ++k) {
            if (connected[k] == rot) {
                start_pos = k;
                break;
            }
        }
    }
    initial_seeker_mask_ = 0;
    for (int k = 0; k < count; ++k) {
        const std::uint8_t idx = connected[(start_pos + static_cast<std::size_t>(k)) % connected.size()];
        picked.push_back(idx);
        if (idx < kMaxPlayers) {
            initial_seeker_mask_ |= static_cast<std::uint16_t>(1u << idx);
        }
    }
    if (!picked.empty()) {
        last_seeker_index_ = picked.front();
    }
    return picked;
}

void GameModeManager::cancel_active_duel(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (duel_state_ == 0) return;
    const bool was_active = (duel_state_ == 2);
    if (was_active) {
        net.set_friendly_fire(duel_saved_ff_, adapter);
    }
    duel_state_ = 0;
    duel_p1_ = 0xFF;
    duel_p2_ = 0xFF;
    duel_level_.clear();
    duel_remaining_sec_ = 0.0f;
    last_published_duel_sec_ = -1;
    auto& g = net.session().global_sync_table();
    g.set("duelState", static_cast<std::int64_t>(0));
    g.set("duelSec", static_cast<std::int64_t>(0));
}

void GameModeManager::set_mode(CoopNetworkManager& net, GameMode mode, EngineAdapter* adapter) {
    if (mode == GameMode::Custom && !active_custom_mode()) mode = GameMode::FreeRoam;   // its mod is gone
    if (mode != GameMode::Custom) custom_id_.clear();
    custom_end_pending_ = false;
    const GameMode prev_mode = mode_;
    mode_ = mode;
    auto_start_sec_ = -1.0f;
    auto_start_held_ = false;
    round_number_ = 0;
    timer_sec_ = 0.0f;
    last_published_timer_ = -1;
    last_published_cooldown_ = -1;
    initial_seeker_mask_ = 0;
    freeze_grace_sec_.fill(0.0f);
    round_roster_mask_ = 0;
    late_join_handled_mask_ = 0;
    if (held_vote_kind_ == "mode") {
        held_vote_kind_.clear(); // the host picked a mode themselves
        held_vote_target_.clear();
    }
    if (net.role() != NetworkRole::Host) return;
    playlist_leaves_hangout_ = false;
    race_hold_ = false;
    net.session().global_sync_table().set("raceHold", false);   // the last round may have stopped at its start line
    cancel_active_duel(net, adapter);
    restore_friendly_fire(net, adapter);
    // Chaos mutators are for party modes. Co-op, Free-Roam and Boss Rush go back to the
    // host's own rules, so a Glass Cannon one-hit KO doesn't follow players into a boss fight.
    if (last_chaos_mutator_ != 0 &&
        (mode == GameMode::Coop || mode == GameMode::FreeRoam || mode == GameMode::BossRush)) {
        clear_chaos_mutator(net, adapter);
    }

    const char* mode_name = "coop";
    std::string mode_brief = net.free_roam_override() || net.server_is_dedicated()
        ? "Co-op Campaign: Explore freely and share items and PSI powers."
        : "Co-op Campaign: Follow the host between areas. Share items and PSI powers as you earn them.";
    if (mode == GameMode::HideAndSeek) {
        mode_name = "hide_and_seek";
        mode_brief = "Hide & Seek: " + std::to_string(static_cast<int>(rules_.hide_time_sec)) +
                     "s hide (" + (rules_.caught_join_seekers ? "caught join Seekers" : "classic hunt") +
                     "). All 8 PSI powers & 48 maps unlocked! Host presses F10 to start!";
    } else if (mode == GameMode::FigmentHunt) {
        mode_name = "figment_hunt";
        mode_brief = "Figment Hunt: Race to " + std::to_string(rules_.score_goal) +
                     " pts. All 8 PSI powers & 48 maps unlocked! Host presses F10!";
    } else if (mode == GameMode::KingOfTheMind) {
        mode_name = "king_of_the_mind";
        mode_brief = "King of the Mind: Hold the rotating golden beacon to " +
                     std::to_string(koth_score_goal_) + " pts. Host presses F10!";
    } else if (mode == GameMode::MentalRace) {
        mode_name = "mental_race";
        mode_brief = "Mental Race: Clear all 5 cyan checkpoints first. All 8 PSI powers unlocked! Host presses F10!";
    } else if (mode == GameMode::BossRush) {
        mode_name = "boss_rush";
        mode_brief = "Co-op Boss Rush: Defeat all 7 Psychonauts bosses back-to-back! All PSI powers, items, Revive & Shared Healing ON. Host presses F10!";
    } else if (mode == GameMode::PsychicCrown) {
        mode_name = "keep_away";
        mode_brief = "Psychic Crown: Hold the Golden Crown (+5 pts/s) and get away! Touch the holder or knock them out to take it. It's worth more the longer they have it. First to " +
                     std::to_string(crown_score_goal_) + " pts wins! Host presses F10!";
    } else if (mode == GameMode::FloorIsLava) {
        mode_name = "floor_is_lava";
        mode_brief = "Floor Is Lava: Climb to high ground before each Psychic Lava wave erupts! +30 pts per wave survived, +40 for knocking someone in, +150 pts to last Psychonaut standing! Host presses F10!";
    } else if (mode == GameMode::FreezeTag) {
        mode_name = "freeze_tag";
        mode_brief = "Psychic Freeze Tag: Taggers freeze Runners in stasis (+25 pts)! Unfrozen teammates touch frozen allies to thaw them (+25 pts)! Host presses F10!";
    } else if (mode == GameMode::HotPotato) {
        mode_name = "hot_potato";
        mode_brief = "Psychic Hot Potato: Pass the ticking Psychic Bomb before it detonates (+20 pts)! Survivors earn +30 pts per blast; last standing wins (+150 pts)! Host presses F10!";
    } else if (mode == GameMode::BattleRoyale) {
        mode_name = "battle_royale";
        mode_brief = "Psychic Battle Royale: Float slowly from the sky into the map, stay inside the shrinking Safe Zone, and battle to be Last Mind Standing (+150 pts)! Host presses F10!";
    } else if (mode == GameMode::CaptureBrain) {
        mode_name = "capture_brain";
        mode_brief = "Capture the Brain: Red against blue. Carry the other team's brain to your own jar. First to " +
                     std::to_string(static_cast<int>(settings_[BrainGoal])) + " wins! Host presses F10!";
    } else if (mode == GameMode::ScavengerHunt) {
        mode_name = "scavenger_hunt";
        mode_brief = "Scavenger Hunt: " + std::to_string(static_cast<int>(settings_[ScavItems])) +
                     " items are spread around camp, and everyone finds their own. First to find them all wins! Host presses F10!";
    } else if (mode == GameMode::FreeRoam) {
        mode_name = "freeroam";
        mode_brief = "Free-Roam Hangout: All 8 PSI powers, key items & 48 maps unlocked! Drop portals (/townportal), emote (B), photo mode (/photo), or explore anywhere together!";
    } else if (mode == GameMode::Custom) {
        const CustomMode& custom = *active_custom_mode();
        mode_name = custom.id.c_str();
        mode_brief = custom.name + ": " + custom.blurb;
    }

    net.set_gamemode(mode_name);
    net.session().global_sync_table().set("modeName", mode == GameMode::Custom ? active_custom_mode()->name : std::string());
    net.session().global_sync_table().set("modeText", std::string());
    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string(mode_name));
    g.set("modeBrief", mode_brief);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
    g.set("roundNumber", static_cast<std::int64_t>(0));
    g.set("timer", static_cast<std::int64_t>(0));
    g.set("winner", std::string(""));
    g.set("podiumSummary", std::string(""));
    g.set("caughtJoinSeekers", rules_.caught_join_seekers);
    g.set("seekerStartMap", rules_.seeker_start_map);
    boss_rush_stage_ = 0;
    boss_rush_defeated_ = 0;
    boss_rush_elapsed_sec_ = 0.0f;
    boss_rush_stage_elapsed_sec_ = 0.0f;
    boss_rush_advance_delay_sec_ = 0.0f;
    boss_rush_boss_seen_ = false;
    g.set("bossStage", static_cast<std::int64_t>(0));
    g.set("bossStageTotal", static_cast<std::int64_t>(kBossRushStageCount));
    g.set("bossStageName", std::string(""));
    g.set("bossStageLevel", std::string(""));
    g.set("bossesCleared", static_cast<std::int64_t>(0));
    all_ready_announced_ = false;
    last_observed_round_state_ = RoundState::Waiting;
    pending_arena_reanchor_level_.clear();
    g.set("kothHolder", std::string(""));
    g.set("kothContested", false);
    g.set("kothRotateIn", static_cast<std::int64_t>(0));
    g.set("kothZoneIdx", static_cast<std::int64_t>(-1));
    g.set("raceCount", static_cast<std::int64_t>(0));
    crown_holder_idx_ = 0xFF;
    crown_cooldown_sec_ = 0.0f;
    crown_score_accum_ = 0.0f;
    g.set("crownHolder", std::string(""));
    g.set("crownHolderIdx", static_cast<std::int64_t>(-1));
    g.set("crownCooldown", static_cast<std::int64_t>(0));
    lava_active_ = false;
    lava_wave_ = 1;
    lava_phase_sec_ = 6.0f;
    last_published_lava_phase_ = -1;
    g.set("lavaActive", false);
    g.set("lavaWave", static_cast<std::int64_t>(0));
    g.set("lavaPhaseSec", static_cast<std::int64_t>(0));
    potato_holder_idx_ = 0xFF;
    potato_fuse_sec_ = 0.0f;
    potato_shield_sec_ = 0.0f;
    potato_wave_ = 0;
    last_published_potato_fuse_ = 0;
    g.set("potatoFuse", static_cast<std::int64_t>(0));
    g.set("potatoWave", static_cast<std::int64_t>(0));
    g.set("potatoHolder", std::string(""));
    g.set("potatoShield", static_cast<std::int64_t>(0));
    br_zone_radius_ = br_zone_initial_radius_;
    br_storm_tick_accum_ = 0.0f;
    br_survive_accum_ = 0.0f;
    br_shrink_half_announced_ = false;
    br_shrink_final_announced_ = false;
    g.set("brZoneRadius", static_cast<double>(0.0));
    g.set("brAliveCount", static_cast<std::int64_t>(0));
    clear_brains(net);
    clear_hunt(net);

    // Party/competitive modes unlock all 8 PSI powers, key items & all 48 maps + Hub Warp Portal automatically;
    // Co-op Campaign respects natural area gating unless Free-Roam Override is enabled!
    if (mode != GameMode::Coop) {
        if (!net.unlock_all_powers()) {
            net.set_unlock_all_powers(true, adapter);
        }
        if (!net.unlock_all_items()) {
            net.set_unlock_all_items(true, adapter);
        }
        if (!net.hub_warp_portal()) {
            net.set_hub_warp_portal(true, adapter);
        }
        if (mode == GameMode::FreeRoam && prev_mode != GameMode::FreeRoam) {
            if (net.enemies_attack()) {
                net.set_enemies_attack(false, adapter);
            }
            if (net.attack_passive_animals()) {
                net.set_attack_passive_animals(false, adapter);
            }
            if (!net.peaceful_aggressive_animals()) {
                net.set_peaceful_aggressive_animals(true, adapter);
            }
        } else if (prev_mode == GameMode::FreeRoam && mode != GameMode::FreeRoam) {
            if (!net.enemies_attack()) {
                net.set_enemies_attack(true, adapter);
            }
            if (!net.attack_passive_animals()) {
                net.set_attack_passive_animals(true, adapter);
            }
            if (net.peaceful_aggressive_animals()) {
                net.set_peaceful_aggressive_animals(false, adapter);
            }
        }
    } else {
        const bool want_portal = net.free_roam_override();
        if (net.hub_warp_portal() != want_portal) {
            net.set_hub_warp_portal(want_portal, adapter);
        }
        if (prev_mode == GameMode::FreeRoam) {
            if (!net.enemies_attack()) {
                net.set_enemies_attack(true, adapter);
            }
            if (!net.attack_passive_animals()) {
                net.set_attack_passive_animals(true, adapter);
            }
            if (net.peaceful_aggressive_animals()) {
                net.set_peaceful_aggressive_animals(false, adapter);
            }
        }
    }

    // Clear round flags when switching modes (especially back to Co-op)
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("checkpoint", static_cast<std::int64_t>(0));
        pst.set("streak", static_cast<std::int64_t>(0));
    }
}

GameMode GameModeManager::cycle_mode(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) {
        if (adapter) {
            adapter->show_hud_message("[multiplayer] Only the Host can switch gamemodes (F11).");
        }
        return current_mode(net);
    }
    const auto next = static_cast<GameMode>((static_cast<int>(current_mode(net)) + 1) %
                                            static_cast<int>(builtin_modes().size()));
    set_mode(net, next, adapter);
    if (adapter) {
        adapter->play_sound_cue("MenuPopup");
    }
    net.send_chat("Gamemode switched to " + mode_label(net) + ". " + builtin_modes()[static_cast<std::size_t>(next)].blurb);
    return next;
}

void GameModeManager::reset_scores(CoopNetworkManager& net) {
    if (net.role() != NetworkRole::Host) return;
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("wins", static_cast<std::int64_t>(0));
        pst.set("tags", static_cast<std::int64_t>(0));
        pst.set("items", static_cast<std::int64_t>(0));
        pst.set("checkpoint", static_cast<std::int64_t>(0));
        pst.set("streak", static_cast<std::int64_t>(0));
    }
    round_number_ = 0;
    left_.clear();
    net.session().global_sync_table().set("roundNumber", static_cast<std::int64_t>(0));
    net.send_chat("All session scores have been reset!");
}

// Brings in only the players who are somewhere else, so nobody already there has to reload.
void GameModeManager::gather_in_arena(CoopNetworkManager& net, EngineAdapter* adapter,
                                      const std::string& arena, bool wait_for_anchor) {
    if (arena.empty()) return;
    if (wait_for_anchor && anchor_level(net) != arena) {
        pending_arena_reanchor_level_ = arena;
        pending_arena_reanchor_mode_ = mode_;
        arena_wait_sec_ = 0.0f;
        arena_settle_sec_ = 0.0f;
    }
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i) && players[i].level_code != arena) net.warp_player_to_level(i, arena, adapter);
    }
}

void GameModeManager::start_hide_and_seek(CoopNetworkManager& net,
                                          EngineAdapter* adapter,
                                          const std::string& arena_level,
                                          float hide_seconds,
                                          float round_seconds) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;

    if (mode_ != GameMode::HideAndSeek) {
        round_number_ = 0;
    }
    mode_ = GameMode::HideAndSeek;
    timer_sec_ = hide_seconds;
    hide_duration_sec_ = hide_seconds;
    round_duration_sec_ = round_seconds;
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(hide_seconds));
    ++round_number_;

    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();
    const std::string final_arena = arena_level.empty()
                                        ? (anchor_level(net).empty() ? std::string("CAMA") : anchor_level(net))
                                        : arena_level;
    active_arena_level_ = final_arena;
    g.set("gamemode", std::string("hide_and_seek"));
    g.set("arenaLevel", final_arena);
    g.set("roundNumber", round_number_);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Hiding));
    g.set("timer", last_published_timer_);
    g.set("winner", std::string(""));
    g.set("caughtJoinSeekers", rules_.caught_join_seekers);
    g.set("seekerStartMap", rules_.seeker_start_map);
    g.set("seekerCensors", settings_[HideCensors] > 0.5f);
    last_hider_announced_ = false;

    // Pick initial Seekers (1..3 configurable; rotates fairly across rounds)
    const auto seekers = pick_initial_seekers(net, rules_.initial_seekers, round_number_ == 1);
    pending_arena_reanchor_level_.clear();
    capture_round_roster(net);
    std::string seeker_names;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        const bool is_s = std::find(seekers.begin(), seekers.end(), i) != seekers.end();
        if (is_s) {
            if (!seeker_names.empty()) seeker_names += ", ";
            seeker_names += players[i].display_name;
        }
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", is_s);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("tags", static_cast<std::int64_t>(0));
        pst.set("streak", static_cast<std::int64_t>(0));
    }

    // If Seeker Start Map differs from Arena Map (e.g. Seekers hold in CAMA Main Hub while Hiders hide in MMI1),
    // warp Seekers to Seeker Start Map and Hiders to Arena Map; Seekers auto-warp into Arena on release!
    const bool split_seeker_start = !rules_.seeker_start_map.empty() && rules_.seeker_start_map != final_arena;
    if (split_seeker_start) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            const bool is_s = std::find(seekers.begin(), seekers.end(), i) != seekers.end();
            const std::string& want_lvl = is_s ? rules_.seeker_start_map : final_arena;
            if (players[i].level_code != want_lvl) {
                net.warp_player_to_level(i, want_lvl, adapter);
            }
        }
    } else {
        gather_in_arena(net, adapter, final_arena, false);
    }
    net.send_chat("Hide & Seek Round #" + std::to_string(round_number_) + " in " +
                  WorldRegistry::friendly_name(final_arena) + "! Seeker(s): " +
                  (seeker_names.empty() ? std::string("Host") : seeker_names) + " (" +
                  std::to_string(last_published_timer_) + "s to hide" +
                  (split_seeker_start ? (", Seekers hold in " + WorldRegistry::friendly_name(rules_.seeker_start_map)) : "") +
                  ")!");
}

// What a round collects stays collected, so repeat rounds on one map run dry.
// The maps with figments, from global.collectibles.Figment in docs/game-reference/scripts.md
static constexpr std::array<const char*, 17> kFigmentMaps = {
    "BBA1", "BBA2", "BBLT", "BVES", "BVRB", "LOMA", "MCTC", "MIFL", "MILL",
    "MIMM", "MMI1", "MMI2", "NIMP", "SACU", "THCW", "THMS", "WWMA"};

std::string GameModeManager::next_hunt_map(const CoopNetworkManager& net) {
    const std::string here = play_level(net);
    if (settings_[HuntMaps] < 0.5f) return here;
    fill_hunt_deck();
    if (hunt_deck_.back() == here) std::swap(hunt_deck_.front(), hunt_deck_.back());
    return hunt_deck_.back();
}

// A first round where the host stands, unless there's nothing to find there
std::string GameModeManager::first_hunt_map(const CoopNetworkManager& net) {
    const std::string here = anchor_level(net);
    const bool any = std::find(kFigmentMaps.begin(), kFigmentMaps.end(), here) != kFigmentMaps.end();
    if (any) return here;
    fill_hunt_deck();   // also when the setting keeps later rounds on the same map
    return hunt_deck_.back();
}

void GameModeManager::fill_hunt_deck() {
    if (!hunt_deck_.empty()) return;
    hunt_deck_.assign(kFigmentMaps.begin(), kFigmentMaps.end());
    std::shuffle(hunt_deck_.begin(), hunt_deck_.end(), round_rng_);
}

void GameModeManager::start_figment_hunt(CoopNetworkManager& net,
                                         EngineAdapter* adapter,
                                         const std::string& arena_level,
                                         float round_seconds,
                                         std::int64_t score_goal) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;

    if (mode_ != GameMode::FigmentHunt) {
        round_number_ = 0;
    }
    mode_ = GameMode::FigmentHunt;
    pending_arena_reanchor_level_.clear();
    hunt_round_duration_sec_ = round_seconds;
    hunt_score_goal_ = std::max<std::int64_t>(50, score_goal);
    timer_sec_ = round_seconds;
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(round_seconds));
    first_find_awarded_ = false;
    ++round_number_;

    // Discard any stale pickups from prior rounds
    (void)net.drain_collected_records();

    const auto& players = net.session().network_players();
    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string("figment_hunt"));
    const std::string arena = arena_level.empty() ? first_hunt_map(net) : arena_level;
    g.set("arenaLevel", arena);
    fill_hunt_deck();
    hunt_deck_.erase(std::remove(hunt_deck_.begin(), hunt_deck_.end(), arena), hunt_deck_.end());
    g.set("roundNumber", round_number_);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("timer", last_published_timer_);
    g.set("scoreGoal", hunt_score_goal_);
    g.set("winner", std::string(""));

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("items", static_cast<std::int64_t>(0));
        pst.set("isCaught", false);
    }

    begin_start_hold(net);
    gather_in_arena(net, adapter, arena, true);
    net.send_chat("Figment Hunt Round #" + std::to_string(round_number_) + " in " +
                  WorldRegistry::friendly_name(arena) + "! First to " +
                  std::to_string(hunt_score_goal_) + " pts wins (Figments +10, Cards/Vaults +25)!");
}

void GameModeManager::rebuild_koth_zones(CoopNetworkManager& net,
                                         EngineAdapter* adapter,
                                         const std::string& level_code) {
    koth_zones_.clear();
    const Vec3 anchor = net.latest_player_state(net.anchor_slot()).position;

    // 1. Prefer live grounded map-wide candidate spots scanned from the current Psychonauts level
    koth_zones_ = map_spots(adapter, level_code);

    std::uint32_t seed = static_cast<std::uint32_t>(round_number_ * 2654435761u + 17u);
    for (unsigned char ch : level_code) {
        seed = seed * 131u + static_cast<std::uint32_t>(ch);
    }

    if (koth_zones_.size() >= 2) {
        // Shuffle live map-wide spots so every round starts in a varied place across the map
        const auto now_ns = static_cast<std::uint32_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        std::mt19937 rng(seed ^ now_ns);
        std::shuffle(koth_zones_.begin(), koth_zones_.end(), rng);
        return;
    }

    // 2. Fallback when no live map entities are scanned (e.g. headless test or empty stage):
    // keep spot 0 at Host's position and scatter 7 varied map-seeded hills across wider radii.
    koth_zones_.clear();
    koth_zones_.push_back(anchor);
    static constexpr float kRadii[7] = {420.0f, 680.0f, 540.0f, 890.0f, 620.0f, 1080.0f, 760.0f};
    const float base_angle = static_cast<float>(seed % 360u) * (3.14159265f / 180.0f);
    for (int i = 0; i < 7; ++i) {
        const float ang = base_angle + static_cast<float>(i) * 2.3999632f; // Golden angle scatter
        const float r = kRadii[i];
        koth_zones_.push_back(Vec3{
            anchor.x + std::cos(ang) * r,
            anchor.y,
            anchor.z + std::sin(ang) * r,
        });
    }
}

void GameModeManager::publish_koth_zone(CoopNetworkManager& net, int zone_idx) {
    if (koth_zones_.empty()) {
        koth_zones_.push_back(net.latest_player_state(net.anchor_slot()).position);
    }
    const int n = static_cast<int>(koth_zones_.size());
    koth_zone_index_ = ((zone_idx % n) + n) % n;
    const Vec3& pos = koth_zones_[static_cast<std::size_t>(koth_zone_index_)];
    auto& g = net.session().global_sync_table();
    g.set("kothX", static_cast<double>(pos.x));
    g.set("kothY", static_cast<double>(pos.y));
    g.set("kothZ", static_cast<double>(pos.z));
    g.set("kothZoneIdx", static_cast<std::int64_t>(koth_zone_index_));
    g.set("kothZoneCount", static_cast<std::int64_t>(n));
}

void GameModeManager::start_king_of_the_mind(CoopNetworkManager& net,
                                             EngineAdapter* adapter,
                                             const std::string& arena_level,
                                             float round_seconds,
                                             std::int64_t score_goal) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;

    if (mode_ != GameMode::KingOfTheMind) {
        round_number_ = 0;
    }
    mode_ = GameMode::KingOfTheMind;
    pending_arena_reanchor_level_.clear();
    koth_round_duration_sec_ = std::max(15.0f, round_seconds);
    koth_score_goal_ = std::max<std::int64_t>(20, score_goal);
    timer_sec_ = koth_round_duration_sec_;
    koth_rotate_sec_ = settings_[KothMove];
    koth_score_accum_ = 0.0f;
    koth_leader_index_ = 0xFF;
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
    last_published_koth_rotate_ = 30;
    ++round_number_;

    // Discover varied, reachable King of the Mind hill locations across the active map
    const auto& players = net.session().network_players();
    const std::string target_lvl = arena_level.empty() ? anchor_level(net) : arena_level;
    rebuild_koth_zones(net, adapter, target_lvl);

    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string("king_of_the_mind"));
    g.set("arenaLevel", target_lvl);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_timer_);
    g.set("scoreGoal", koth_score_goal_);
    g.set("winner", std::string(""));
    g.set("kothHolder", std::string(""));
    g.set("kothContested", false);
    g.set("kothRotateIn", static_cast<std::int64_t>(30));
    publish_koth_zone(net, 0);
    force_friendly_fire(net, adapter);   // hits only push in this mode

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("streak", static_cast<std::int64_t>(0));
    }

    gather_in_arena(net, adapter, arena_level, true);
    net.send_chat("King of the Mind Round #" + std::to_string(round_number_) +
                  "! Hold the golden Psychic Beacon alone (+10 pts/s), and hit rivals to shove them out. First to " +
                  std::to_string(koth_score_goal_) + " pts wins!");
}

// Puts the checkpoints on real spots across the map, in the order that makes the shortest run
// from the start. Maps without enough known spots get a loop around the players.
void GameModeManager::build_race_course(CoopNetworkManager& net, EngineAdapter* adapter) {
    static constexpr std::array<Vec3, kRaceCheckpointCount> kLoop = {{
        // 530 from the start and 623 apart, so no two of the 260-unit checkpoints overlap
        Vec3{530.0f, 0.0f, 0.0f},
        Vec3{164.0f, 0.0f, 504.0f},
        Vec3{-429.0f, 0.0f, 312.0f},
        Vec3{-429.0f, 0.0f, -312.0f},
        Vec3{164.0f, 0.0f, -504.0f},
    }};
    constexpr float kMinGap = 600.0f;   // more than two checkpoint radii, so none overlap
    const Vec3 start = net.latest_player_state(net.anchor_slot()).position;
    race_start_ = start;
    race_start_known_ = true;

    std::vector<Vec3> spots = map_spots(adapter, play_level(net));
    std::shuffle(spots.begin(), spots.end(), round_rng_);
    std::vector<Vec3> course;
    for (const Vec3& spot : spots) {
        if (course.size() == kRaceCheckpointCount) break;
        const bool clear = distance_3d(spot, start) >= kMinGap &&
            std::all_of(course.begin(), course.end(), [&](const Vec3& c) { return distance_3d(spot, c) >= kMinGap; });
        if (clear) course.push_back(spot);
    }
    if (course.size() < kRaceCheckpointCount) {
        course.clear();
        for (const Vec3& o : kLoop) course.push_back(Vec3{start.x + o.x, start.y + o.y, start.z + o.z});
    } else {
        Vec3 from = start;
        for (auto it = course.begin(); it != course.end(); ++it) {
            std::iter_swap(it, std::min_element(it, course.end(), [&](const Vec3& a, const Vec3& b) {
                return distance_3d(from, a) < distance_3d(from, b);
            }));
            from = *it;
        }
    }

    auto& g = net.session().global_sync_table();
    for (std::size_t i = 0; i < kRaceCheckpointCount; ++i) {
        course[i].y += settings_[RaceAir];
        race_checkpoints_[i] = course[i];
        const std::string prefix = "raceCp" + std::to_string(i);
        g.set(prefix + "X", static_cast<double>(course[i].x));
        g.set(prefix + "Y", static_cast<double>(course[i].y));
        g.set(prefix + "Z", static_cast<double>(course[i].z));
    }
}

void GameModeManager::send_to_start_line(CoopNetworkManager& net, std::uint8_t player, EngineAdapter* adapter) {
    // Close around where the anchor player stands, which is known to be solid ground
    const float angle = static_cast<float>(player) * 6.2831853f / static_cast<float>(kMaxPlayers);
    net.move_player_to(player, Vec3{race_start_.x + std::cos(angle) * 50.0f, race_start_.y + 25.0f,
                                    race_start_.z + std::sin(angle) * 50.0f}, adapter);
    race_lined_mask_ |= 1u << player;
}

// Modes where everyone waits at the start line. They count down themselves, once everyone has loaded.
bool GameModeManager::has_shared_start(GameMode mode) {
    return mode == GameMode::MentalRace || mode == GameMode::FloorIsLava || mode == GameMode::FigmentHunt ||
           mode == GameMode::ScavengerHunt;
}

void GameModeManager::begin_start_hold(CoopNetworkManager& net) {
    race_hold_ = true;
    race_start_known_ = false;
    race_go_sec_ = -1.0f;
    race_wait_sec_ = 0.0f;
    race_lined_mask_ = 0;
    net.session().global_sync_table().set("raceHold", true);
}

// Everyone waits at the start line for 3, 2, 1, GO. True until the round is on.
bool GameModeManager::hold_race_start(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter,
                                      const std::string& arena) {
    const auto& players = net.session().network_players();
    const auto here = [&](std::uint8_t i) {
        return mode_player(net, i) && net.has_player_state(i) && WorldRegistry::same_map(players[i].level_code, arena);
    };
    if (race_hold_ && !race_start_known_) {
        const auto anchor = static_cast<std::uint8_t>(net.anchor_slot());
        std::uint8_t from = here(anchor) ? anchor : std::uint8_t{0xFF};
        for (std::uint8_t i = 0; i < kMaxPlayers && from == 0xFF; ++i) if (here(i)) from = i;
        if (from != 0xFF) {
            race_start_ = net.latest_player_state(from).position;
            race_start_known_ = true;
        }
    }
    bool all_here = true;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) {
            race_lined_mask_ &= ~(1u << i);   // the slot can go to someone new
            continue;
        }
        if (!here(i)) all_here = false;
        else if (race_start_known_ && !(race_lined_mask_ & (1u << i))) send_to_start_line(net, i, adapter);   // also anyone who loads in late
    }
    if (!race_hold_) return false;
    if (race_go_sec_ < 0.0f) {
        race_wait_sec_ += dt_seconds;
        if (!all_here && race_wait_sec_ < 20.0f) return true;
        race_go_sec_ = 3.0f;
        net.start_countdown(3, adapter);
        return true;
    }
    race_go_sec_ -= dt_seconds;
    if (race_go_sec_ > 0.0f) return true;
    race_hold_ = false;
    net.session().global_sync_table().set("raceHold", false);
    // Guests on older versions can move during the countdown, so they start from the line again.
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!here(i) || !race_start_known_) continue;
        const Vec3& pos = net.latest_player_state(i).position;
        if (std::hypot(pos.x - race_start_.x, pos.z - race_start_.z) > 100.0f) send_to_start_line(net, i, adapter);
    }
    return true;
}

void GameModeManager::start_mental_race(CoopNetworkManager& net,
                                        EngineAdapter* adapter,
                                        const std::string& arena_level,
                                        float round_seconds) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;

    if (mode_ != GameMode::MentalRace) {
        round_number_ = 0;
    }
    mode_ = GameMode::MentalRace;
    pending_arena_reanchor_level_.clear();
    race_round_duration_sec_ = std::max(15.0f, round_seconds);
    timer_sec_ = race_round_duration_sec_ * settings_[RaceLaps];
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
    ++round_number_;

    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();
    g.set("gamemode", std::string("mental_race"));
    g.set("arenaLevel", arena_level.empty() ? anchor_level(net) : arena_level);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_timer_);
    g.set("winner", std::string(""));
    race_total_ = race_checkpoint_total();
    g.set("raceCount", static_cast<std::int64_t>(race_total_));
    race_first_ = 0xFF;
    race_first_name_.clear();
    race_finished_ = 0;
    race_lead_ = 0;
    race_lead_sec_ = 0.0f;
    race_cp_moved_.fill(false);
    g.set("raceFirst", std::string(""));
    begin_start_hold(net);
    build_race_course(net, adapter);

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("checkpoint", static_cast<std::int64_t>(0));
        pst.set("racePlace", static_cast<std::int64_t>(0));
        pst.set("streak", static_cast<std::int64_t>(0));
    }

    gather_in_arena(net, adapter, arena_level.empty() ? anchor_level(net) : arena_level, true);
    net.send_chat("Mental Race Round #" + std::to_string(round_number_) +
                  "! Follow your radar beacon. The first through " +
                  (race_total_ > kRaceCheckpointCount
                       ? std::to_string(race_total_ / kRaceCheckpointCount) + " laps of 5 checkpoints wins!"
                       : std::string("all 5 checkpoints wins!")));
}

void GameModeManager::start_boss_rush(CoopNetworkManager& net,
                                      EngineAdapter* adapter,
                                      int start_stage,
                                      bool single_stage) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;
    const auto& stages = boss_rush_stages();
    int stage = std::clamp(start_stage, 0, kBossRushStageCount - 1);

    if (mode_ != GameMode::BossRush) {
        round_number_ = 0;
    }
    mode_ = GameMode::BossRush;
    pending_arena_reanchor_level_.clear();
    // From the start it's the bosses the host picked. One boss, or a later start, goes by the full list.
    boss_rush_order_ = picked_bosses();
    if (single_stage) {
        boss_rush_order_ = {stage};
        stage = 0;
    } else if (stage > 0) {
        boss_rush_order_.resize(kBossRushStageCount);
        std::iota(boss_rush_order_.begin(), boss_rush_order_.end(), 0);
    } else if (static_cast<int>(settings_[BossCount]) < static_cast<int>(boss_rush_order_.size())) {
        std::shuffle(boss_rush_order_.begin(), boss_rush_order_.end(), round_rng_);
        boss_rush_order_.resize(static_cast<std::size_t>(settings_[BossCount]));
        std::sort(boss_rush_order_.begin(), boss_rush_order_.end());
    }
    const int total = static_cast<int>(boss_rush_order_.size());
    boss_rush_splits_.clear();
    boss_rush_lives_ = static_cast<int>(settings_[BossLives]);
    boss_rush_downed_.fill(false);
    boss_rush_stage_ = stage;
    boss_rush_single_stage_ = single_stage;
    boss_rush_defeated_ = 0;
    boss_rush_elapsed_sec_ = 0.0f;
    boss_rush_stage_elapsed_sec_ = 0.0f;
    boss_rush_advance_delay_sec_ = 0.0f;
    boss_rush_boss_seen_ = false;
    timer_sec_ = 0.0f;
    last_published_timer_ = 0;
    ++round_number_;

    // Ensure full team kit & Co-op Boss support tools are active
    if (!net.unlock_all_powers()) net.set_unlock_all_powers(true, adapter);
    if (!net.unlock_all_items()) net.set_unlock_all_items(true, adapter);
    if (!net.coop_revive()) net.set_coop_revive(true, adapter);
    if (!net.shared_healing()) net.set_shared_healing(true, adapter);

    const auto& st = stages[static_cast<std::size_t>(boss_rush_order_[static_cast<std::size_t>(stage)])];
    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string("boss_rush"));
    g.set("arenaLevel", std::string(st.level_code));
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("roundNumber", round_number_);
    g.set("timer", static_cast<std::int64_t>(0));
    g.set("winner", std::string(""));
    g.set("bossStage", static_cast<std::int64_t>(stage + 1));
    g.set("bossStageTotal", static_cast<std::int64_t>(total));
    g.set("bossFullRun", !single_stage);
    g.set("bossLives", static_cast<std::int64_t>(boss_rush_lives_ > 0 ? boss_rush_lives_ : -1));
    g.set("bossStageName", std::string(st.boss_title));
    g.set("bossStageLevel", std::string(st.level_code));
    g.set("bossesCleared", static_cast<std::int64_t>(0));

    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
    }

    net.broadcast_warp(st.level_code, adapter);
    net.send_chat("BOSS RUSH Run #" + std::to_string(round_number_) + " - Stage " +
                  std::to_string(stage + 1) + "/" + std::to_string(total) + ": " +
                  std::string(st.boss_title) + " (" + std::string(st.level_code) +
                  (single_stage ? std::string(")! One boss, then the playlist moves on. Use /nextboss to skip it.") :
                   stage == 0 ? (total == 1 ? std::string(")! One boss this time.") :
                                 ")! Defeat all " + std::to_string(total) + " bosses together. Use /nextboss to skip a stalled stage.") :
                                std::string(")! Practice run with earlier stages skipped. Defeat bosses for stage points.")) +
                  (boss_rush_lives_ > 0 ? " The team shares " + std::to_string(boss_rush_lives_) +
                                          (boss_rush_lives_ == 1 ? " life." : " lives.") : std::string()));
}

bool GameModeManager::advance_boss_rush_stage(CoopNetworkManager& net,
                                              EngineAdapter* adapter,
                                              bool manual_skip) {
    if (net.role() != NetworkRole::Host) return false;
    if (current_mode(net) != GameMode::BossRush || round_state(net) != RoundState::Active) {
        return false;
    }

    const auto& stages = boss_rush_stages();
    const auto& players = net.session().network_players();
    auto& g = net.session().global_sync_table();

    const int cleared_stage = boss_rush_stage_;
    const int total = static_cast<int>(boss_rush_order_.size());
    if (cleared_stage < 0 || cleared_stage >= total) return false;
    const int cleared_boss = boss_rush_order_[static_cast<std::size_t>(cleared_stage)];
    const std::string cleared_name = stages[static_cast<std::size_t>(cleared_boss)].boss_title;
    if (!manual_skip) {
        ++boss_rush_defeated_;
        boss_rush_splits_.emplace_back(cleared_boss, boss_rush_stage_elapsed_sec_);
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            add_player_int(net, i, "score", 100);
            award_merit(net, i, MeritId::BossSlayer, i == net.local_global_index() ? adapter : nullptr);
        }
    }

    const int next_stage = cleared_stage + 1;
    g.set("bossesCleared", static_cast<std::int64_t>(boss_rush_defeated_));

    if (next_stage >= total || boss_rush_single_stage_) {
        const bool full_clear = boss_rush_defeated_ == (boss_rush_single_stage_ ? 1 : total);
        if (full_clear) {
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (!mode_player(net, i)) continue;
                add_player_int(net, i, "score", boss_rush_single_stage_ ? 50 : 300);
                add_player_int(net, i, "wins", 1);
            }
        }
        const std::int64_t total_sec = static_cast<std::int64_t>(boss_rush_elapsed_sec_ + 0.5f);
        const std::string took = clock_text(total_sec);
        if (full_clear && boss_rush_single_stage_) {
            finish_boss_rush(net, "TEAM (" + took + ")", "BOSS DEFEATED! " + cleared_name + " is down in " + took + "!");
        } else if (boss_rush_single_stage_) {
            finish_boss_rush(net, "NO ONE", "Boss skipped: " + cleared_name + ".");
        } else if (full_clear) {
            finish_boss_rush(net, "TEAM (" + took + ")", "BOSS RUSH CLEARED! " +
                             (total == 1 ? cleared_name + " defeated in " : "All " + std::to_string(total) + " bosses defeated in ") + took + "!");
            save_boss_time(net, total_sec);
        } else {
            finish_boss_rush(net, "Run ended with skipped stages", "Boss Rush ended in " + took + ". " +
                             std::to_string(boss_rush_defeated_) + "/" + std::to_string(total) + " bosses defeated.");
        }
        return true;
    }

    boss_rush_stage_ = next_stage;
    boss_rush_stage_elapsed_sec_ = 0.0f;
    boss_rush_advance_delay_sec_ = 0.0f;
    boss_rush_boss_seen_ = false;
    const auto& next_st = stages[static_cast<std::size_t>(boss_rush_order_[static_cast<std::size_t>(next_stage)])];
    g.set("arenaLevel", std::string(next_st.level_code));
    g.set("bossStage", static_cast<std::int64_t>(next_stage + 1));
    g.set("bossStageName", std::string(next_st.boss_title));
    g.set("bossStageLevel", std::string(next_st.level_code));
    net.broadcast_warp(next_st.level_code, adapter);
    net.send_chat(std::string(manual_skip ? "Skipped " : "DEFEATED ") + cleared_name +
                  "! Next Boss (" + std::to_string(next_stage + 1) + "/" +
                  std::to_string(total) + "): " + std::string(next_st.boss_title) +
                  " (" + std::string(next_st.level_code) + ")!");
    return true;
}

bool GameModeManager::start_active_mode_round(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) return false;
    if (net.story_waiting()) return net.start_story_now(adapter);
    if (round_state(net) == RoundState::Ended) close_chaos_vote(net, adapter);
    const std::string lvl = anchor_level(net);
    const GameMode active = current_mode(net);
    if (active == GameMode::HideAndSeek) {
        start_hide_and_seek(net, adapter, lvl.empty() ? "CAMA" : lvl, hide_duration_sec_, round_duration_sec_);
        return true;
    }
    if (active == GameMode::FigmentHunt) {
        start_figment_hunt(net, adapter, first_hunt_map(net), hunt_round_duration_sec_, hunt_score_goal_);
        return true;
    }
    if (active == GameMode::KingOfTheMind) {
        start_king_of_the_mind(net, adapter, lvl, koth_round_duration_sec_, koth_score_goal_);
        return true;
    }
    if (active == GameMode::MentalRace) {
        start_mental_race(net, adapter, lvl, race_round_duration_sec_);
        return true;
    }
    if (active == GameMode::BossRush) {
        // All seven bosses would stop the playlist for an hour
        const auto bosses = picked_bosses();
        if (playlist_enabled_) start_boss_rush(net, adapter, bosses[round_rng_() % bosses.size()], true);
        else start_boss_rush(net, adapter, 0);
        return true;
    }
    if (active == GameMode::PsychicCrown) {
        start_psychic_crown(net, adapter, lvl, crown_round_duration_sec_, crown_score_goal_);
        return true;
    }
    if (active == GameMode::FloorIsLava) {
        start_floor_is_lava(net, adapter, lvl, lava_round_duration_sec_);
        return true;
    }
    if (active == GameMode::FreezeTag) {
        start_freeze_tag(net, adapter, lvl, freeze_round_duration_sec_);
        return true;
    }
    if (active == GameMode::HotPotato) {
        start_hot_potato(net, adapter, lvl, potato_base_fuse_sec_);
        return true;
    }
    if (active == GameMode::BattleRoyale) {
        start_battle_royale(net, adapter, lvl, br_round_duration_sec_);
        return true;
    }
    if (active == GameMode::CaptureBrain) {
        start_capture_brain(net, adapter, lvl, brain_round_duration_sec_);
        return true;
    }
    if (active == GameMode::ScavengerHunt) {
        start_scavenger_hunt(net, adapter);
        return true;
    }
    if (active == GameMode::Custom) return start_custom_mode(net, adapter, lvl);
    return false;
}

bool GameModeManager::stop_round(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) {
        if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can stop the current round.");
        return false;
    }
    if (current_mode(net) == GameMode::Coop || current_mode(net) == GameMode::FreeRoam) {
        if (adapter) adapter->show_hud_message("[multiplayer] No competitive round is running in this mode.");
        return false;
    }
    auto_start_sec_ = -1.0f;
    auto_start_held_ = true;
    race_hold_ = false;
    net.session().global_sync_table().set("raceHold", false);
    lava_scouting_ = false;
    timer_sec_ = 0.0f;
    last_published_timer_ = 0;
    last_published_cooldown_ = 0;
    all_ready_announced_ = false;
    pending_arena_reanchor_level_.clear();
    last_observed_round_state_ = RoundState::Waiting;
    initial_seeker_mask_ = 0;
    freeze_grace_sec_.fill(0.0f);
    round_roster_mask_ = 0;
    late_join_handled_mask_ = 0;
    cancel_active_duel(net, adapter);
    restore_friendly_fire(net, adapter);

    auto& g = net.session().global_sync_table();
    g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
    g.set("timer", static_cast<std::int64_t>(0));
    g.set("winner", std::string(""));
    g.set("podiumSummary", std::string(""));
    boss_rush_stage_ = 0;
    boss_rush_defeated_ = 0;
    boss_rush_elapsed_sec_ = 0.0f;
    boss_rush_stage_elapsed_sec_ = 0.0f;
    boss_rush_advance_delay_sec_ = 0.0f;
    boss_rush_boss_seen_ = false;
    g.set("bossStage", static_cast<std::int64_t>(0));
    g.set("bossStageName", std::string(""));
    g.set("bossStageLevel", std::string(""));
    g.set("bossesCleared", static_cast<std::int64_t>(0));
    g.set("kothHolder", std::string(""));
    g.set("kothContested", false);
    g.set("kothZoneIdx", static_cast<std::int64_t>(-1));
    g.set("raceCount", static_cast<std::int64_t>(0));
    crown_holder_idx_ = 0xFF;
    crown_cooldown_sec_ = 0.0f;
    crown_score_accum_ = 0.0f;
    g.set("crownHolder", std::string(""));
    g.set("crownHolderIdx", static_cast<std::int64_t>(-1));
    g.set("crownCooldown", static_cast<std::int64_t>(0));
    lava_active_ = false;
    lava_wave_ = 0;
    lava_phase_sec_ = 0.0f;
    last_published_lava_phase_ = 0;
    g.set("lavaActive", false);
    g.set("lavaWave", static_cast<std::int64_t>(0));
    g.set("lavaPhaseSec", static_cast<std::int64_t>(0));
    potato_holder_idx_ = 0xFF;
    potato_fuse_sec_ = 0.0f;
    potato_shield_sec_ = 0.0f;
    potato_wave_ = 0;
    last_published_potato_fuse_ = 0;
    g.set("potatoFuse", static_cast<std::int64_t>(0));
    g.set("potatoWave", static_cast<std::int64_t>(0));
    g.set("potatoHolder", std::string(""));
    g.set("potatoShield", static_cast<std::int64_t>(0));
    br_zone_radius_ = br_zone_initial_radius_;
    g.set("brZoneRadius", static_cast<double>(0.0));
    g.set("brAliveCount", static_cast<std::int64_t>(0));
    clear_brains(net);
    clear_hunt(net);
    if (adapter) adapter->set_sky_drop_mode(false);

    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("streak", static_cast<std::int64_t>(0));
        pst.set("checkpoint", static_cast<std::int64_t>(0));
    }
    if (adapter) {
        adapter->set_local_controls_paused(false);
        adapter->play_sound_cue("MenuCancel");
        adapter->show_hud_message("[multiplayer] Current round stopped - returned to Waiting.");
    }
    net.send_chat("Host ended the current round.");
    return true;
}

bool GameModeManager::handle_chat_command(CoopNetworkManager& net, EngineAdapter* adapter, const std::string& text) {
    if (text.empty() || text[0] != '/') {
        return false;
    }

    std::istringstream iss(text);
    std::string cmd;
    iss >> cmd;
    for (char& c : cmd) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    auto resolve_optional_arena = [&](std::string& out_arena) -> bool {
        std::string raw_arg;
        if (!(iss >> raw_arg)) {
            return true;
        }
        if (auto r = WorldRegistry::resolve_level_code(raw_arg)) {
            out_arena = *r;
            return true;
        }
        if (adapter) {
            adapter->show_hud_message("[multiplayer] Unknown world '" + raw_arg + "'. Type /worlds to list destinations.");
        }
        return false;
    };

    if (cmd == "/char" || cmd == "/randomchar") {
        std::string arg;
        if (cmd == "/randomchar") {
            arg = "random";
        } else {
            iss >> arg;
        }
        std::string low_arg = to_lower_ascii(arg);
        if (low_arg == "random" || low_arg == "rand") {
            const auto& all = CharacterRegistry::builtins();
            if (!all.empty()) {
                const auto seed_ns = static_cast<std::uint32_t>(
                    std::chrono::steady_clock::now().time_since_epoch().count());
                std::mt19937 rng(seed_ns ^ static_cast<std::uint32_t>(all.size() * 7919u));
                std::size_t pick = rng() % all.size();
                if (all.size() > 1 && all[pick].id == net.local_character()) {
                    pick = (pick + 1) % all.size();
                }
                const auto& cdef = all[pick];
                if (adapter) {
                    if (net.try_switch_local_character(cdef.id, *adapter)) {
                        net.send_chat("Rolled random character: " + cdef.display_name + "!");
                    }
                } else {
                    net.set_local_character(cdef.id, nullptr);
                    net.send_chat("Rolled random character: " + cdef.display_name + "!");
                }
            }
            return true;
        }
        if (auto cdef = CharacterRegistry::find_by_short_name(arg)) {
            if (adapter) {
                if (net.try_switch_local_character(cdef->id, *adapter)) {
                    net.send_chat("Switched character to " + cdef->display_name + "!");
                }
            } else {
                net.set_local_character(cdef->id, nullptr);
                net.send_chat("Switched character to " + cdef->display_name + "!");
            }
        } else if (adapter) {
            std::string list = "[multiplayer] " + std::to_string(CharacterRegistry::builtins().size()) +
                               " Characters (use F2 -> Browse Characters or /char random):";
            for (const auto& c : CharacterRegistry::builtins()) {
                list += " " + c.short_name;
            }
            adapter->show_hud_message(list);
        }
        return true;
    }

    if (cmd == "/hidestart") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Hide & Seek.");
            return true;
        }
        std::string arena = "CAMA";
        if (resolve_optional_arena(arena)) {
            if (current_mode(net) != GameMode::HideAndSeek) set_mode(net, GameMode::HideAndSeek, adapter);
            start_hide_and_seek(net, adapter, arena, rules_.hide_time_sec, rules_.round_time_sec);
        }
        return true;
    }

    if (cmd == "/huntstart") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Figment Hunt.");
            return true;
        }
        std::string arena;
        if (resolve_optional_arena(arena)) {
            if (current_mode(net) != GameMode::FigmentHunt) set_mode(net, GameMode::FigmentHunt, adapter);
            start_figment_hunt(net, adapter, arena, rules_.round_time_sec, rules_.score_goal);
        }
        return true;
    }

    if (cmd == "/kothstart") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start King of the Mind.");
            return true;
        }
        std::string arena;
        if (resolve_optional_arena(arena)) {
            if (current_mode(net) != GameMode::KingOfTheMind) set_mode(net, GameMode::KingOfTheMind, adapter);
            start_king_of_the_mind(net, adapter, arena, rules_.round_time_sec, std::min<std::int64_t>(rules_.score_goal, 500));
        }
        return true;
    }

    if (cmd == "/racestart") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Mental Race.");
            return true;
        }
        std::string arena;
        if (resolve_optional_arena(arena)) {
            if (current_mode(net) != GameMode::MentalRace) set_mode(net, GameMode::MentalRace, adapter);
            start_mental_race(net, adapter, arena, rules_.round_time_sec);
        }
        return true;
    }

    if (cmd == "/brainstart" || cmd == "/scavengerstart") {
        const GameMode mode = cmd == "/brainstart" ? GameMode::CaptureBrain : GameMode::ScavengerHunt;
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start " + builtin_modes()[static_cast<std::size_t>(mode)].name + ".");
            return true;
        }
        std::string arena;
        if (mode != GameMode::ScavengerHunt && !resolve_optional_arena(arena)) return true;
        if (current_mode(net) != mode) set_mode(net, mode, adapter);
        if (mode == GameMode::CaptureBrain) start_capture_brain(net, adapter, arena, brain_round_duration_sec_);
        else start_scavenger_hunt(net, adapter);
        return true;
    }

    if (cmd == "/bossstart" || cmd == "/bossrush") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Boss Rush.");
            return true;
        }
        int stage_1based = 1;
        if (iss >> stage_1based) {
            stage_1based = std::clamp(stage_1based, 1, kBossRushStageCount);
        }
        if (current_mode(net) != GameMode::BossRush) set_mode(net, GameMode::BossRush, adapter);
        start_boss_rush(net, adapter, stage_1based - 1);
        return true;
    }

    if (cmd == "/nextboss") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can advance the Boss Rush stage.");
            return true;
        }
        if (!advance_boss_rush_stage(net, adapter, true) && adapter) {
            adapter->show_hud_message("[multiplayer] No active Boss Rush run. Use /bossstart or F10 in Boss Rush mode.");
        }
        return true;
    }

    if (cmd == "/crownstart" || cmd == "/keepawaystart") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Psychic Crown.");
            return true;
        }
        std::string arena;
        float dur = crown_round_duration_sec_;
        std::int64_t goal = crown_score_goal_;
        std::string tok1, tok2, tok3;
        iss >> tok1 >> tok2 >> tok3;
        auto is_num = [](const std::string& s) {
            return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
        };
        if (!tok1.empty()) {
            if (is_num(tok1)) {
                dur = std::clamp(static_cast<float>(std::atoi(tok1.c_str())), 30.0f, 600.0f);
                if (is_num(tok2)) goal = std::clamp<std::int64_t>(std::atoi(tok2.c_str()), 30, 1000);
            } else {
                auto r = WorldRegistry::resolve_level_code(tok1);
                if (!r) {
                    if (adapter) adapter->show_hud_message("[multiplayer] Unknown world '" + tok1 + "'. Type /worlds to list destinations.");
                    return true;
                }
                arena = *r;
                if (is_num(tok2)) dur = std::clamp(static_cast<float>(std::atoi(tok2.c_str())), 30.0f, 600.0f);
                if (is_num(tok3)) goal = std::clamp<std::int64_t>(std::atoi(tok3.c_str()), 30, 1000);
            }
        }
        if (current_mode(net) != GameMode::PsychicCrown) set_mode(net, GameMode::PsychicCrown, adapter);
        start_psychic_crown(net, adapter, arena, dur, goal);
        return true;
    }

    if (cmd == "/lavastart" || cmd == "/floorislava") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Floor Is Lava.");
            return true;
        }
        std::string arena;
        float dur = lava_round_duration_sec_;
        std::string tok1, tok2;
        iss >> tok1 >> tok2;
        auto is_num = [](const std::string& s) {
            return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
        };
        if (!tok1.empty()) {
            if (is_num(tok1)) {
                dur = std::clamp(static_cast<float>(std::atoi(tok1.c_str())), 30.0f, 600.0f);
            } else {
                auto r = WorldRegistry::resolve_level_code(tok1);
                if (!r) {
                    if (adapter) adapter->show_hud_message("[multiplayer] Unknown world '" + tok1 + "'. Type /worlds to list destinations.");
                    return true;
                }
                arena = *r;
                if (is_num(tok2)) dur = std::clamp(static_cast<float>(std::atoi(tok2.c_str())), 30.0f, 600.0f);
            }
        }
        if (current_mode(net) != GameMode::FloorIsLava) set_mode(net, GameMode::FloorIsLava, adapter);
        start_floor_is_lava(net, adapter, arena, dur);
        return true;
    }

    if (cmd == "/freezestart" || cmd == "/freezetag") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Psychic Freeze Tag.");
            return true;
        }
        std::string arena;
        float dur = freeze_round_duration_sec_;
        std::string tok1, tok2;
        iss >> tok1 >> tok2;
        auto is_num = [](const std::string& s) {
            return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
        };
        if (!tok1.empty()) {
            if (is_num(tok1)) {
                dur = std::clamp(static_cast<float>(std::atoi(tok1.c_str())), 30.0f, 600.0f);
            } else {
                auto r = WorldRegistry::resolve_level_code(tok1);
                if (!r) {
                    if (adapter) adapter->show_hud_message("[multiplayer] Unknown world '" + tok1 + "'. Type /worlds to list destinations.");
                    return true;
                }
                arena = *r;
                if (is_num(tok2)) dur = std::clamp(static_cast<float>(std::atoi(tok2.c_str())), 30.0f, 600.0f);
            }
        }
        if (current_mode(net) != GameMode::FreezeTag) set_mode(net, GameMode::FreezeTag, adapter);
        start_freeze_tag(net, adapter, arena, dur);
        return true;
    }

    if (cmd == "/potatostart" || cmd == "/hotpotato" || cmd == "/bombstart") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Psychic Hot Potato.");
            return true;
        }
        std::string arena;
        float fuse = potato_base_fuse_sec_;
        std::string tok1, tok2;
        iss >> tok1 >> tok2;
        auto is_num = [](const std::string& s) {
            return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
        };
        if (!tok1.empty()) {
            if (is_num(tok1)) {
                fuse = std::clamp(static_cast<float>(std::atoi(tok1.c_str())), 8.0f, 30.0f);
            } else {
                auto r = WorldRegistry::resolve_level_code(tok1);
                if (!r) {
                    if (adapter) adapter->show_hud_message("[multiplayer] Unknown world '" + tok1 + "'. Type /worlds to list destinations.");
                    return true;
                }
                arena = *r;
                if (is_num(tok2)) fuse = std::clamp(static_cast<float>(std::atoi(tok2.c_str())), 8.0f, 30.0f);
            }
        }
        if (current_mode(net) != GameMode::HotPotato) set_mode(net, GameMode::HotPotato, adapter);
        start_hot_potato(net, adapter, arena, fuse);
        return true;
    }

    if (cmd == "/battleroyale" || cmd == "/br" || cmd == "/brstart" || cmd == "/royale") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start Psychic Battle Royale.");
            return true;
        }
        std::string arena = anchor_level(net);
        float duration = br_round_duration_sec_;
        std::string tok1, tok2;
        if (iss >> tok1) {
            iss >> tok2;
            auto is_num = [](const std::string& s) {
                return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
            };
            if (is_num(tok1)) {
                duration = std::clamp(static_cast<float>(std::atoi(tok1.c_str())), 60.0f, 360.0f);
            } else {
                auto r = WorldRegistry::resolve_level_code(tok1);
                if (!r) {
                    if (adapter) adapter->show_hud_message("[multiplayer] Unknown world '" + tok1 + "'. Type /worlds to list destinations.");
                    return true;
                }
                arena = *r;
                if (is_num(tok2)) duration = std::clamp(static_cast<float>(std::atoi(tok2.c_str())), 60.0f, 360.0f);
            }
        }
        if (current_mode(net) != GameMode::BattleRoyale) set_mode(net, GameMode::BattleRoyale, adapter);
        start_battle_royale(net, adapter, arena, duration);
        return true;
    }

    if (cmd == "/hangout" || cmd == "/chill") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can switch to Free-Roam Hangout.");
            return true;
        }
        set_mode(net, GameMode::FreeRoam, adapter);
        net.send_chat("Mode switched to Free-Roam Hangout! All 8 PSI powers, key items & 48 maps unlocked!");
        return true;
    }

    if (cmd == "/loadout" || cmd == "/powers" || cmd == "/kit") {
        const GameMode active = current_mode(net);
        const std::uint8_t me_idx = net.local_global_index();
        bool is_special = false;
        if (active == GameMode::PsychicCrown) {
            const auto v = net.session().global_sync_table().get("crownHolderIdx");
            is_special = (v && std::holds_alternative<std::int64_t>(*v) && std::get<std::int64_t>(*v) == static_cast<std::int64_t>(me_idx));
        } else {
            const auto v = net.session().player_sync_table(me_idx).get("isSeeker");
            is_special = (v && std::holds_alternative<bool>(*v) && std::get<bool>(*v));
        }
        const auto kit = recommended_loadout(active, is_special);
        const bool force_unlock = (active != GameMode::Coop) || net.unlock_all_powers();
        if (adapter) {
            adapter->set_power_loadout(static_cast<int>(kit.primary),
                                       static_cast<int>(kit.slot2),
                                       static_cast<int>(kit.slot3),
                                       force_unlock);
            adapter->play_sound_cue("MenuPopup");
            adapter->show_hud_message(std::string("[multiplayer] ") + kit.role_label + " Loadout equipped: [1] " +
                                      power_name(kit.primary) + " | [2] " + power_name(kit.slot2) +
                                      " | [3] " + power_name(kit.slot3));
        }
        return true;
    }

    if (cmd == "/chaos" || cmd == "/mutators" || cmd == "/mutator") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can trigger Chaos Mutators.");
            return true;
        }
        std::string arg;
        iss >> arg;
        for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto number = [](const std::string& t) { return t.size() == 1 && t[0] >= '1' && t[0] <= '0' + kChaosCount ? t[0] - '0' : 0; };
        std::string more;
        iss >> more;
        if (arg == "off" || arg == "reset" || arg == "normal" || arg == "0") {
            apply_chaos_mutator(net, adapter, 0);
        } else if (arg == "vote") {
            set_chaos_vote(net, more == "on" || (more != "off" && !chaos_vote_));
        } else if (arg == "list") {
            std::string list;
            for (int i = 1; i <= kChaosCount; ++i) list += (i > 1 ? ", " : "") + std::to_string(i) + " " + chaos_name(i);
            if (adapter) adapter->show_hud_message("[multiplayer] /chaos <number>, or two to stack them: " + list);
        } else if (number(arg) && !more.empty() && !chaos_can_stack(number(arg), number(more))) {
            if (adapter) adapter->show_hud_message("[multiplayer] Those two don't go together. /chaos list shows them all.");
        } else if (number(arg)) {
            apply_chaos_mutator(net, adapter, number(arg), number(more));
        } else {
            apply_chaos_mutator(net, adapter, -1);
        }
        return true;
    }

    if (cmd == "/pick") {
        std::string arg;
        iss >> arg;
        const auto choices = chaos_choices(net);
        if (choices.empty()) {
            if (adapter) adapter->show_hud_message("[multiplayer] There's nothing to pick right now.");
        } else if (arg.size() != 1 || arg[0] < '0' || static_cast<std::size_t>(arg[0] - '0') >= choices.size()) {
            std::string list;
            for (std::size_t i = 0; i < choices.size(); ++i) list += (i ? ", " : "") + std::to_string(i) + " " + choices[i].name;
            if (adapter) adapter->show_hud_message("[multiplayer] /pick <number>: " + list);
        } else {
            pick_chaos_choice(net, arg[0] - '0');
            if (adapter) {
                adapter->play_sound_cue("MenuPopup");
                adapter->show_hud_message("[multiplayer] You picked " + choices[static_cast<std::size_t>(arg[0] - '0')].name + ".");
            }
        }
        return true;
    }

    if (cmd == "/bossbest") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] The best times are kept on the Host's computer. They can use /bossbest.");
            return true;
        }
        std::string run;
        for (const int boss : picked_bosses()) run += static_cast<char>('0' + boss);
        std::string list;
        for (const auto& t : best_boss_times(run)) list += (list.empty() ? "" : ", ") + clock_text(t.sec) + " " + t.names;
        net.send_chat(list.empty() ? "No Boss Rush times yet for these " + std::to_string(run.size()) + " bosses."
                                   : "Best Boss Rush times: " + list);
        return true;
    }

    if (cmd == "/randommode" || cmd == "/shuffle") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can roll a Random Party Mode.");
            return true;
        }
        pick_random_party_mode(net, adapter);
        return true;
    }

    if (cmd == "/playlist" || cmd == "/autorotate") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can configure Party Playlist auto-rotation.");
            return true;
        }
        std::string arg;
        iss >> arg;
        arg = to_lower_ascii(arg);
        if (arg.empty()) {
            // Cycle OFF -> ON -> CHAOS -> OFF
            if (!playlist_enabled_) set_party_playlist(net, adapter, true, false);
            else if (!playlist_chaos_) set_party_playlist(net, adapter, true, true);
            else set_party_playlist(net, adapter, false, false);
        } else if (arg == "off" || arg == "0" || arg == "false" || arg == "stop") {
            set_party_playlist(net, adapter, false, false);
        } else if (arg == "chaos" || arg == "mutators" || arg == "crazy") {
            set_party_playlist(net, adapter, true, true);
        } else if (arg == "on" || arg == "1" || arg == "true" || arg == "shuffle") {
            set_party_playlist(net, adapter, true, false);
        } else if (arg == "skip") {
            std::string name;
            iss >> name;
            const std::string id = resolve_mode(net, name);
            set_playlist_share(net, adapter, name, playlist_share(id) == 0 ? 1 : 0);   // again puts it back
        } else if (arg == "twice") {
            std::string name;
            iss >> name;
            const std::string id = resolve_mode(net, name);
            set_playlist_share(net, adapter, name, playlist_share(id) == 2 ? 1 : 2);
        } else {
            if (adapter) adapter->show_hud_message("[multiplayer] Usage: /playlist [on|chaos|off], or /playlist skip|twice <mode>");
        }
        return true;
    }

    if (cmd == "/nextmode" || cmd == "/skipmode") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can advance to the next party mode.");
            return true;
        }
        const RoundState rs = round_state(net);
        advance_playlist_mode(net, adapter, rs == RoundState::Active || rs == RoundState::Hiding || rs == RoundState::Ended);
        return true;
    }

    if (cmd == "/vote") {
        auto va = net.session().global_sync_table().get("voteActive");
        if (va && std::holds_alternative<bool>(*va) && std::get<bool>(*va)) {
            if (adapter) adapter->show_hud_message("[multiplayer] A lobby vote is already in progress. Use /yes or /no!");
            return true;
        }
        std::string target;
        if (!(iss >> target)) {
            if (adapter) adapter->show_hud_message("[multiplayer] Usage: /vote <mode|world> or /vote rule <pvp|lowgrav|turbo|onehit|portal|freeroam|collision>");
            return true;
        }
        std::string low = to_lower_ascii(target);
        std::string kind;
        std::string norm;
        if (low == "rule") {
            std::string rule_arg;
            if (!(iss >> rule_arg)) {
                if (adapter) adapter->show_hud_message("[multiplayer] Usage: /vote rule <pvp|lowgrav|turbo|onehit|portal|freeroam|collision>");
                return true;
            }
            const std::string rlow = to_lower_ascii(rule_arg);
            if (rlow == "pvp" || rlow == "ff" || rlow == "friendlyfire") norm = "pvp";
            else if (rlow == "lowgrav" || rlow == "moon" || rlow == "gravity") norm = "lowgrav";
            else if (rlow == "turbo" || rlow == "speed") norm = "turbo";
            else if (rlow == "onehit" || rlow == "hardcore") norm = "onehit";
            else if (rlow == "portal" || rlow == "hubportal") norm = "portal";
            else if (rlow == "freeroam" || rlow == "free_roam") norm = "freeroam";
            else if (rlow == "collision" || rlow == "bump") norm = "collision";
            else {
                if (adapter) adapter->show_hud_message("[multiplayer] Unknown rule '" + rule_arg + "'. Options: pvp, lowgrav, turbo, onehit, portal, freeroam, collision.");
                return true;
            }
            kind = "rule";
        } else if (const std::string mode_id = resolve_mode(net, low); !mode_id.empty()) {
            kind = "mode";
            norm = mode_id;
        } else if (auto resolved = WorldRegistry::resolve_level_code(target)) {
            kind = "world";
            norm = *resolved;
        } else {
            if (adapter) adapter->show_hud_message("[multiplayer] Unknown vote target '" + target + "'. Try a mode (lava, potato, freeze), world (milkman, camp), or /vote rule <name>.");
            return true;
        }
        ++local_vote_req_seq_;
        const std::string req = kind + ":" + norm + ":" + std::to_string(local_vote_req_seq_);
        net.session().player_sync_table(net.local_global_index()).set("voteReq", req);
        if (adapter) adapter->show_hud_message("[multiplayer] Submitted lobby vote: " + (kind == "rule" ? ("rule " + norm) : norm) + "...");
        return true;
    }

    if (cmd == "/yes" || cmd == "/no") {
        auto va = net.session().global_sync_table().get("voteActive");
        const bool active = va && std::holds_alternative<bool>(*va) && std::get<bool>(*va);
        if (!active) {
            if (adapter) adapter->show_hud_message("[multiplayer] No active lobby vote. Start one with /vote <mode_or_world>!");
            return true;
        }
        auto vid = net.session().global_sync_table().get("voteId");
        const std::int64_t id = (vid && std::holds_alternative<std::int64_t>(*vid)) ? std::get<std::int64_t>(*vid) : 0;
        const std::string choice = (cmd == "/yes" ? "Y:" : "N:") + std::to_string(id);
        net.session().player_sync_table(net.local_global_index()).set("voteChoice", choice);
        if (adapter) {
            adapter->play_sound_cue(cmd == "/yes" ? "MenuPopup" : "MenuCancel");
            adapter->show_hud_message(cmd == "/yes" ? "[multiplayer] You voted YES!" : "[multiplayer] You voted NO.");
        }
        return true;
    }

    if (cmd == "/duel") {
        std::string target_q;
        if (!(iss >> target_q)) {
            if (adapter) adapter->show_hud_message("[multiplayer] Usage: /duel <player> (1v1 Psychic Duel in the same level!)");
            return true;
        }
        const RoundState rs = round_state(net);
        if (net.is_teleport_blocked_by_mode() ||
            (current_mode(net) != GameMode::Coop && (rs == RoundState::Active || rs == RoundState::Hiding))) {
            if (adapter) adapter->show_hud_message("[multiplayer] Duels are disabled during active competitive rounds.");
            return true;
        }
        const std::uint8_t me = net.local_global_index();
        const std::uint8_t tgt = net.find_connected_player_by_name(target_q, true);
        if (tgt >= kMaxPlayers || tgt == me) {
            if (adapter) adapter->show_hud_message("[multiplayer] Could not find another connected player matching '" + target_q + "'.");
            return true;
        }
        const auto& nps = net.session().network_players();
        if (!nps[me].level_code.empty() && !nps[tgt].level_code.empty() && nps[me].level_code != nps[tgt].level_code) {
            if (adapter) adapter->show_hud_message("[multiplayer] " + nps[tgt].display_name + " must be in the same level to duel!");
            return true;
        }
        ++local_duel_req_seq_;
        const std::string req = std::to_string(static_cast<unsigned>(tgt)) + ":" + std::to_string(local_duel_req_seq_);
        net.session().player_sync_table(me).set("duelReq", req);
        if (adapter) {
            adapter->play_sound_cue("MenuPopup");
            adapter->show_hud_message("[multiplayer] Challenged " + nps[tgt].display_name + " to a 1v1 Psychic Duel!");
        }
        return true;
    }

    if (cmd == "/accept" || cmd == "/decline") {
        auto ds = net.session().global_sync_table().get("duelState");
        const std::int64_t state = (ds && std::holds_alternative<std::int64_t>(*ds)) ? std::get<std::int64_t>(*ds) : 0;
        auto dp2 = net.session().global_sync_table().get("duelP2");
        const std::int64_t target_idx = (dp2 && std::holds_alternative<std::int64_t>(*dp2)) ? std::get<std::int64_t>(*dp2) : -1;
        if (state != 1 || target_idx != static_cast<std::int64_t>(net.local_global_index())) {
            if (adapter) adapter->show_hud_message("[multiplayer] No pending Psychic Duel challenge for you right now.");
            return true;
        }
        auto did = net.session().global_sync_table().get("duelId");
        const std::int64_t id = (did && std::holds_alternative<std::int64_t>(*did)) ? std::get<std::int64_t>(*did) : 0;
        const std::string resp = (cmd == "/accept" ? "A:" : "D:") + std::to_string(id);
        net.session().player_sync_table(net.local_global_index()).set("duelResp", resp);
        if (adapter) {
            adapter->play_sound_cue(cmd == "/accept" ? "GoalAppear" : "MenuCancel");
            adapter->show_hud_message(cmd == "/accept" ? "[multiplayer] Accepted Psychic Duel!" : "[multiplayer] Declined Psychic Duel.");
        }
        return true;
    }

    if (cmd == "/onehit" || cmd == "/hardcore") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle One-Hit KO mode.");
            return true;
        }
        std::string flag;
        bool enable = !net.one_hit_ko();
        if (iss >> flag) {
            const std::string low = to_lower_ascii(flag);
            enable = (low == "on" || low == "1" || low == "true" || low == "yes");
        }
        net.set_one_hit_ko(enable, adapter);
        return true;
    }

    if (cmd == "/peaceful" || cmd == "/enemiesattack" || cmd == "/noenemies" || cmd == "/pacifist") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Enemies Attack / Peaceful Mode.");
            return true;
        }
        const bool is_peaceful_alias = (cmd != "/enemiesattack");
        std::string flag;
        bool want_enemies_attack = !net.enemies_attack();
        if (iss >> flag) {
            const std::string low = to_lower_ascii(flag);
            const bool parsed = (low == "on" || low == "1" || low == "true" || low == "yes");
            want_enemies_attack = is_peaceful_alias ? !parsed : parsed;
        }
        net.set_enemies_attack(want_enemies_attack, adapter);
        return true;
    }

    if (cmd == "/passiveanimals" || cmd == "/protectanimals" || cmd == "/safepassive") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Passive Animal Protection.");
            return true;
        }
        const bool is_protect_alias = (cmd != "/passiveanimals");
        std::string flag;
        bool want_attackable = !net.attack_passive_animals();
        if (iss >> flag) {
            const std::string low = to_lower_ascii(flag);
            const bool parsed = (low == "on" || low == "1" || low == "true" || low == "yes");
            want_attackable = is_protect_alias ? !parsed : parsed;
        }
        net.set_attack_passive_animals(want_attackable, adapter);
        return true;
    }

    for (std::size_t i = 0; i < kSharedOptionCount; ++i) {
        const auto& option = shared_options()[i];
        if (cmd != option.command) continue;
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message(std::string("[multiplayer] Only the Host can change ") + option.label + ".");
            return true;
        }
        std::string flag;
        bool enable = !net.shared_option(i);
        if (iss >> flag) enable = parse_bool_str(flag, enable);
        net.set_shared_option(i, enable, adapter);
        return true;
    }

    if (cmd == "/peacefulanimals" || cmd == "/safeanimals" || cmd == "/friendlywildlife") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Peaceful Aggressive Animals.");
            return true;
        }
        std::string flag;
        bool want_peaceful = !net.peaceful_aggressive_animals();
        if (iss >> flag) {
            const std::string low = to_lower_ascii(flag);
            want_peaceful = (low == "on" || low == "1" || low == "true" || low == "yes");
        }
        net.set_peaceful_aggressive_animals(want_peaceful, adapter);
        return true;
    }

    if (cmd == "/mvp" || cmd == "/leaderboard" || cmd == "/lb") {
        const auto& players = net.session().network_players();
        struct LbRow { std::string name; std::int64_t wins; std::int64_t score; std::uint8_t idx; };
        std::vector<LbRow> rows;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            rows.push_back(LbRow{players[i].display_name, read_player_int(net, i, "wins"), read_player_int(net, i, "score"), i});
        }
        std::sort(rows.begin(), rows.end(), [](const LbRow& a, const LbRow& b) {
            if (a.wins != b.wins) return a.wins > b.wins;
            if (a.score != b.score) return a.score > b.score;
            return a.idx < b.idx;
        });
        if (!rows.empty()) {
            static constexpr const char* kPlaces[3] = {"MVP #1", "#2", "#3"};
            const std::size_t n = std::min<std::size_t>(rows.size(), 3);
            std::string summary = "Session Leaderboard: ";
            for (std::size_t k = 0; k < n; ++k) {
                if (k > 0) summary += " | ";
                summary += std::string(kPlaces[k]) + " " + rows[k].name + " (" +
                           std::to_string(rows[k].wins) + "W, " + std::to_string(rows[k].score) + "pts)";
            }
            if (adapter) adapter->show_hud_message("[multiplayer] " + summary);
            net.send_chat(summary);
        }
        return true;
    }

    if (cmd == "/scale" || cmd == "/size") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change Character Scale.");
            return true;
        }
        std::string arg;
        iss >> arg;
        for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        int pct = net.player_scale_pct();
        if (arg.empty()) {
            static constexpr int kSteps[] = {55, 75, 100, 135, 165};
            pct = kSteps[0];
            for (int st : kSteps) { if (st > net.player_scale_pct()) { pct = st; break; } }
        } else if (arg == "tiny" || arg == "mini") {
            pct = 55;
        } else if (arg == "small") {
            pct = 75;
        } else if (arg == "normal" || arg == "default" || arg == "reset") {
            pct = 100;
        } else if (arg == "big" || arg == "large") {
            pct = 135;
        } else if (arg == "giant" || arg == "huge") {
            pct = 165;
        } else {
            char* endp = nullptr;
            const long parsed = std::strtol(arg.c_str(), &endp, 10);
            if (!endp || *endp != '\0' || parsed < 50 || parsed > 175) {
                if (adapter) adapter->show_hud_message("[multiplayer] Usage: /scale <tiny|small|normal|big|giant|50-175>");
                return true;
            }
            pct = static_cast<int>(parsed);
        }
        net.set_player_scale_pct(pct, adapter);
        return true;
    }

    if (cmd == "/tiny") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Tiny Mode.");
            return true;
        }
        net.set_player_scale_pct(net.player_scale_pct() <= 60 ? 100 : 55, adapter);
        return true;
    }

    if (cmd == "/giant" || cmd == "/bighead") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Giant Mode.");
            return true;
        }
        net.set_player_scale_pct(net.player_scale_pct() >= 150 ? 100 : 160, adapter);
        return true;
    }

    if (cmd == "/countdown" || cmd == "/cd") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start a synced Psychic Countdown.");
            return true;
        }
        int sec = 3;
        std::string arg;
        if (iss >> arg) {
            char* endp = nullptr;
            const long parsed = std::strtol(arg.c_str(), &endp, 10);
            if (!endp || *endp != '\0' || parsed < 3 || parsed > 10) {
                if (adapter) adapter->show_hud_message("[multiplayer] Usage: /countdown <3-10>");
                return true;
            }
            sec = static_cast<int>(parsed);
        }
        net.start_countdown(sec, adapter);
        return true;
    }

    if (cmd == "/spectate" || cmd == "/spec") {
        std::string arg;
        iss >> arg;
        if (adapter) net.toggle_spectate(*adapter, arg);
        return true;
    }

    if (cmd == "/photo" || cmd == "/hud") {
        std::string arg;
        iss >> arg;
        const std::string low = to_lower_ascii(arg);
        bool next_state = !net.photo_mode();
        if (low == "on" || low == "hide" || low == "1") next_state = true;
        else if (low == "off" || low == "show" || low == "0") next_state = false;
        net.set_photo_mode(next_state, adapter);
        return true;
    }

    if (cmd == "/radar") {
        std::string arg;
        iss >> arg;
        const std::string low = to_lower_ascii(arg);
        bool next_state = !net.show_radar();
        if (low == "on" || low == "show" || low == "1" || low == "true") next_state = true;
        else if (low == "off" || low == "hide" || low == "0" || low == "false") next_state = false;
        net.set_show_radar(next_state, adapter);
        return true;
    }

    if (cmd == "/compacthud" || cmd == "/compact" || cmd == "/hudcompact") {
        std::string arg;
        iss >> arg;
        const std::string low = to_lower_ascii(arg);
        bool next_state = !net.compact_hud();
        if (low == "on" || low == "1" || low == "true") next_state = true;
        else if (low == "off" || low == "0" || low == "false") next_state = false;
        net.set_compact_hud(next_state, adapter);
        return true;
    }

    if (cmd == "/stopround") {
        stop_round(net, adapter);
        return true;
    }

    if (cmd == "/warp") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can warp everyone (use /goto <world> for yourself).");
            return true;
        }
        if (!net.locked_map().empty()) {
            if (adapter) {
                adapter->play_sound_cue("MenuCancel");
                adapter->show_hud_message(net.story_waiting()
                                              ? "[multiplayer] Everyone is waiting here for the story to start."
                                              : "[multiplayer] This round stays on its map. Use /stopround first.");
            }
            return true;
        }
        std::string level;
        if (iss >> level) {
            if (auto resolved = WorldRegistry::resolve_level_code(level)) {
                if (net.is_coop_gated() && *resolved != "CAMA") {
                    if (adapter) {
                        adapter->play_sound_cue("MenuCancel");
                        adapter->show_hud_message("[multiplayer] Co-op Gated Mode: enable Free-Roam Override (/freeroam on) to warp to locked areas.");
                    }
                    return true;
                }
                net.broadcast_warp(*resolved, adapter);
                net.send_chat("Host warping everyone to " + WorldRegistry::short_label(*resolved) + "!");
            } else if (adapter) {
                adapter->show_hud_message("[multiplayer] Unknown world '" + level + "'. Type /worlds to list destinations.");
            }
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Usage: /warp <world> (e.g. camp, milkman, velvetopia, MMI1; see /worlds)");
        }
        return true;
    }

    if (cmd == "/save") {
        net.save_coop_progress(adapter, false);
        return true;
    }

    if (cmd == "/freeroam") {
        std::string flag;
        if (net.role() == NetworkRole::Host) {
            bool enable = !net.free_roam_override();
            if (iss >> flag) {
                const std::string low = to_lower_ascii(flag);
                enable = (low == "on" || low == "1" || low == "true" || low == "yes");
            }
            net.set_free_roam_override(enable, adapter);
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Only the Host can toggle Co-op Free-Roam Override.");
        }
        return true;
    }

    if (cmd == "/hidetime") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change hiding time.");
            return true;
        }
        int sec = 0;
        if (iss >> sec && sec >= 5 && sec <= 120) {
            rules_.hide_time_sec = static_cast<float>(sec);
            hide_duration_sec_ = rules_.hide_time_sec;
            net.send_chat("Hide & Seek hiding time set to " + std::to_string(sec) + "s.");
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Usage: /hidetime <5..120> (current: " +
                                      std::to_string(static_cast<int>(rules_.hide_time_sec)) + "s)");
        }
        return true;
    }

    if (cmd == "/roundtime") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change round length.");
            return true;
        }
        int sec = 0;
        if (iss >> sec && sec >= 30 && sec <= 600) {
            rules_.round_time_sec = static_cast<float>(sec);
            configure_rules(rules_);
            net.send_chat("Round length set to " + std::to_string(sec) + "s.");
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Usage: /roundtime <30..600> (current: " +
                                      std::to_string(static_cast<int>(rules_.round_time_sec)) + "s)");
        }
        return true;
    }

    if (cmd == "/seekers") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change starting seeker count.");
            return true;
        }
        int n = 0;
        if (iss >> n && n >= 1 && n <= 3) {
            rules_.initial_seekers = n;
            net.send_chat("Starting Seekers / Alpha Censors set to " + std::to_string(n) + ".");
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Usage: /seekers <1|2|3> (current: " +
                                      std::to_string(rules_.initial_seekers) + ")");
        }
        return true;
    }

    if (cmd == "/caughtjoin") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Caught Join Seekers.");
            return true;
        }
        std::string flag;
        bool enable = !rules_.caught_join_seekers;
        if (iss >> flag) {
            const std::string low = to_lower_ascii(flag);
            enable = (low == "on" || low == "1" || low == "true" || low == "yes");
        }
        rules_.caught_join_seekers = enable;
        net.session().global_sync_table().set("caughtJoinSeekers", enable);
        net.send_chat(enable ? "Hide & Seek: Caught players now join the Seekers!"
                             : "Hide & Seek: Classic mode (caught players do not become Seekers).");
        return true;
    }

    if (cmd == "/seekermap") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can set the Seeker Start Map.");
            return true;
        }
        std::string world;
        if (iss >> world) {
            if (auto resolved = WorldRegistry::resolve_level_code(world)) {
                rules_.seeker_start_map = *resolved;
                net.session().global_sync_table().set("seekerStartMap", *resolved);
                net.send_chat("Seeker Start Map set to " + WorldRegistry::short_label(*resolved) + ".");
            } else if (adapter) {
                adapter->show_hud_message("[multiplayer] Unknown world '" + world + "'.");
            }
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Seeker Start Map: " +
                                      WorldRegistry::short_label(rules_.seeker_start_map) +
                                      " (use /seekermap <world>)");
        }
        return true;
    }

    if (cmd == "/markspot") {
        std::string what;
        iss >> what;
        mark_spot(net, adapter, what);
        return true;
    }

    if (cmd == "/goto") {
        std::string world;
        if (adapter) {
            if (iss >> world) {
                net.goto_world(world, *adapter);
            } else {
                adapter->show_hud_message("[multiplayer] Usage: /goto <world> (e.g. camp, milkman, milla, velvetopia; see /worlds)");
            }
        }
        return true;
    }

    if (cmd == "/hub" || cmd == "/camp") {
        if (adapter) {
            net.return_to_main_hub(*adapter);
        }
        return true;
    }

    if (cmd == "/cu" || cmd == "/unconscious" || cmd == "/doors") {
        if (adapter) {
            net.enter_collective_unconscious(*adapter);
        }
        return true;
    }

    if (cmd == "/cuportal") {
        if (adapter) {
            net.drop_world_portal("CU", *adapter);
        }
        return true;
    }

    if (cmd == "/allitems") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Unlock All Items.");
            return true;
        }
        std::string arg;
        bool enable = !net.unlock_all_items();
        if (iss >> arg) {
            for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (arg == "on" || arg == "true" || arg == "1") enable = true;
            else if (arg == "off" || arg == "false" || arg == "0") enable = false;
        }
        net.set_unlock_all_items(enable, adapter);
        return true;
    }

    if (cmd == "/collision") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Player Collision.");
            return true;
        }
        std::string arg;
        bool enable = !net.player_collision();
        if (iss >> arg) {
            for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (arg == "on" || arg == "true" || arg == "1") enable = true;
            else if (arg == "off" || arg == "false" || arg == "0") enable = false;
        }
        net.set_player_collision(enable, adapter);
        return true;
    }

    if (cmd == "/friendlyfire" || cmd == "/ff") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Friendly Fire.");
            return true;
        }
        std::string arg;
        bool enable = !net.friendly_fire();
        if (iss >> arg) {
            for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (arg == "on" || arg == "true" || arg == "1") enable = true;
            else if (arg == "off" || arg == "false" || arg == "0") enable = false;
        }
        net.set_friendly_fire(enable, adapter);
        return true;
    }

    if (cmd == "/difficulty" || cmd == "/diff") {
        std::string preset;
        if (!(iss >> preset)) {
            if (adapter) {
                adapter->show_hud_message(
                    "[multiplayer] Enemy Difficulty: DMG " + std::to_string(net.enemy_damage_pct()) +
                    "% | HP " + std::to_string(net.enemy_health_pct()) +
                    "% | SPD " + std::to_string(net.enemy_speed_pct()) +
                    "% (Presets: easy, normal, hard, nightmare, raid)");
            }
            return true;
        }
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change Enemy Difficulty.");
            return true;
        }
        for (char& c : preset) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (preset == "easy") {
            net.set_enemy_difficulty(50, 75, 85, adapter);
        } else if (preset == "normal" || preset == "default") {
            net.set_enemy_difficulty(100, 100, 100, adapter);
        } else if (preset == "hard") {
            net.set_enemy_difficulty(150, 150, 125, adapter);
        } else if (preset == "nightmare") {
            net.set_enemy_difficulty(200, 250, 150, adapter);
        } else if (preset == "raid" || preset == "boss") {
            net.set_enemy_difficulty(250, 400, 150, adapter);
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Unknown preset. Use: /difficulty <easy|normal|hard|nightmare|raid>");
        }
        return true;
    }

    if (cmd == "/enemydmg" || cmd == "/enemyhp" || cmd == "/enemyspeed") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can adjust enemy difficulty multipliers.");
            return true;
        }
        std::string arg;
        if (!(iss >> arg)) {
            if (adapter) {
                adapter->show_hud_message(
                    "[multiplayer] Usage: /enemydmg <0-400> | /enemyhp <50-500> | /enemyspeed <50-250> (or 1.5x)");
            }
            return true;
        }
        for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        int pct = 0;
        bool valid_num = false;
        if (!arg.empty() && arg.back() == 'x') {
            std::string num_part = arg.substr(0, arg.size() - 1);
            char* endp = nullptr;
            const double mult = std::strtod(num_part.c_str(), &endp);
            if (!num_part.empty() && endp && *endp == '\0' && std::isfinite(mult) && (mult > 0.0 || (mult == 0.0 && cmd == "/enemydmg"))) {
                pct = static_cast<int>(mult * 100.0 + 0.5);
                valid_num = true;
            }
        } else {
            std::string num_part = arg;
            if (!num_part.empty() && num_part.back() == '%') num_part.pop_back();
            char* endp = nullptr;
            const long val = std::strtol(num_part.c_str(), &endp, 10);
            if (!num_part.empty() && endp && *endp == '\0' && (val > 0 || (val == 0 && cmd == "/enemydmg"))) {
                pct = static_cast<int>(val);
                valid_num = true;
            }
        }
        if (!valid_num) {
            if (adapter) {
                adapter->show_hud_message("[multiplayer] Invalid multiplier '" + arg + "'. Example: /enemydmg 150 or /enemydmg 1.5x");
            }
            return true;
        }
        int dmg = net.enemy_damage_pct();
        int hp = net.enemy_health_pct();
        int spd = net.enemy_speed_pct();
        if (cmd == "/enemydmg") dmg = pct;
        else if (cmd == "/enemyhp") hp = pct;
        else spd = pct;
        net.set_enemy_difficulty(dmg, hp, spd, adapter);
        return true;
    }

    if (cmd == "/revive") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Co-op Psychic Revive.");
            return true;
        }
        std::string arg;
        bool enable = !net.coop_revive();
        if (iss >> arg) {
            for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (arg == "on" || arg == "true" || arg == "1") enable = true;
            else if (arg == "off" || arg == "false" || arg == "0") enable = false;
        }
        net.set_coop_revive(enable, adapter);
        return true;
    }

    if (cmd == "/gravity" || cmd == "/grav") {
        std::string arg;
        if (!(iss >> arg)) {
            if (adapter) {
                adapter->show_hud_message("[multiplayer] Gravity: " + std::to_string(net.gravity_pct()) +
                                          "% (Usage: /gravity <25-200|moon|low|normal|heavy>)");
            }
            return true;
        }
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change Server Gravity.");
            return true;
        }
        for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        int pct = -1;
        if (arg == "moon") pct = 50;
        else if (arg == "low") pct = 75;
        else if (arg == "normal" || arg == "default") pct = 100;
        else if (arg == "heavy" || arg == "high") pct = 150;
        else {
            std::string num = arg;
            if (!num.empty() && num.back() == '%') num.pop_back();
            char* endp = nullptr;
            const long v = std::strtol(num.c_str(), &endp, 10);
            if (!num.empty() && endp && *endp == '\0' && v > 0) pct = static_cast<int>(v);
        }
        if (pct < 0) {
            if (adapter) adapter->show_hud_message("[multiplayer] Invalid gravity value. Use 25-200, moon, low, normal, or heavy.");
            return true;
        }
        net.set_physics_modifiers(pct, net.player_speed_pct(), adapter);
        return true;
    }

    if (cmd == "/moon") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Moon Gravity.");
            return true;
        }
        const int next_grav = (net.gravity_pct() == 50) ? 100 : 50;
        net.set_physics_modifiers(next_grav, net.player_speed_pct(), adapter);
        return true;
    }

    if (cmd == "/speed" || cmd == "/playerspeed") {
        std::string arg;
        if (!(iss >> arg)) {
            if (adapter) {
                adapter->show_hud_message("[multiplayer] Player Speed: " + std::to_string(net.player_speed_pct()) +
                                          "% (Usage: /speed <50-250|slow|normal|fast|turbo|hyper>)");
            }
            return true;
        }
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change Player Speed.");
            return true;
        }
        for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        int pct = -1;
        if (arg == "slow") pct = 75;
        else if (arg == "normal" || arg == "default") pct = 100;
        else if (arg == "fast") pct = 125;
        else if (arg == "turbo") pct = 150;
        else if (arg == "hyper") pct = 200;
        else {
            std::string num = arg;
            if (!num.empty() && num.back() == '%') num.pop_back();
            char* endp = nullptr;
            const long v = std::strtol(num.c_str(), &endp, 10);
            if (!num.empty() && endp && *endp == '\0' && v > 0) pct = static_cast<int>(v);
        }
        if (pct < 0) {
            if (adapter) adapter->show_hud_message("[multiplayer] Invalid speed value. Use 50-250, slow, normal, fast, turbo, or hyper.");
            return true;
        }
        net.set_physics_modifiers(net.gravity_pct(), pct, adapter);
        return true;
    }

    if (cmd == "/turbo") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Turbo Speed.");
            return true;
        }
        const int next_spd = (net.player_speed_pct() == 150) ? 100 : 150;
        net.set_physics_modifiers(net.gravity_pct(), next_spd, adapter);
        return true;
    }

    if (cmd == "/checkpoint" || cmd == "/cp" || cmd == "/setcp") {
        if (adapter) {
            net.drop_team_checkpoint(*adapter);
        }
        return true;
    }

    if (cmd == "/returncp" || cmd == "/warpcp" || cmd == "/gotocp") {
        if (adapter) {
            net.warp_to_team_checkpoint(*adapter);
        }
        return true;
    }

    if (cmd == "/clearcp") {
        net.clear_team_checkpoint(adapter);
        return true;
    }

    if (cmd == "/sharedheal" || cmd == "/sharedhealing") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can toggle Shared Co-op Healing.");
            return true;
        }
        std::string arg;
        bool enable = !net.shared_healing();
        if (iss >> arg) {
            for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (arg == "on" || arg == "true" || arg == "1") enable = true;
            else if (arg == "off" || arg == "false" || arg == "0") enable = false;
        }
        net.set_shared_healing(enable, adapter);
        return true;
    }

    if (cmd == "/emote" || cmd == "/e") {
        std::string which;
        if (!(iss >> which)) {
            if (adapter) {
                adapter->show_hud_message("[multiplayer] Emotes: /emote <wave|cheer|dance|laugh|taunt|help|follow|boss|gg>");
            }
            return true;
        }
        if (adapter && !net.send_tactical_emote(which, *adapter)) {
            adapter->show_hud_message("[multiplayer] Unknown emote. Try: wave, cheer, dance, laugh, taunt, help, follow, boss, gg");
        }
        return true;
    }

    if (cmd == "/helpme" || cmd == "/sos") {
        if (adapter) net.send_tactical_emote("help", *adapter);
        return true;
    }

    if (cmd == "/followme") {
        if (adapter) net.send_tactical_emote("follow", *adapter);
        return true;
    }

    if (cmd == "/gg") {
        if (adapter) net.send_tactical_emote("gg", *adapter);
        return true;
    }

    if (cmd == "/townportal" || cmd == "/tpportal") {
        if (adapter) {
            net.drop_world_portal("CAMA", *adapter);
            award_merit(net, net.local_global_index(), MeritId::CampLegend, adapter);
        }
        return true;
    }

    if (cmd == "/dropportal" || cmd == "/conjure") {
        std::string world;
        if (adapter) {
            if (iss >> world) {
                net.drop_world_portal(world, *adapter);
            } else {
                net.drop_world_portal("CAMA", *adapter);
            }
            award_merit(net, net.local_global_index(), MeritId::CampLegend, adapter);
        }
        return true;
    }

    if (cmd == "/closeportal") {
        net.close_local_world_portal(adapter);
        return true;
    }

    if (cmd == "/stats") {
        if (adapter) {
            const auto& prog = net.saved_progression();
            int power_count = 0;
            for (int b = 0; b < 8; ++b) {
                if ((prog.unlocked_powers & (1u << b)) != 0u) ++power_count;
            }
            int connected = 0;
            int active_portals = 0;
            const auto& players = net.session().network_players();
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected;
                if (net.active_world_portal(i).has_value()) ++active_portals;
            }
            const auto collected = net.entity_store().list_all_collected().size();
            adapter->show_hud_message("[multiplayer] Team Stats | Rank " + std::to_string(prog.psi_rank) +
                                      " | Arrowheads " + std::to_string(prog.arrowheads) +
                                      " | Powers " + std::to_string(power_count) + "/8" +
                                      " | Items " + std::to_string(collected) +
                                      " | Portals " + std::to_string(active_portals) +
                                      " | Players " + std::to_string(connected) + "/16");
        }
        return true;
    }

    if (cmd == "/portal") {
        std::string flag;
        if (net.role() == NetworkRole::Host) {
            bool enable = !net.hub_warp_portal();
            if (iss >> flag) {
                const std::string low = to_lower_ascii(flag);
                enable = (low == "on" || low == "1" || low == "true" || low == "yes");
            }
            net.set_hub_warp_portal(enable, adapter);
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Only the Host can toggle the Hub Warp Portal (walk into it in CAMA or press F2).");
        }
        return true;
    }

    if (cmd == "/worlds") {
        if (adapter) {
            adapter->show_hud_message("[multiplayer] 48 worlds ready! Use F2 -> Psychic Warp Portal, /hub (Main Campgrounds), or /goto <code|alias> (e.g. camp, cabins, beach, lodge, sasha, tumbler, milla, lungfish, milkman, theater, waterloo, velvetopia, asylum, loboto, meat).");
        }
        return true;
    }

    if (cmd == "/unstuck") {
        if (adapter) {
            net.unstuck_local_player(*adapter);
        }
        return true;
    }

    if (cmd == "/mode") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change the gamemode.");
            return true;
        }
        std::string m;
        if (iss >> m) {
            const std::string id = resolve_mode(net, m);
            if (id.empty()) {
                if (adapter) adapter->show_hud_message("[multiplayer] Modes: coop, freeroam, hideseek, hunt, koth, race, bossrush, crown, lava, freeze, potato, br, brain, scavenger. F2 lists them all.");
                return true;
            }
            set_mode_by_id(net, id, adapter);
            const bool rounds = mode_ != GameMode::Coop && mode_ != GameMode::FreeRoam;
            net.send_chat("Mode switched to " + mode_label(net) + "!" + (rounds ? " It starts when everyone is ready, or when the Host presses F10." : ""));
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Usage: /mode <coop|freeroam|hideseek|hunt|koth|race|bossrush|crown|lava|freeze|potato|br|brain|scavenger>");
        }
        return true;
    }

    if (cmd == "/modeset") {
        const GameMode mode = current_mode(net);
        std::string key, value;
        iss >> key >> value;
        key = to_lower_ascii(key);
        const auto& defs = mode_settings();
        const auto describe = [&](int i) {
            char num[32];
            std::snprintf(num, sizeof(num), "%g", static_cast<double>(settings_[i]));
            return std::string(defs[i].key) + "=" + num + defs[i].unit;
        };
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change mode settings.");
            return true;
        }
        if (key == "reset") {
            for (int i = 0; i < kSettingCount; ++i) set_setting(net, static_cast<SettingId>(i), defs[i].standard);
            net.send_chat("Mode settings are back to normal.");
            return true;
        }
        if (!key.empty()) {
            for (int i = 0; i < kSettingCount; ++i) {
                if (key != defs[i].key) continue;
                char* end = nullptr;
                const float number = std::strtof(value.c_str(), &end);
                if (value.empty() || end == value.c_str() || *end != '\0' || !std::isfinite(number)) {
                    char range[96];
                    std::snprintf(range, sizeof(range), " (%g to %g, normally %g)", static_cast<double>(defs[i].min),
                                  static_cast<double>(defs[i].max), static_cast<double>(defs[i].standard));
                    if (adapter) adapter->show_hud_message("[multiplayer] " + describe(i) + range);
                    return true;
                }
                set_setting(net, static_cast<SettingId>(i), number);
                net.send_chat(builtin_modes()[static_cast<std::size_t>(defs[i].mode)].name + ": " + describe(i));
                return true;
            }
            if (adapter) adapter->show_hud_message("[multiplayer] Unknown setting '" + key + "'. /modeset lists the ones for this mode.");
            return true;
        }
        std::string list;
        for (int i = 0; i < kSettingCount; ++i) {
            if (defs[i].mode == mode) list += (list.empty() ? "" : ", ") + describe(i);
        }
        if (adapter) {
            adapter->show_hud_message(list.empty() ? "[multiplayer] This mode has no extra settings."
                                                   : "[multiplayer] /modeset <name> <value>: " + list);
        }
        return true;
    }

    if (cmd == "/autostart" || cmd == "/roundbreak") {
        const bool start = cmd == "/autostart";
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can change how rounds start.");
            return true;
        }
        std::string arg;
        iss >> arg;
        arg = to_lower_ascii(arg);
        const int value = std::atoi(arg.c_str());
        const int low = start ? 2 : 10;
        const int high = start ? static_cast<int>(kMaxPlayers) : 120;
        const bool off = arg == "off" || arg == "0";
        if (!off && (value < low || value > high)) {
            if (adapter) {
                adapter->show_hud_message("[multiplayer] Usage: " + cmd + " <" + std::to_string(low) + "-" + std::to_string(high) +
                                          "|off>. With off, the host starts " + (start ? "the round." : "each round."));
            }
            return true;
        }
        (start ? rules_.auto_start_players : rules_.round_break_sec) = off ? 0 : value;
        if (start) auto_start_held_ = false;
        net.send_chat(start ? (off ? std::string("The host starts the round.") : "Rounds start by themselves with " + std::to_string(value) + " players.")
                            : (off ? std::string("The host starts each round.") : std::to_string(value) + " seconds between rounds."));
        return true;
    }

    if (cmd == "/firstto" || cmd == "/match") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start a match.");
            return true;
        }
        std::string arg;
        iss >> arg;
        arg = to_lower_ascii(arg);
        const int wins = std::atoi(arg.c_str());
        if (arg != "off" && arg != "0" && (wins < 2 || wins > 10)) {
            if (adapter) adapter->show_hud_message("[multiplayer] Usage: /firstto <2-10|off> (current: " +
                                                   (rules_.match_wins ? std::to_string(rules_.match_wins) : std::string("off")) + ")");
            return true;
        }
        rules_.match_wins = (arg == "off") ? 0 : wins;
        match_over_ = false;
        auto& g = net.session().global_sync_table();
        g.set("matchWins", static_cast<std::int64_t>(rules_.match_wins));
        g.set("matchChampion", std::string(""));
        if (rules_.match_wins == 0) {
            net.send_chat("Match play is off.");
        } else {
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) net.session().player_sync_table(i).set("wins", static_cast<std::int64_t>(0));
            }
            for (auto& p : left_) p.wins = 0;
            net.send_chat("New match! First to " + std::to_string(rules_.match_wins) + " round wins.");
        }
        return true;
    }

    if (cmd == "/lastround") {
        const auto v = net.session().global_sync_table().get("lastRound");
        const bool have = v && std::holds_alternative<std::string>(*v) && !std::get<std::string>(*v).empty();
        if (adapter) adapter->show_hud_message(have ? "[multiplayer] " + std::get<std::string>(*v)
                                                    : std::string("[multiplayer] No round has finished yet."));
        return true;
    }

    if (cmd == "/scores") {
        const auto& players = net.session().network_players();
        std::string summary = "Scores:";
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            summary += " " + players[i].display_name + "=" +
                       std::to_string(read_player_int(net, i, "score")) + "pts(" +
                       std::to_string(read_player_int(net, i, "wins")) + "W)";
        }
        net.send_chat(summary);
        return true;
    }

    if (cmd == "/resetscores") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can reset scores.");
            return true;
        }
        reset_scores(net);
        return true;
    }

    if (cmd == "/cutscenes") {
        std::string flag;
        if (net.role() == NetworkRole::Host) {
            bool keep = false;
            if (iss >> flag) {
                for (char& c : flag) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                keep = (flag == "on" || flag == "1" || flag == "true" || flag == "story");
            } else {
                auto cur = net.session().global_sync_table().get("keep_cutscenes");
                const bool cur_keep = (cur.has_value() && std::holds_alternative<bool>(*cur))
                                          ? std::get<bool>(*cur)
                                          : false;
                keep = !cur_keep;
            }
            net.set_keep_cutscenes(keep, adapter);
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Only the Host can toggle cutscenes.");
        }
        return true;
    }

    if (cmd == "/invite") {
        if (adapter) {
            int count = 0;
            const std::string cap = "/" + std::to_string(net.server_is_dedicated() ? kMaxPlayers - 1 : kMaxPlayers);
            for (std::size_t i = 0; i < kMaxPlayers; ++i) {
                if (net.is_mode_player(i)) ++count;   // a dedicated server isn't a player
            }
            if (net.relay_enabled() && !net.room_code().empty()) {
                const std::string invite = net.online_invite();
                if (!invite.empty()) {
                    // The part after # lets friends check they reached this game and not a stand-in.
                    adapter->show_hud_message("[multiplayer] Invite: " + invite + " (" + std::to_string(count) +
                                              cap + " players)");
                } else if (net.role() == NetworkRole::Host) {
                    // The code could still turn out to be someone else's room
                    adapter->show_hud_message("[multiplayer] Your room isn't online yet. Try /invite again in a moment.");
                } else {
                    adapter->show_hud_message("[multiplayer] Online Room Code: " + net.room_code() +
                                              " (UDP:" + std::to_string(net.local_port()) + ", " +
                                              std::to_string(count) + cap + " players)" +
                                              (net.relay_host_verified() ? ", host verified" : ""));
                }
            } else if (net.role() == NetworkRole::Host) {
                adapter->show_hud_message("[multiplayer] Hosting LAN on UDP:" + std::to_string(net.local_port()) +
                                          " (" + std::to_string(count) + cap + " players; visible on Join tab)");
            } else {
                adapter->show_hud_message("[multiplayer] Connected to session (" + std::to_string(count) + cap + " players)");
            }
        }
        return true;
    }

    if (cmd == "/leave") {
        if (adapter && net.role() != NetworkRole::Disconnected) {
            reset_session();
            net.leave_multiplayer(*adapter);
        }
        return true;
    }

    if (cmd == "/allpowers") {
        std::string flag;
        if (net.role() == NetworkRole::Host) {
            bool enable = !net.unlock_all_powers();
            if (iss >> flag) {
                const std::string low = to_lower_ascii(flag);
                enable = (low == "on" || low == "1" || low == "true" || low == "all" || low == "yes");
            }
            net.set_unlock_all_powers(enable, adapter);
        } else if (adapter) {
            adapter->show_hud_message("[multiplayer] Only the Host can toggle Unlock All PSI Powers.");
        }
        return true;
    }

    if (cmd == "/rules") {
        // The rules screen itself is src/ui/game_rules.h. This prints a summary where there's no menu.
        std::string what, on;
        iss >> what >> on;
        what = to_lower_ascii(what);
        if (what == "show" || what == "popup") {
            if (net.role() != NetworkRole::Host) {
                if (adapter) {
                    adapter->show_hud_message(what == "show" ? "[multiplayer] Only the Host can show everyone the rules."
                                                             : "[multiplayer] Only the Host can turn the rules pop-up on or off.");
                }
            } else if (what == "show") {
                net.show_rules_to_everyone();
            } else {
                on = to_lower_ascii(on);
                net.set_rules_popup(on == "on" || on == "1" || (on != "off" && on != "0" && !net.rules_popup()), adapter);
            }
            return true;
        }
        if (adapter) {
            const std::string mname = mode_label(net);

            auto kc = net.session().global_sync_table().get("keep_cutscenes");
            const bool keep_cs = (kc.has_value() && std::holds_alternative<bool>(*kc)) ? std::get<bool>(*kc) : false;
            auto lk = net.session().global_sync_table().get("lobby_locked");
            const bool locked = (lk.has_value() && std::holds_alternative<bool>(*lk)) ? std::get<bool>(*lk) : net.lobby_locked();
            int count = 0;
            for (const auto& p : net.session().network_players()) {
                if (p.connected) ++count;
            }
            adapter->show_hud_message(
                "[multiplayer] Rules: " + mname +
                " | Pwr=" + (net.unlock_all_powers() ? "All" : "Prog") +
                " | Item=" + (net.unlock_all_items() ? "All" : "Prog") +
                " | Coll=" + (net.player_collision() ? "ON" : "OFF") +
                " | FF=" + (net.friendly_fire() ? "ON" : "OFF") +
                " | 1Hit=" + (net.one_hit_ko() ? "ON" : "OFF"));
            adapter->show_hud_message(
                "[multiplayer] Mods: Grav=" + std::to_string(net.gravity_pct()) + "%" +
                " | Spd=" + std::to_string(net.player_speed_pct()) + "%" +
                " | Scale=" + std::to_string(net.player_scale_pct()) + "%" +
                " | Enm=" + std::to_string(net.enemy_damage_pct()) + "/" +
                std::to_string(net.enemy_health_pct()) + "/" +
                std::to_string(net.enemy_speed_pct()) + "%" +
                " | " + (keep_cs ? "Story" : "Skip") +
                " | " + (locked ? "LOCKED" : "Open") +
                " (" + std::to_string(count) + "/16)");
        }
        return true;
    }

    if (cmd == "/players" || cmd == "/who") {
        if (adapter) {
            const auto& players = net.session().network_players();
            std::string summary = "[multiplayer] Players:";
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (!mode_player(net, i)) continue;
                const auto& p = players[i];
                const auto& cdef = CharacterRegistry::find_by_id(p.character);
                auto rv = net.session().player_sync_table(i).get("ready");
                const bool rdy = rv && std::holds_alternative<bool>(*rv) && std::get<bool>(*rv);
                summary += " #" + std::to_string(i + 1) + " " + p.display_name +
                           "[" + cdef.short_name + "@" + (p.level_code.empty() ? "MENU" : p.level_code);
                if (p.ping_ms > 0) summary += "," + std::to_string(p.ping_ms) + "ms";
                if (p.is_server_host) summary += ",HOST";
                if (rdy) summary += ",RDY";
                summary += "]";
            }
            adapter->show_hud_message(summary);
        }
        return true;
    }

    if (cmd == "/tp" || cmd == "/teleport") {
        std::string target;
        if (adapter) {
            if (iss >> target) {
                net.teleport_to_player(target, *adapter);
            } else {
                net.teleport_to_teammate(*adapter);
            }
        }
        return true;
    }

    if (cmd == "/bring") {
        std::string target;
        if (adapter) {
            if (iss >> target) {
                net.bring_player_to_host(target, *adapter);
            } else {
                adapter->show_hud_message("[multiplayer] Usage: /bring <player>");
            }
        }
        return true;
    }

    if (cmd == "/kick" || cmd == "/ban") {
        std::string target;
        if (adapter) {
            if (iss >> target) {
                std::string reason;
                std::getline(iss, reason);
                while (!reason.empty() && std::isspace(static_cast<unsigned char>(reason.front()))) {
                    reason.erase(reason.begin());
                }
                net.kick_player(target, reason, *adapter, cmd == "/ban");
            } else {
                adapter->show_hud_message("[multiplayer] Usage: " + cmd + " <player> [reason]");
            }
        }
        return true;
    }

    if (cmd == "/unban") {
        net.clear_bans(adapter);
        return true;
    }

    if (cmd == "/lock") {
        std::string flag;
        bool next = !net.lobby_locked();
        if (iss >> flag) {
            const std::string low = to_lower_ascii(flag);
            next = (low == "on" || low == "1" || low == "true" || low == "yes" || low == "lock");
        }
        net.set_lobby_locked(next, adapter);
        return true;
    }

    if (cmd == "/team") {
        std::string side;
        iss >> side;
        side = to_lower_ascii(side);
        const std::uint8_t me = net.local_global_index();
        if (side == "red" || side == "blue" || side == "auto") {
            pick_team(net, side == "red" ? 1 : side == "blue" ? 2 : 0);
            if (adapter) {
                adapter->show_hud_message(side == "auto" ? "[multiplayer] The host's game picks your team."
                                                         : "[multiplayer] You'll be " + side + " from the next round, if the teams stay even.");
            }
        } else if (adapter) {
            adapter->show_hud_message(teams_on(net) && team_of(net, me) != 0
                ? std::string("[multiplayer] You're on the ") + team_name(team_of(net, me)) + " team. Change with /team red, blue or auto."
                : std::string("[multiplayer] This round has no teams. The host can turn them on for King of the Mind, "
                              "Psychic Crown and Battle Royale. Pick a side with /team red, blue or auto."));
        }
        return true;
    }

    if (cmd == "/ready") {
        if (adapter) {
            net.toggle_local_ready(*adapter);
        }
        return true;
    }

    if (cmd == "/readycheck" || cmd == "/rc") {
        if (net.role() != NetworkRole::Host) {
            if (adapter) adapter->show_hud_message("[multiplayer] Only the Host can start a Lobby Ready-Check.");
            return true;
        }
        std::string arg;
        iss >> arg;
        const std::string low = to_lower_ascii(arg);
        if (low == "cancel" || low == "stop" || low == "off") {
            if (!cancel_ready_check(net, adapter) && adapter) {
                adapter->show_hud_message("[multiplayer] No Lobby Ready-Check is currently active.");
            }
            return true;
        }
        float duration = 20.0f;
        if (!low.empty() && std::all_of(low.begin(), low.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
            duration = std::clamp(static_cast<float>(std::atoi(low.c_str())), 5.0f, 60.0f);
        }
        start_ready_check(net, adapter, duration);
        return true;
    }

    if (cmd == "/merits" || cmd == "/badges" || cmd == "/achievements") {
        const std::uint8_t me = net.local_global_index();
        const std::int64_t mask = read_player_int(net, me, "meritMask");
        const std::int64_t cnt = count_player_merits(net, me);
        auto tv = net.session().player_sync_table(me).get("meritTitle");
        const std::string cur_title = (tv && std::holds_alternative<std::string>(*tv)) ? std::get<std::string>(*tv) : "";
        std::string unlocked;
        std::string locked;
        for (const auto& m : merit_catalog()) {
            const bool has = (mask & (static_cast<std::int64_t>(1) << static_cast<int>(m.id))) != 0;
            if (has) {
                if (!unlocked.empty()) unlocked += ", ";
                unlocked += m.title;
            } else {
                if (!locked.empty()) locked += ", ";
                locked += m.title;
            }
        }
        if (adapter) {
            adapter->show_hud_message("[multiplayer] Psychic Merits (" + std::to_string(cnt) + "/" +
                                      std::to_string(kMeritCount) + ") | Title: " +
                                      (cur_title.empty() ? "None" : ("[" + cur_title + "]")) +
                                      " (/title <name|next|clear>)");
            adapter->show_hud_message("[multiplayer] Unlocked: " + (unlocked.empty() ? "None yet - play modes & use emotes!" : unlocked));
            if (!locked.empty()) {
                adapter->show_hud_message("[multiplayer] Locked: " + locked);
            }
        }
        return true;
    }

    if (cmd == "/title" || cmd == "/badge") {
        const std::uint8_t me = net.local_global_index();
        std::string arg;
        std::getline(iss, arg);
        while (!arg.empty() && std::isspace(static_cast<unsigned char>(arg.front()))) arg.erase(arg.begin());
        while (!arg.empty() && std::isspace(static_cast<unsigned char>(arg.back()))) arg.pop_back();
        const std::string low = to_lower_ascii(arg);
        auto& pst = net.session().player_sync_table(me);

        if (low == "clear" || low == "none" || low == "off") {
            pst.set("meritTitle", std::string(""));
            if (adapter) adapter->show_hud_message("[multiplayer] Cleared your Psychic Merit title.");
            return true;
        }
        const std::int64_t mask = read_player_int(net, me, "meritMask");
        std::vector<const PsychicMeritDef*> earned;
        for (const auto& m : merit_catalog()) {
            if ((mask & (static_cast<std::int64_t>(1) << static_cast<int>(m.id))) != 0) {
                earned.push_back(&m);
            }
        }
        if (earned.empty()) {
            if (adapter) adapter->show_hud_message("[multiplayer] No Psychic Merits unlocked yet! Type /merits to see goals.");
            return true;
        }
        if (low.empty() || low == "next" || low == "cycle") {
            auto tv = pst.get("meritTitle");
            const std::string cur = (tv && std::holds_alternative<std::string>(*tv)) ? std::get<std::string>(*tv) : "";
            std::size_t next_idx = 0;
            for (std::size_t k = 0; k < earned.size(); ++k) {
                if (cur == earned[k]->title) {
                    next_idx = (k + 1) % earned.size();
                    break;
                }
            }
            pst.set("meritTitle", std::string(earned[next_idx]->title));
            if (adapter) {
                adapter->play_sound_cue("MenuPopup");
                adapter->show_hud_message(std::string("[multiplayer] Equipped title: [") + earned[next_idx]->title + "]");
            }
            return true;
        }
        const PsychicMeritDef* match = find_merit_by_slug(low);
        if (!match) {
            if (adapter) adapter->show_hud_message("[multiplayer] Unknown merit '" + arg + "'. Type /merits to list titles.");
            return true;
        }
        if (!has_player_merit(net, me, match->id)) {
            if (adapter) adapter->show_hud_message(std::string("[multiplayer] Merit [") + match->title + "] is still locked: " + match->description);
            return true;
        }
        pst.set("meritTitle", std::string(match->title));
        if (adapter) {
            adapter->play_sound_cue("MenuPopup");
            adapter->show_hud_message(std::string("[multiplayer] Equipped title: [") + match->title + "]");
        }
        return true;
    }

    if (cmd == "/w" || cmd == "/whisper" || cmd == "/msg") {
        std::string target;
        if (adapter) {
            if (iss >> target) {
                std::string msg;
                std::getline(iss, msg);
                while (!msg.empty() && std::isspace(static_cast<unsigned char>(msg.front()))) {
                    msg.erase(msg.begin());
                }
                net.send_whisper(target, msg, *adapter);
            } else {
                adapter->show_hud_message("[multiplayer] Usage: /w <player> <message>");
            }
        }
        return true;
    }

    if (cmd == "/help" || cmd == "/?" || cmd == "/commands") {
        if (adapter) {
            adapter->show_hud_message("[multiplayer] Player: /players | /w <p> <msg> | /char | /emote | /tp | /goto | /worlds | /unstuck | /cp | /ready | /vote | /duel | /scores | /lastround | /rules | /invite | /leave");
            if (net.role() == NetworkRole::Host) {
                adapter->show_hud_message("[multiplayer] Host: /mode | /modeset | /firstto | /warp | /bring | /br | /stopround | /peaceful | /difficulty | /gravity | /speed | /scale | /onehit | /chaos | /playlist | /readycheck | /kick | /ban | /lock");
            }
        }
        return true;
    }

    return false;
}

bool GameModeManager::round_in_progress(const CoopNetworkManager& net) const {
    const RoundState rs = round_state(net);
    return rs == RoundState::Hiding || rs == RoundState::Active;
}

RoundState GameModeManager::round_state(const CoopNetworkManager& net) const {
    auto val = net.session().global_sync_table().get("roundState");
    if (val.has_value() && std::holds_alternative<std::int64_t>(*val)) {
        return static_cast<RoundState>(std::get<std::int64_t>(*val));
    }
    return RoundState::Waiting;
}

std::optional<GameMode> GameModeManager::mode_from_name(const std::string& m) {
    if (m == "coop") return GameMode::Coop;
    if (m == "hide_and_seek" || m == "hideseek") return GameMode::HideAndSeek;
    if (m == "figment_hunt" || m == "hunt") return GameMode::FigmentHunt;
    if (m == "king_of_the_mind" || m == "koth") return GameMode::KingOfTheMind;
    if (m == "mental_race" || m == "race") return GameMode::MentalRace;
    if (m == "boss_rush" || m == "bossrush" || m == "boss") return GameMode::BossRush;
    if (m == "keep_away" || m == "keepaway" || m == "crown" || m == "psychic_crown") return GameMode::PsychicCrown;
    if (m == "floor_is_lava" || m == "floorislava" || m == "lava") return GameMode::FloorIsLava;
    if (m == "freeze_tag" || m == "freezetag" || m == "freeze") return GameMode::FreezeTag;
    if (m == "hot_potato" || m == "hotpotato" || m == "potato" || m == "bomb") return GameMode::HotPotato;
    if (m == "battle_royale" || m == "battleroyale" || m == "br" || m == "royale") return GameMode::BattleRoyale;
    if (m == "capture_brain" || m == "capturethebrain" || m == "brain" || m == "ctb") return GameMode::CaptureBrain;
    if (m == "scavenger_hunt" || m == "scavengerhunt" || m == "scavenger") return GameMode::ScavengerHunt;
    if (m == "freeroam" || m == "free_roam" || m == "hangout" || m == "chill") return GameMode::FreeRoam;
    return std::nullopt;
}

GameMode GameModeManager::current_mode(const CoopNetworkManager& net) const {
    auto val = net.session().global_sync_table().get("gamemode");
    if (val.has_value() && std::holds_alternative<std::string>(*val)) {
        const std::string& name = std::get<std::string>(*val);
        if (name.rfind("mod_", 0) == 0) return GameMode::Custom;
        return mode_from_name(name).value_or(GameMode::Coop);
    }
    return mode_;
}

void GameModeManager::tick(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) return;
    if (takeovers_seen_ != net.takeovers()) {
        takeovers_seen_ = net.takeovers();
        if (net.took_over()) take_over(net, adapter);
    }
    mode_ = current_mode(net);
    share_rules(net, dt_seconds);
    restart_after_takeover(net, dt_seconds, adapter);

    // If Host warped to a new arena for King of the Mind or Mental Race, re-anchor beacons once Host arrives!
    // These modes wait until then, for at most 30 seconds.
    bool arrived = !pending_arena_reanchor_level_.empty() &&
        anchor_level(net) == pending_arena_reanchor_level_ && net.has_player_state(net.anchor_slot());
    if (arrived && adapter && arena_settle_sec_ < 3.0f && map_spots(adapter, pending_arena_reanchor_level_).size() < 2) {
        arena_settle_sec_ += dt_seconds;   // the map's objects can take a moment to appear
        arrived = false;
    }
    if (!pending_arena_reanchor_level_.empty() && !arrived) {
        arena_wait_sec_ += dt_seconds;
        if (arena_wait_sec_ >= 30.0f) pending_arena_reanchor_level_.clear();
    }
    if (arrived) {
        const Vec3 anchor = net.latest_player_state(net.anchor_slot()).position;
        auto& g = net.session().global_sync_table();
        if (pending_arena_reanchor_mode_ == GameMode::KingOfTheMind && mode_ == GameMode::KingOfTheMind) {
            rebuild_koth_zones(net, adapter, pending_arena_reanchor_level_);
            publish_koth_zone(net, 0);
        } else if (pending_arena_reanchor_mode_ == GameMode::PsychicCrown && mode_ == GameMode::PsychicCrown) {
            rebuild_koth_zones(net, adapter, pending_arena_reanchor_level_);
            crown_pos_ = (koth_zones_.size() >= 2) ? koth_zones_[1] : (koth_zones_.empty() ? anchor : koth_zones_[0]);
            g.set("crownX", static_cast<double>(crown_pos_.x));
            g.set("crownY", static_cast<double>(crown_pos_.y));
            g.set("crownZ", static_cast<double>(crown_pos_.z));
        } else if (pending_arena_reanchor_mode_ == GameMode::FloorIsLava && mode_ == GameMode::FloorIsLava) {
            lava_base_y_ = anchor.y;
            lava_y_ = lava_base_y_ + 55.0f;
            g.set("lavaY", static_cast<double>(lava_y_));
            begin_lava_start(net, adapter);
        } else if (pending_arena_reanchor_mode_ == GameMode::MentalRace && mode_ == GameMode::MentalRace) {
            build_race_course(net, adapter);
        } else if (pending_arena_reanchor_mode_ == GameMode::BattleRoyale && mode_ == GameMode::BattleRoyale) {
            rebuild_koth_zones(net, adapter, pending_arena_reanchor_level_);
            br_zone_center_ = !koth_zones_.empty()
                ? koth_zones_[static_cast<std::size_t>(round_number_) % koth_zones_.size()]
                : anchor;
            g.set("brZoneX", static_cast<double>(br_zone_center_.x));
            g.set("brZoneY", static_cast<double>(br_zone_center_.y));
            g.set("brZoneZ", static_cast<double>(br_zone_center_.z));
        } else if (pending_arena_reanchor_mode_ == GameMode::CaptureBrain && mode_ == GameMode::CaptureBrain) {
            place_jars(net, adapter, pending_arena_reanchor_level_);
        }
        pending_arena_reanchor_level_.clear();
    }

    if (custom_modes_changed_) publish_custom_modes(net);
    track_players(net);
    track_knockouts(net);
    const RoundState prev_rs = last_observed_round_state_;
    bool everyone_ready = false;

    // Between rounds, the next one starts as soon as everyone's ready
    if (round_state(net) == RoundState::Ended && timer_sec_ > dt_seconds && !readycheck_active_) {
        int here = 0, ready = 0;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            ++here;
            const auto v = net.session().player_sync_table(i).get("ready");
            if (v && std::holds_alternative<bool>(*v) && std::get<bool>(*v)) ++ready;
        }
        if (here >= 2 && ready == here) {
            timer_sec_ = 0.0f;
            everyone_ready = true;
            net.send_chat("Everyone's ready. Next round!");
        }
    }
    if (!playlist_enabled_ && !chaos_vote_options_.empty() && round_state(net) == RoundState::Ended && timer_sec_ <= dt_seconds) {
        close_chaos_vote(net, adapter);   // the playlist does it once it knows the next mode
    }

    // Party Playlist Auto-Rotation (#65): when a competitive round finishes its podium countdown,
    // automatically rotate to the next party mode (and roll Chaos if playlist_chaos_ is active).
    if (playlist_enabled_ && mode_ != GameMode::Coop && round_state(net) == RoundState::Ended) {
        auto& g = net.session().global_sync_table();
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            const auto& players = net.session().network_players();
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            advance_playlist_mode(net, adapter, connected_count >= 2);
        }
        tick_ready_check(net, dt_seconds, adapter);
        tick_lobby_vote(net, dt_seconds, adapter);
        tick_psychic_duel(net, dt_seconds, adapter);
        handle_round_changes(net, prev_rs);
        return;
    }

    if (round_state(net) == RoundState::Ended && !everyone_ready && timer_sec_ <= dt_seconds && mode_ != GameMode::BossRush &&
        break_seconds(net) == 0) {
        stop_round(net, adapter);   // the winner has celebrated, and the host starts the next one
    }

    tick_teams(net);
    enforce_round_roster(net);
    keep_players_on_map(net, dt_seconds, adapter);
    drop_players_who_left_arena(net, dt_seconds);
    replace_missing_seeker(net, dt_seconds);

    if (mode_ == GameMode::Coop || mode_ == GameMode::FreeRoam) {
        tick_coop(net);
    } else if (mode_ == GameMode::HideAndSeek) {
        tick_hide_and_seek(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::FigmentHunt) {
        tick_figment_hunt(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::KingOfTheMind) {
        tick_king_of_the_mind(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::MentalRace) {
        tick_mental_race(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::BossRush) {
        tick_boss_rush(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::PsychicCrown) {
        tick_psychic_crown(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::FloorIsLava) {
        tick_floor_is_lava(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::FreezeTag) {
        tick_freeze_tag(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::HotPotato) {
        tick_hot_potato(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::BattleRoyale) {
        tick_battle_royale(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::CaptureBrain) {
        tick_capture_brain(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::ScavengerHunt) {
        tick_scavenger_hunt(net, dt_seconds, adapter);
    } else if (mode_ == GameMode::Custom) {
        tick_custom_mode(net, dt_seconds, adapter);
    }
    tick_ready_check(net, dt_seconds, adapter);
    tick_lobby_vote(net, dt_seconds, adapter);
    tick_psychic_duel(net, dt_seconds, adapter);

    handle_round_changes(net, prev_rs);
    track_round(net, dt_seconds);
    const RoundState cur_rs = round_state(net);

    // Ready-check coordination while waiting for next round
    if (cur_rs == RoundState::Waiting) {
        int connected_count = 0;
        int ready_count = 0;
        const auto& players = net.session().network_players();
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            ++connected_count;
            auto rv = net.session().player_sync_table(i).get("ready");
            if (rv && std::holds_alternative<bool>(*rv) && std::get<bool>(*rv)) {
                ++ready_count;
            }
        }
        if (connected_count >= 2 && ready_count == connected_count) {
            if (!all_ready_announced_) {
                all_ready_announced_ = true;
                const bool rounds = mode_ != GameMode::Coop && mode_ != GameMode::FreeRoam;
                net.send_chat(rounds ? "All players are READY! Starting the round." : "All players are READY!");
                if (rounds && start_active_mode_round(net, adapter) && !has_shared_start(mode_)) {
                    net.start_countdown(3, adapter);
                }
            }
        } else {
            all_ready_announced_ = false;
        }
    }
    if (ff_override_active_ && !round_in_progress(net)) restore_friendly_fire(net, adapter);
    tick_auto_start(net, dt_seconds, adapter);
}

// Rounds wait for the host unless the host picked a number of players. A server that isn't a player has
// nobody to press start, and a playlist runs by itself.
void GameModeManager::tick_auto_start(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    int need = rules_.auto_start_players;
    if (need == 0 && (net.dedicated_server() || playlist_enabled_)) need = 2;
    const auto playable = [](const std::string& level) {
        return !level.empty() && level != "STMU" && level != "MENU" && level != "INIT" && level != "BOOT" && level != "MAINMENU";
    };
    const RoundState state = round_state(net);
    if (net.role() != NetworkRole::Host || need == 0 || state != RoundState::Waiting || mode_ == GameMode::Coop ||
        (mode_ == GameMode::FreeRoam && !playlist_leaves_hangout_) || takeover_restart_sec_ > 0.0f || readycheck_active_ || !playable(anchor_level(net))) {
        auto_start_sec_ = -1.0f;
        return;
    }
    int here = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i) && playable(net.session().network_players()[i].level_code)) ++here;
    }
    if (here < need) {
        auto_start_sec_ = -1.0f;
        auto_start_held_ = false;
        return;
    }
    if (auto_start_held_) return;
    if (auto_start_sec_ < 0.0f) {
        auto_start_sec_ = 10.0f;
        net.send_chat(std::to_string(here) + " players are here. The round starts in 10 seconds.");
        return;
    }
    auto_start_sec_ -= dt_seconds;
    if (auto_start_sec_ > 0.0f) return;
    auto_start_sec_ = -1.0f;
    auto_start_held_ = true;   // a mode that couldn't start isn't tried over and over
    if (mode_ == GameMode::FreeRoam) {
        advance_playlist_mode(net, adapter, true);
        return;
    }
    if (start_active_mode_round(net, adapter) && !has_shared_start(mode_)) {
        net.start_countdown(3, adapter);
    }
}

int GameModeManager::break_seconds(const CoopNetworkManager& net) const {
    if (rules_.round_break_sec > 0) return rules_.round_break_sec;
    return net.dedicated_server() || playlist_enabled_ ? 30 : 0;
}

// A player's game reports no health from when they run out of it until they're back
void GameModeManager::track_knockouts(const CoopNetworkManager& net) {
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i) || !net.has_player_state(i)) {
            had_health_[i] = knocked_down_[i] = false;
            continue;
        }
        const bool none = net.latest_player_state(i).health == 0;
        if (!none) had_health_[i] = true;
        knocked_down_[i] = none && had_health_[i];
    }
}

void GameModeManager::remember_wins(const CoopNetworkManager& net) {
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) wins_before_[i] = read_player_int(net, i, "wins");
}

// Rounds start and end in many places, so everything that follows from it happens here.
void GameModeManager::handle_round_changes(CoopNetworkManager& net, RoundState before) {
    const RoundState now = round_state(net);
    last_observed_round_state_ = now;
    const auto running = [](RoundState rs) { return rs == RoundState::Hiding || rs == RoundState::Active; };
    auto& g = net.session().global_sync_table();

    if (running(now) && (!running(before) || round_number_ != observed_round_)) {
        observed_round_ = round_number_;
        round_stats_.fill({});
        assign_teams(net, setting_for_teams(mode_));
        all_ready_announced_ = false;
        g.set("podiumSummary", std::string(""));
        g.set("winnerSlots", std::string(""));
        g.set("roundHighlights", std::string(""));
        g.set("matchChampion", std::string(""));
        if (!chaos_vote_options_.empty()) {   // the round was started by hand before the vote was over
            chaos_vote_options_.clear();
            g.set("chaosVoteOptions", std::string(""));
        }
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            auto& pst = net.session().player_sync_table(i);
            const auto ready = pst.get("ready");
            if (ready && std::holds_alternative<bool>(*ready) && std::get<bool>(*ready)) pst.set("ready", false);
            if (match_over_) pst.set("wins", static_cast<std::int64_t>(0));
        }
        if (match_over_) for (auto& p : left_) p.wins = 0;
        match_over_ = false;
        remember_wins(net);
        return;
    }
    if (running(now)) {
        remember_wins(net);
        return;
    }

    if (now == RoundState::Waiting && !chaos_vote_options_.empty()) {   // the mode changed or the host stopped
        chaos_vote_options_.clear();
        g.set("chaosVoteOptions", std::string(""));
    }

    if (now != RoundState::Ended || before == RoundState::Ended || mode_ == GameMode::Coop) return;
    // The winner celebrates for 7 seconds, then everyone who was out comes back for the rest of the break
    const bool vote = (chaos_vote_ || playlist_chaos_) && mode_ != GameMode::BossRush;
    const int shortest = vote ? 15 : 10;   // long enough to read three choices
    const int rest = mode_ == GameMode::BossRush ? shortest : std::max(shortest, break_seconds(net));
    timer_sec_ = static_cast<float>(rest);
    last_published_timer_ = rest;
    g.set("timer", static_cast<std::int64_t>(rest));
    g.set("ghostsBack", static_cast<std::int64_t>(rest - 7));
    g.set("hostStarts", mode_ != GameMode::BossRush && break_seconds(net) == 0);
    std::string winners = ",";   // each winner's own game makes them celebrate
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i) && read_player_int(net, i, "wins") > wins_before_[i]) winners += std::to_string(i) + ",";
    }
    g.set("winnerSlots", winners);
    const std::string podium = build_podium_summary(net);
    if (podium.empty()) return;
    g.set("podiumSummary", podium);
    net.send_chat(podium);
    const std::string highlights = build_highlights(net);
    g.set("roundHighlights", highlights);
    if (!highlights.empty()) net.send_chat(highlights);
    std::string winner;
    if (const auto v = g.get("winner"); v && std::holds_alternative<std::string>(*v)) winner = std::get<std::string>(*v);
    g.set("lastRound", mode_label(net) + ": " + (winner.empty() ? std::string("no winner") : winner + " won") + ". " + podium +
                       (highlights.empty() ? "" : " | " + highlights));

    if (vote) open_chaos_vote(net);

    if (rules_.match_wins <= 0) return;
    std::string champions;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i) || read_player_int(net, i, "wins") < rules_.match_wins) continue;
        champions += (champions.empty() ? "" : " & ") + net.session().network_players()[i].display_name;
    }
    if (champions.empty()) return;
    match_over_ = true;
    g.set("matchChampion", champions);
    net.send_chat("MATCH OVER! " + champions + " reached " + std::to_string(rules_.match_wins) +
                  " wins. The next round starts a new match.");
}

void GameModeManager::track_round(CoopNetworkManager& net, float dt_seconds) {
    if (!round_in_progress(net)) return;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        auto& st = round_stats_[i];
        if (!mode_player(net, i) || !net.has_player_state(i)) {
            st.seen = false;
            continue;
        }
        const bool has_role = (mode_ == GameMode::PsychicCrown) ? crown_holder_idx_ == i : is_player_seeker(net, i);
        if (has_role) st.role_sec += dt_seconds;
        st.hold_sec = has_role ? st.hold_sec + dt_seconds : 0.0f;
        st.best_hold_sec = std::max(st.best_hold_sec, st.hold_sec);
        const Vec3& pos = net.latest_player_state(i).position;
        const float step = std::hypot(pos.x - st.last.x, pos.z - st.last.z);
        if (st.seen && step < 400.0f) st.moved += step;   // longer is a warp, not running
        st.last = pos;
        st.seen = true;
    }
}

std::string GameModeManager::build_highlights(const CoopNetworkManager& net) const {
    const auto& players = net.session().network_players();
    std::vector<std::string> lines;
    std::uint8_t mvp = 0xFF;
    bool tied = false;
    std::pair<std::int64_t, std::int64_t> best{0, 0};
    // What the synced "tags" count means in this mode
    struct Word { const char* one; const char* many; };
    const Word tags = mode_ == GameMode::HideAndSeek ? Word{"find", "finds"}
                    : mode_ == GameMode::FreezeTag ? Word{"freeze", "freezes"}
                    : mode_ == GameMode::HotPotato ? Word{"pass", "passes"}
                    : mode_ == GameMode::CaptureBrain ? Word{"stop", "stops"}
                    : mode_ == GameMode::FloorIsLava || mode_ == GameMode::BattleRoyale ? Word{"knockout", "knockouts"}
                    : mode_ == GameMode::PsychicCrown ? Word{"steal", "steals"}
                    : Word{"tag", "tags"};
    const auto counted = [](std::int64_t n, const Word& w) { return std::to_string(n) + " " + (n == 1 ? w.one : w.many); };
    // The one player with the highest value of at least `least`, or 0xFF
    const auto top = [&](double least, const std::function<double(std::uint8_t)>& value) {
        std::uint8_t who = 0xFF;
        double most = 0.0;
        bool shared = false;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            const double v = value(i);
            if (v < least) continue;
            if (who == 0xFF || v > most) { who = i; most = v; shared = false; }
            else if (v == most) shared = true;
        }
        return shared ? std::uint8_t{0xFF} : who;
    };
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        const std::pair<std::int64_t, std::int64_t> mine{read_player_int(net, i, "score"), read_player_int(net, i, "tags")};
        if (mine.first > 0 && mine > best) { best = mine; mvp = i; tied = false; }
        else if (mvp != 0xFF && mine == best) tied = true;
    }
    if (tied) mvp = 0xFF;
    if (mode_ == GameMode::BossRush) {
        // Everyone has the same score here. The times are what counts.
        std::string split;
        for (const auto& [boss, sec] : boss_rush_splits_) {
            split += (split.empty() ? "" : ", ") + std::string(boss_rush_stages()[static_cast<std::size_t>(boss)].boss_title) + " " +
                     clock_text(static_cast<std::int64_t>(sec + 0.5f));
            if (split.size() > 34) {
                lines.push_back(split);
                split.clear();
            }
        }
        if (!split.empty()) lines.push_back(split);
        const auto times = best_boss_times(boss_run_key());
        if (!times.empty()) lines.push_back("Best time: " + clock_text(times[0].sec) + " by " + times[0].names);
    } else if (mvp != 0xFF) {
        lines.push_back("MVP: " + players[mvp].display_name + " (" + std::to_string(best.first) + " pts" +
                        (best.second > 0 ? ", " + counted(best.second, tags) : "") + ")");
    }
    const std::uint8_t tagger = top(1.0, [&](std::uint8_t i) { return static_cast<double>(read_player_int(net, i, "tags")); });
    if (tagger != 0xFF && tagger != mvp) {   // the MVP's are in the line above
        lines.push_back(std::string("Most ") + tags.many + ": " + players[tagger].display_name + " (" +
                        std::to_string(read_player_int(net, tagger, "tags")) + ")");
    }
    const std::uint8_t thief = top(1.0, [&](std::uint8_t i) { return static_cast<double>(round_stats_[i].steals); });
    if (thief != 0xFF) {
        lines.push_back("Most steals: " + players[thief].display_name + " (" + std::to_string(round_stats_[thief].steals) + ")");
    }
    const char* role = mode_ == GameMode::PsychicCrown ? "Longest crown hold"
                     : mode_ == GameMode::HotPotato ? "Longest with the bomb" : nullptr;
    const auto held = [&](std::uint8_t i) {
        return mode_ == GameMode::PsychicCrown ? round_stats_[i].best_hold_sec : round_stats_[i].role_sec;
    };
    const std::uint8_t longest = top(1.0, [&](std::uint8_t i) { return static_cast<double>(held(i)); });
    if (role && longest != 0xFF) {
        lines.push_back(std::string(role) + ": " + players[longest].display_name + " (" +
                        std::to_string(static_cast<int>(held(longest))) + "s)");
    }
    // Within two metres. Someone the lava caught didn't escape it.
    const std::uint8_t close = top(-200.0, [&](std::uint8_t i) {
        return round_stats_[i].escape < 0.0f || is_player_caught(net, i) ? -1000.0 : -static_cast<double>(round_stats_[i].escape);
    });
    if (mode_ == GameMode::FloorIsLava && close != 0xFF) {
        char gap[16];
        std::snprintf(gap, sizeof(gap), "%.1f", static_cast<double>(round_stats_[close].escape) / 100.0);
        lines.push_back("Closest escape: " + players[close].display_name + " (" + gap + "m above the lava)");
    }
    const std::uint8_t runner = top(1000.0, [&](std::uint8_t i) { return static_cast<double>(round_stats_[i].moved); });
    if (runner != 0xFF) {
        lines.push_back("Ran the most: " + players[runner].display_name + " (" +
                        std::to_string(static_cast<int>(round_stats_[runner].moved / 100.0f)) + "m)");
    }
    std::string out;
    for (const auto& line : lines) out += (out.empty() ? "" : " | ") + line;
    return out;
}

// Runs before the round's own rules each tick, so someone who reconnects isn't taken for a late
// joiner. Leaving clears a player's synced table, so their last values are kept here.
bool GameModeManager::teams_on(const CoopNetworkManager& net) {
    const auto v = net.session().global_sync_table().get("teams");
    return v && std::holds_alternative<bool>(*v) && std::get<bool>(*v);
}

int GameModeManager::team_of(const CoopNetworkManager& net, std::uint8_t player) {
    if (player >= kMaxPlayers) return 0;
    const std::int64_t team = read_player_int(net, player, "team");
    return team == 1 || team == 2 ? static_cast<int>(team) : 0;
}

bool GameModeManager::same_team(const CoopNetworkManager& net, std::uint8_t a, std::uint8_t b) {
    return teams_on(net) && team_of(net, a) != 0 && team_of(net, a) == team_of(net, b);
}

// The host works it out and shares it, so points from players who dropped out count everywhere.
std::int64_t GameModeManager::team_score(const CoopNetworkManager& net, int team) {
    const auto v = net.session().global_sync_table().get(team == 1 ? "redScore" : "blueScore");
    return v && std::holds_alternative<std::int64_t>(*v) ? std::get<std::int64_t>(*v) : 0;
}

bool GameModeManager::setting_for_teams(GameMode mode) const {
    const SettingId id = mode == GameMode::KingOfTheMind ? KothTeams : mode == GameMode::PsychicCrown ? CrownTeams
                       : mode == GameMode::BattleRoyale ? RoyaleTeams : kSettingCount;
    if (mode == GameMode::CaptureBrain) return true;
    return id != kSettingCount && settings_[id] >= 1.0f;
}

bool GameModeManager::mode_has_teams(const CoopNetworkManager& net) const {
    if (net.role() == NetworkRole::Host) return setting_for_teams(current_mode(net));
    const auto v = net.session().global_sync_table().get("teamsNext");
    return v && std::holds_alternative<bool>(*v) && std::get<bool>(*v);
}

void GameModeManager::pick_team(CoopNetworkManager& net, int team) {
    net.session().player_sync_table(net.local_global_index()).set("teamPick", static_cast<std::int64_t>(team));
}

int GameModeManager::picked_team(const CoopNetworkManager& net, std::uint8_t player) {
    const std::int64_t team = read_player_int(net, player, "teamPick");
    return team == 1 || team == 2 ? static_cast<int>(team) : 0;
}

void GameModeManager::assign_teams(CoopNetworkManager& net, bool on) {
    auto& g = net.session().global_sync_table();
    team_left_score_.fill(0);
    g.set("teams", on);
    g.set("redScore", std::int64_t{0});
    g.set("blueScore", std::int64_t{0});
    std::vector<std::uint8_t> order;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) order.push_back(i);
        else if (!on || net.session().player_sync_table(i).get("team")) net.session().player_sync_table(i).set("team", std::int64_t{0});
    }
    if (!on) {
        for (const std::uint8_t p : order) net.session().player_sync_table(p).set("team", std::int64_t{0});
        return;
    }
    // Picks first, in a random order so the same player doesn't always lose out. Everyone else fills
    // the smaller side, and nobody can make a side more than one player bigger.
    std::shuffle(order.begin(), order.end(), round_rng_);
    std::stable_partition(order.begin(), order.end(), [&](std::uint8_t p) { return picked_team(net, p) != 0; });
    const std::size_t most = (order.size() + 1) / 2;
    std::array<std::size_t, 3> size{};
    std::array<std::string, 3> names;
    for (const std::uint8_t p : order) {
        int team = picked_team(net, p);
        if (team == 0) team = size[1] == size[2] ? 1 + static_cast<int>(round_rng_() % 2) : size[1] < size[2] ? 1 : 2;
        if (size[team] >= most) team = 3 - team;
        ++size[team];
        names[team] += (names[team].empty() ? "" : ", ") + net.session().network_players()[p].display_name;
        net.session().player_sync_table(p).set("team", static_cast<std::int64_t>(team));
    }
    net.send_chat("RED: " + names[1] + "  vs  BLUE: " + (names[2].empty() ? "nobody yet" : names[2]));
}

void GameModeManager::publish_team_scores(CoopNetworkManager& net) const {
    std::array<std::int64_t, 3> score = team_left_score_;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) score[team_of(net, i)] += read_player_int(net, i, "score");
    }
    net.session().global_sync_table().set("redScore", score[1]);
    net.session().global_sync_table().set("blueScore", score[2]);
}

void GameModeManager::tick_teams(CoopNetworkManager& net) {
    auto& g = net.session().global_sync_table();
    g.set("teamsNext", setting_for_teams(mode_));
    if (!teams_on(net)) return;
    if (!setting_for_teams(mode_)) {   // the mode changed
        assign_teams(net, false);
        return;
    }
    if (round_state(net) != RoundState::Active) return;
    std::array<int, 3> size{};
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) ++size[team_of(net, i)];
    }
    if (size[0] > 0) {   // someone who joined during the round
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i) || team_of(net, i) != 0) continue;
            const int team = size[1] <= size[2] ? 1 : 2;
            ++size[team];
            net.session().player_sync_table(i).set("team", static_cast<std::int64_t>(team));
            net.send_chat(net.session().network_players()[i].display_name + " is on the " + team_name(team) + " team.");
        }
    }
    publish_team_scores(net);
    const auto goal = g.get("scoreGoal");
    if (!(mode_ == GameMode::CaptureBrain && brain_overtime_) && goal && std::holds_alternative<std::int64_t>(*goal) && std::get<std::int64_t>(*goal) > 0 &&
        std::max(team_score(net, 1), team_score(net, 2)) >= std::get<std::int64_t>(*goal)) {
        timer_sec_ = 0.0f;   // the mode ends the round the way it does when time runs out
    }
}

void GameModeManager::share_rules(CoopNetworkManager& net, float dt_seconds) {
    share_rules_accum_ += dt_seconds;
    if (share_rules_accum_ < 1.0f) return;
    share_rules_accum_ = 0.0f;
    // What the host chose, not what a mutator, round or duel changed for now
    ChaosRestorePoint base = chaos_restore_valid_ ? chaos_restore_
        : ChaosRestorePoint{net.gravity_pct(), net.player_speed_pct(), net.player_scale_pct(),
                            net.player_collision(), net.friendly_fire(), net.one_hit_ko()};
    if (!chaos_restore_valid_ && ff_override_active_) base.friendly_fire = saved_ff_;
    if (!chaos_restore_valid_ && duel_state_ == 2) base.friendly_fire = duel_saved_ff_;
    std::ostringstream out;
    out << rules_.hide_time_sec << ' ' << rules_.round_time_sec << ' ' << rules_.caught_join_seekers << ' '
        << rules_.initial_seekers << ' ' << rules_.seeker_start_map << ' '
        << rules_.score_goal << ' ' << rules_.match_wins << ' ' << base.gravity_pct << ' ' << base.speed_pct << ' '
        << base.scale_pct << ' ' << base.collision << ' ' << base.friendly_fire << ' ' << base.one_hit_ko;
    for (const float value : settings_) out << ' ' << value;
    out << ' ' << rules_.auto_start_players << ' ' << rules_.round_break_sec;
    net.session().global_sync_table().set("hostRules", out.str());
}

bool GameModeManager::read_host_rules(const CoopNetworkManager& net, HostRules& out, ChaosRestorePoint& base) {
    const auto v = net.session().global_sync_table().get("hostRules");
    if (!v || !std::holds_alternative<std::string>(*v)) return false;
    std::istringstream in(std::get<std::string>(*v));
    GameModeRules& r = out.rules;
    if (!(in >> r.hide_time_sec >> r.round_time_sec >> r.caught_join_seekers >> r.initial_seekers >> r.seeker_start_map >>
          r.score_goal >> r.match_wins >> base.gravity_pct >> base.speed_pct >> base.scale_pct >>
          base.collision >> base.friendly_fire >> base.one_hit_ko)) return false;
    if (!WorldRegistry::resolve_level_code(r.seeker_start_map)) r.seeker_start_map = "CAMA";
    for (std::size_t i = 0; i < out.settings.size(); ++i) {
        float value = 0.0f;
        if (!(in >> value)) break;
        out.settings[i] = std::clamp(value, mode_settings()[i].min, mode_settings()[i].max);
    }
    int auto_start = 0, round_break = 0;
    if (in >> auto_start >> round_break) {
        r.auto_start_players = auto_start;
        r.round_break_sec = round_break;
    }
    return true;
}

GameModeManager::HostRules GameModeManager::host_rules(const CoopNetworkManager& net) const {
    if (net.role() == NetworkRole::Host) return {rules_, settings_};
    HostRules out;
    ChaosRestorePoint base{};
    return read_host_rules(net, out, base) ? out : HostRules{};
}

void GameModeManager::take_over(CoopNetworkManager& net, EngineAdapter* adapter) {
    auto& g = net.session().global_sync_table();
    const bool playing = round_state(net) != RoundState::Waiting;
    const auto text = [&](const char* key) {
        const auto v = g.get(key);
        return v && std::holds_alternative<std::string>(*v) ? std::get<std::string>(*v) : std::string();
    };
    const std::string id = text("gamemode");

    reset_session();
    HostRules host{rules_, settings_};
    ChaosRestorePoint base{};
    if (read_host_rules(net, host, base)) {
        configure_rules(host.rules);
        for (int i = 0; i < kSettingCount; ++i) {
            set_setting(net, static_cast<SettingId>(i), host.settings[static_cast<std::size_t>(i)]);
        }
        if (net.gravity_pct() != base.gravity_pct || net.player_speed_pct() != base.speed_pct) {
            net.set_physics_modifiers(base.gravity_pct, base.speed_pct, adapter);
        }
        if (net.player_scale_pct() != base.scale_pct) net.set_player_scale_pct(base.scale_pct, adapter);
        if (net.player_collision() != base.collision) net.set_player_collision(base.collision, adapter);
        if (net.friendly_fire() != base.friendly_fire) net.set_friendly_fire(base.friendly_fire, adapter);
        if (net.one_hit_ko() != base.one_hit_ko) net.set_one_hit_ko(base.one_hit_ko, adapter);
    }
    for (const char* key : {"chaosMutator", "chaosVoteOptions", "roundHighlights", "playlistMode"}) g.set(key, std::string());
    g.set("chaosVote", false);

    mode_ = mode_from_name(id).value_or(GameMode::FreeRoam);   // so set_mode doesn't change the rules for a new mode
    if (!set_mode_by_id(net, id, adapter)) {   // the new host doesn't have that mod
        const std::string lost = text("modeName");
        set_mode(net, GameMode::FreeRoam, adapter);
        net.send_chat("The new host doesn't have the mod for " + (lost.empty() ? std::string("this mode") : lost) +
                      ", so this is now a Free-Roam Hangout.");
    }
    custom_modes_changed_ = true;

    left_.clear();
    for (const auto& p : net.former_players()) {
        const auto wins = p.values.get("wins");
        Remembered r;
        r.name = p.name;
        if (wins && std::holds_alternative<std::int64_t>(*wins)) r.wins = std::get<std::int64_t>(*wins);
        left_.push_back(r);
    }
    takeover_expected_ = std::max<int>(1, static_cast<int>(net.former_players().size()) - 1);   // the last host left
    takeover_restart_sec_ = playing && mode_ != GameMode::Coop && mode_ != GameMode::FreeRoam ? 20.0f : 0.0f;
    if (takeover_restart_sec_ > 0.0f) {
        net.send_chat(net.session().network_players()[0].display_name + " is hosting now. The round starts again when everyone's back.");
    }
}

void GameModeManager::restart_after_takeover(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    if (takeover_restart_sec_ <= 0.0f) return;
    if (round_state(net) != RoundState::Waiting) {   // the new host started one by hand
        takeover_restart_sec_ = 0.0f;
        return;
    }
    int here = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) here += mode_player(net, i) ? 1 : 0;
    // The last few seconds are for everyone's maps to be known.
    if (here >= takeover_expected_) takeover_restart_sec_ = std::min(takeover_restart_sec_, 3.0f);
    takeover_restart_sec_ -= dt_seconds;
    if (takeover_restart_sec_ > 0.0f) return;
    takeover_restart_sec_ = 0.0f;
    if (here >= 2 || mode_ == GameMode::BossRush) start_active_mode_round(net, adapter);
}

void GameModeManager::track_players(CoopNetworkManager& net) {
    const auto& players = net.session().network_players();
    const auto connected_name = [&](std::uint8_t i) { return mode_player(net, i) ? players[i].display_name : std::string(); };
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (present_[i].name.empty() || present_[i].name == connected_name(i)) continue;
        left_.push_back(present_[i]);
        if (present_[i].in_round) team_left_score_[present_[i].team] += present_[i].score;
        if (left_.size() > 32) left_.erase(left_.begin());
        present_[i] = {};
    }
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const std::string name = connected_name(i);
        if (name.empty()) continue;
        auto& pst = net.session().player_sync_table(i);
        if (present_[i].name.empty()) {
            const auto it = std::find_if(left_.rbegin(), left_.rend(), [&](const Remembered& r) { return r.name == name; });
            if (it != left_.rend()) {
                const Remembered back = *it;
                left_.erase(std::remove_if(left_.begin(), left_.end(), [&](const Remembered& r) { return r.name == name; }), left_.end());
                if (back.wins > 0) pst.set("wins", back.wins);
                if (back.in_round && back.mode == mode_ && back.round == round_number_ && round_in_progress(net)) {
                    pst.set("score", back.score);
                    pst.set("tags", back.tags);
                    if (back.team != 0) {
                        pst.set("team", static_cast<std::int64_t>(back.team));
                        team_left_score_[back.team] -= back.score;
                    }
                    pst.set("isCaught", back.out);
                    // Dropping out doesn't undo being found.
                    if (back.seeker && mode_ == GameMode::HideAndSeek) pst.set("isSeeker", true);
                    if (round_roster_mask_) round_roster_mask_ |= 1u << i;
                    round_roster_names_[i] = name;
                    net.send_chat(name + " is back in the round.");
                }
            }
        }
        present_[i] = Remembered{name, read_player_int(net, i, "score"), read_player_int(net, i, "wins"),
                                 read_player_int(net, i, "tags"), round_number_, mode_, round_in_progress(net),
                                 is_player_caught(net, i), is_player_seeker(net, i), teams_on(net) ? team_of(net, i) : 0};
    }
}

bool GameModeManager::set_mode_by_id(CoopNetworkManager& net, const std::string& id, EngineAdapter* adapter) {
    if (id.rfind("mod_", 0) == 0) {
        if (std::none_of(custom_modes_.begin(), custom_modes_.end(), [&](const CustomMode& m) { return m.id == id; })) return false;
        custom_id_ = id;
        set_mode(net, GameMode::Custom, adapter);
        return true;
    }
    const auto mode = mode_from_name(id);
    if (!mode) return false;
    set_mode(net, *mode, adapter);
    return true;
}

std::vector<GameModeInfo> GameModeManager::custom_mode_infos() const {
    std::vector<GameModeInfo> out;
    for (const auto& m : custom_modes_) out.push_back({m.id, m.name, m.blurb.empty() ? "Added by a mod." : m.blurb});
    return out;
}

bool GameModeManager::add_custom_mode(CustomMode mode) {
    const auto plain = [](const std::string& s) { return s.find_first_of(":;") == std::string::npos; };
    const std::string bare = mode.id.rfind("mod_", 0) == 0 ? mode.id.substr(4) : std::string();
    if (bare.empty() || bare.size() > 24 || mode.name.empty() || mode.name.size() > 32 || !plain(mode.name) || !mode.run ||
        custom_modes_.size() >= kMaxCustomModes || mode_from_name(bare) ||
        bare.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos) return false;
    for (const auto& m : custom_modes_) if (m.id == mode.id) return false;
    mode.round_sec = (std::isfinite(mode.round_sec) && mode.round_sec > 0.0f) ? std::clamp(mode.round_sec, 10.0f, 1800.0f) : 0.0f;
    mode.min_players = std::clamp(mode.min_players, 1, 16);
    mode.score_goal = std::clamp<std::int64_t>(mode.score_goal, 0, 1000000);
    custom_modes_.push_back(std::move(mode));
    custom_modes_changed_ = true;
    return true;
}

void GameModeManager::remove_custom_modes(const std::string& mod_id) {
    custom_modes_.erase(std::remove_if(custom_modes_.begin(), custom_modes_.end(),
                                       [&](const CustomMode& m) { return mod_id.empty() || m.mod_id == mod_id; }),
                        custom_modes_.end());
    // Even if the mod is loaded again at once, its round can't carry on.
    if (!custom_id_.empty() && !active_custom_mode()) custom_id_ = "removed";
    custom_modes_changed_ = true;
}

void GameModeManager::publish_custom_modes(CoopNetworkManager& net) {
    custom_modes_changed_ = false;
    std::string list;
    for (const auto& m : custom_modes_) list += (list.empty() ? "" : ";") + m.id + ":" + m.name;
    net.session().global_sync_table().set("customModes", list);
}

const CustomMode* GameModeManager::active_custom_mode() const {
    for (const auto& m : custom_modes_) if (m.id == custom_id_) return &m;
    return nullptr;
}

bool GameModeManager::custom_round_running(const CoopNetworkManager& net) const {
    return net.role() == NetworkRole::Host && current_mode(net) == GameMode::Custom && round_state(net) == RoundState::Active;
}

void GameModeManager::request_custom_end(int winner_slot, const std::string& winner_text) {
    if (custom_end_pending_) return;   // the first call in a tick decides
    custom_end_pending_ = true;
    custom_winner_slot_ = winner_slot;
    custom_winner_text_ = winner_text;
}

void GameModeManager::custom_mode_failed(CoopNetworkManager& net, EngineAdapter* adapter) {
    net.send_chat("The mod running this game mode hit an error, so the round was stopped.");
    stop_round(net, adapter);
}

bool GameModeManager::start_custom_mode(CoopNetworkManager& net, EngineAdapter* adapter, const std::string& arena_level) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return false;
    const CustomMode* mode = active_custom_mode();
    if (!mode) return false;
    int count = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) if (mode_player(net, i)) ++count;
    if (count < mode->min_players) {
        if (adapter) adapter->show_hud_message("[multiplayer] " + mode->name + " needs " + std::to_string(mode->min_players) + " players.");
        return false;
    }
    mode_ = GameMode::Custom;
    pending_arena_reanchor_level_.clear();
    custom_end_pending_ = false;
    custom_end_failed_ = false;
    timer_sec_ = mode->round_sec;
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
    ++round_number_;
    const std::string arena = arena_level.empty() ? play_level(net) : arena_level;
    auto& g = net.session().global_sync_table();
    g.set("arenaLevel", arena);
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_timer_);
    g.set("winner", std::string(""));
    g.set("modeText", std::string(""));
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("tags", static_cast<std::int64_t>(0));
        pst.set("modeText", std::string(""));
    }
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    gather_in_arena(net, adapter, arena, false);
    net.send_chat(mode->name + " Round #" + std::to_string(round_number_) + "! " + mode->blurb);
    if (!mode->run(CustomMode::Event::Start, net, adapter, 0.0f)) {
        custom_mode_failed(net, adapter);
        return false;
    }
    return true;
}

void GameModeManager::tick_custom_mode(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const CustomMode* mode = active_custom_mode();
    if (!mode) {
        net.send_chat("The mod with this game mode was removed. Switching to Free-Roam.");
        set_mode(net, GameMode::FreeRoam, adapter);
        return;
    }
    const RoundState state = round_state(net);
    if (state != RoundState::Active && state != RoundState::Ended) return;
    auto& g = net.session().global_sync_table();
    int count = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) if (mode_player(net, i)) ++count;

    const bool timed = state == RoundState::Ended || mode->round_sec > 0.0f;
    if (timed) {
        timer_sec_ = std::max(0.0f, timer_sec_ - dt_seconds);
        const auto left = static_cast<std::int64_t>(std::ceil(timer_sec_));
        if (left != last_published_timer_) {
            last_published_timer_ = left;
            g.set("timer", left);
        }
    }
    if (state == RoundState::Ended) {
        if (timer_sec_ <= 0.0f && (custom_end_failed_ || count < mode->min_players || !start_custom_mode(net, adapter, ""))) {
            g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
        }
        return;
    }
    if (count < mode->min_players) {
        net.send_chat("Not enough players left to carry on.");
        stop_round(net, adapter);
        return;
    }
    if (!custom_end_pending_ && !mode->run(CustomMode::Event::Tick, net, adapter, dt_seconds)) {
        custom_mode_failed(net, adapter);
        return;
    }
    bool goal = false;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode->score_goal > 0 && mode_player(net, i) && read_player_int(net, i, "score") >= mode->score_goal) goal = true;
    }
    if (goal || (timed && timer_sec_ <= 0.0f)) request_custom_end(-1, "");
    if (custom_end_pending_) finish_custom_round(net, adapter);
}

void GameModeManager::finish_custom_round(CoopNetworkManager& net, EngineAdapter* adapter) {
    custom_end_pending_ = false;
    std::string winner = custom_winner_text_;
    if (custom_winner_slot_ >= 0 && mode_player(net, custom_winner_slot_)) {
        add_player_int(net, static_cast<std::uint8_t>(custom_winner_slot_), "wins", 1);
        winner = net.session().network_players()[static_cast<std::size_t>(custom_winner_slot_)].display_name;
    } else if (winner.empty()) {
        std::int64_t score = 0;
        winner = find_top_scorer_and_award_win(net, score);
    }
    auto& g = net.session().global_sync_table();
    timer_sec_ = 10.0f;
    last_published_timer_ = 10;
    g.set("timer", static_cast<std::int64_t>(10));
    g.set("winner", winner);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
    net.send_chat(mode_label(net) + " over! Winner: " + winner + ".");
    if (const CustomMode* mode = active_custom_mode(); mode && !mode->run(CustomMode::Event::End, net, adapter, 0.0f)) {
        custom_end_failed_ = true;   // the result stands
        net.send_chat("The mod running this game mode hit an error, so the next round won't start by itself.");
    }
}

void GameModeManager::tick_coop(CoopNetworkManager& net) {
    auto pickups = net.drain_collected_records();
    if (pickups.empty()) return;
    for (const auto& rec : pickups) {
        if (rec.collector_index < kMaxPlayers) {
            add_player_int(net, rec.collector_index, "items", 1);
        }
        ++total_coop_collected_;
    }
    net.session().global_sync_table().set("coopCollected", total_coop_collected_);
}

void GameModeManager::tick_hide_and_seek(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    // Drain unused collectible records so they don't accumulate
    (void)net.drain_collected_records();

    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();

    if (state == RoundState::Hiding) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            timer_sec_ = round_duration_sec_;
            last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
            g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
            g.set("timer", last_published_timer_);
            // If Seekers were holding in a separate Seeker Start Map (e.g. CAMA Main Hub), warp them into the hunt arena now!
            const auto& players = net.session().network_players();
            if (!active_arena_level_.empty() && rules_.seeker_start_map != active_arena_level_) {
                for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                    if (mode_player(net, i) && is_player_seeker(net, i) && players[i].level_code != active_arena_level_) {
                        net.warp_player_to_level(i, active_arena_level_, adapter);
                    }
                }
            }
            sight_wait_sec_ = 0.0f;
            sight_busy_sec_ = 0.0f;
            net.send_chat("Seekers released! Ready or not, here they come!");
        }
        return;
    }

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            const auto& players = net.session().network_players();
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_hide_and_seek(net, adapter, active_arena_level_.empty() ? "CAMA" : active_arena_level_,
                                    hide_duration_sec_, round_duration_sec_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
            }
        }
        return;
    }

    if (state != RoundState::Active) {
        return;
    }

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }

    const auto& players = net.session().network_players();
    if (timer_sec_ <= 0.0f) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (mode_player(net, i) && !is_player_seeker(net, i) && !is_player_caught(net, i)) {
                add_player_int(net, i, "score", 250);
                add_player_int(net, i, "wins", 1);
            }
        }
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        g.set("timer", static_cast<std::int64_t>(10));
        g.set("winner", std::string("HIDERS"));
        net.send_chat("Time's up! Hiders win (+250 pts each)!");
        return;
    }

    int connected_count = 0;
    int active_seekers = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) {
            ++connected_count;
            if (is_player_seeker(net, i)) ++active_seekers;
        }
    }
    if (connected_count < 2) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (mode_player(net, i)) {
                net.session().player_sync_table(i).set("isSeeker", false);
                net.session().player_sync_table(i).set("isCaught", false);
            }
        }
        g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
        return;
    }
    if (active_seekers == 0) {
        // Sole Seeker disconnected mid-round: promote a replacement Seeker so the round doesn't softlock
        const std::uint8_t repl = pick_replacement_seeker(net);
        last_seeker_index_ = repl;
        net.session().player_sync_table(repl).set("isSeeker", true);
        net.session().player_sync_table(repl).set("isCaught", false);
        net.send_chat(players[repl].display_name + " is now the new Seeker!");
    }

    share_sight(net, dt_seconds);

    // Collect newly tagged victims before mutating isSeeker so a victim cannot chain-tag on the same tick
    std::vector<std::uint8_t> newly_tagged;
    for (std::uint8_t seeker = 0; seeker < kMaxPlayers; ++seeker) {
        if (!mode_player(net, seeker) || !is_player_seeker(net, seeker) || knocked_down_[seeker]) continue;
        if (players[seeker].level_code.empty() || !net.has_player_state(seeker)) continue;
        const PlayerState& seeker_state = net.latest_player_state(seeker);

        for (std::uint8_t victim = 0; victim < kMaxPlayers; ++victim) {
            if (victim == seeker || !mode_player(net, victim)) continue;
            if (is_player_seeker(net, victim) || is_player_caught(net, victim)) continue;
            if (std::find(newly_tagged.begin(), newly_tagged.end(), victim) != newly_tagged.end()) continue;
            if (players[victim].level_code != players[seeker].level_code || !net.has_player_state(victim)) continue;

            const PlayerState& victim_state = net.latest_player_state(victim);
            // A Seeker who is looking through a Hider's eyes is drawn beside them, but isn't there
            if (sight_busy_sec_ <= 0.0f && distance_3d(seeker_state.position, victim_state.position) <= tag_radius_) {
                newly_tagged.push_back(victim);
                add_player_int(net, seeker, "tags", 1);
                add_player_int(net, seeker, "streak", 1);
                add_player_int(net, seeker, "score", 100);
                const std::int64_t streak = read_player_int(net, seeker, "streak");
                std::string banner;
                if (streak >= 3) banner = "UNSTOPPABLE! ";
                else if (streak == 2) banner = "DOUBLE TAG! ";
                net.send_chat(banner + players[seeker].display_name + " found " + players[victim].display_name +
                              " (+100 pts)!" +
                              (rules_.caught_join_seekers
                                   ? (" " + players[victim].display_name + " is now a Seeker!")
                                   : (" " + players[victim].display_name + " has been caught!")));
            }
        }
    }
    for (std::uint8_t victim : newly_tagged) {
        if (rules_.caught_join_seekers) {
            net.session().player_sync_table(victim).set("isSeeker", true);
        } else {
            net.session().player_sync_table(victim).set("isCaught", true);
        }
    }

    int remaining_hiders = 0;
    std::uint8_t last_hider = 0xFF;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i) && !is_player_seeker(net, i) && !is_player_caught(net, i)) {
            ++remaining_hiders;
            last_hider = i;
        }
    }

    if (remaining_hiders == 1 && connected_count >= 3 && !last_hider_announced_) {
        last_hider_announced_ = true;
        net.send_chat("LAST HIDER! Only " + players[last_hider].display_name + " is left!");
    }
    if (remaining_hiders == 0) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            const bool was_initial = (initial_seeker_mask_ & static_cast<std::uint16_t>(1u << i)) != 0;
            if (was_initial || i == last_seeker_index_ || read_player_int(net, i, "tags") > 0) {
                add_player_int(net, i, "score", 150);
                add_player_int(net, i, "wins", 1);
            }
        }
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        g.set("timer", static_cast<std::int64_t>(10));
        g.set("winner", std::string("SEEKERS"));
        net.send_chat("All hiders found! Seekers win (+150 pts)!");
    }
}

// Every so often, each Seeker sees one random Hider for a moment.
void GameModeManager::share_sight(CoopNetworkManager& net, float dt_seconds) {
    sight_busy_sec_ = std::max(0.0f, sight_busy_sec_ - dt_seconds);
    if (settings_[HideSight] < 1.0f) return;
    sight_wait_sec_ += dt_seconds;
    if (sight_wait_sec_ < settings_[HideSight]) return;
    sight_wait_sec_ = 0.0f;
    const auto& players = net.session().network_players();
    const std::string arena = play_level(net);
    std::vector<std::uint8_t> hiders;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i) && !is_player_seeker(net, i) && !is_player_caught(net, i) && players[i].level_code == arena) hiders.push_back(i);
    }
    if (hiders.empty()) return;
    auto& g = net.session().global_sync_table();
    g.set("sightTarget", static_cast<std::int64_t>(hiders[round_rng_() % hiders.size()]));
    g.set("sightId", ++sight_id_);
    sight_busy_sec_ = CoopNetworkManager::kGlimpseSec + 1.5f;   // and time for everyone to be back
    net.send_chat("CLAIRVOYANCE! The Seekers see through a Hider's eyes.");
}

void GameModeManager::tick_figment_hunt(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        (void)net.drain_collected_records();
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_figment_hunt(net, adapter, next_hunt_map(net), hunt_round_duration_sec_, hunt_score_goal_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
            }
        }
        return;
    }

    if (state != RoundState::Active) {
        (void)net.drain_collected_records();
        return;
    }

    if (!pending_arena_reanchor_level_.empty() ||   // still loading into the arena
        hold_race_start(net, dt_seconds, adapter, play_level(net))) {
        (void)net.drain_collected_records();
        return;
    }

    // Award live points for every collectible picked up by Host or any Client
    const auto pickups = net.drain_collected_records();
    for (const auto& rec : pickups) {
        if (rec.collector_index >= kMaxPlayers || !players[rec.collector_index].connected) continue;
        std::int64_t pts = collectible_points_for_name(rec.entity_name);
        std::string bonus_note;
        if (!first_find_awarded_) {
            first_find_awarded_ = true;
            pts += 15;
            bonus_note = " (FIRST FIND +15!)";
        }
        add_player_int(net, rec.collector_index, "items", 1);
        add_player_int(net, rec.collector_index, "score", pts);
        const std::int64_t total_sc = read_player_int(net, rec.collector_index, "score");
        net.send_chat(players[rec.collector_index].display_name + " +" + std::to_string(pts) +
                      " pts" + bonus_note + " (" + std::to_string(total_sc) + "/" +
                      std::to_string(hunt_score_goal_) + ")");

        if (total_sc >= hunt_score_goal_) {
            add_player_int(net, rec.collector_index, "wins", 1);
            timer_sec_ = 10.0f;
            last_published_timer_ = 10;
            g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
            g.set("timer", static_cast<std::int64_t>(10));
            g.set("winner", players[rec.collector_index].display_name);
            net.send_chat("Figment Hunt Champion: " + players[rec.collector_index].display_name +
                          " reached " + std::to_string(total_sc) + " pts!");
            return;
        }
    }

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }

    if (timer_sec_ <= 0.0f) {
        std::int64_t best_score = 0;
        const std::string winner_name = find_top_scorer_and_award_win(net, best_score);
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        g.set("timer", static_cast<std::int64_t>(10));
        g.set("winner", winner_name);
        net.send_chat("Figment Hunt time's up! Winner: " + winner_name +
                      " (" + std::to_string(best_score) + " pts)!");
    }
}

void GameModeManager::tick_king_of_the_mind(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_king_of_the_mind(net, adapter, play_level(net), koth_round_duration_sec_, koth_score_goal_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
            }
        }
        return;
    }

    if (state != RoundState::Active) {
        return;
    }
    if (!pending_arena_reanchor_level_.empty()) return;   // still loading into the arena

    // Rotate Psychic Beacon every 30 seconds across the map's varied hill spots
    koth_rotate_sec_ -= dt_seconds;
    if (koth_rotate_sec_ <= 0.0f) {
        koth_rotate_sec_ = settings_[KothMove];
        publish_koth_zone(net, koth_zone_index_ + 1);
        const int total_zones = std::max(1, static_cast<int>(koth_zones_.size()));
        net.send_chat("King Beacon shifted to Spot " + std::to_string(koth_zone_index_ + 1) + "/" +
                      std::to_string(total_zones) + "! Follow the golden radar blip!");
    }
    const std::int64_t rot_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(koth_rotate_sec_)));
    if (rot_left != last_published_koth_rotate_) {
        last_published_koth_rotate_ = rot_left;
        g.set("kothRotateIn", rot_left);
    }

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }

    // Evaluate players inside the active Psychic Beacon radius
    if (koth_zones_.empty()) {
        koth_zones_.push_back(net.latest_player_state(net.anchor_slot()).position);
    }
    const int safe_zidx = ((koth_zone_index_ % static_cast<int>(koth_zones_.size())) +
                           static_cast<int>(koth_zones_.size())) %
                          static_cast<int>(koth_zones_.size());
    const Vec3& beacon = koth_zones_[static_cast<std::size_t>(safe_zidx)];
    const std::string host_lvl = play_level(net);
    std::vector<std::uint8_t> inside;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i) || !net.has_player_state(i)) continue;
        if (knocked_down_[i] || (!host_lvl.empty() && players[i].level_code != host_lvl)) continue;
        if (inside_marker(net.latest_player_state(i).position, beacon, koth_radius_)) {
            inside.push_back(i);
        }
    }

    const bool teams = teams_on(net);
    const bool one_side = teams && !inside.empty() && std::all_of(inside.begin(), inside.end(), [&](std::uint8_t p) {
        return same_team(net, p, inside.front());
    });
    const bool contested = inside.size() >= 2 && !one_side;
    const std::string holder = one_side && inside.size() >= 2
                                   ? std::string(team_name(team_of(net, inside.front()))) + " TEAM"
                                   : inside.empty()
                                   ? std::string("")
                                   : (contested ? std::string("CONTESTED")
                                                : players[inside.front()].display_name);
    g.set("kothContested", contested);
    g.set("kothHolder", holder);

    koth_score_accum_ += dt_seconds;
    while (koth_score_accum_ >= 1.0f) {
        koth_score_accum_ -= 1.0f;
        if (inside.size() == 1 || one_side) {
            // Teammates take turns, so a crowd doesn't score faster than one player.
            const std::uint8_t p = inside[static_cast<std::size_t>(sec_left) % inside.size()];
            add_player_int(net, p, "score", 10);
        }

        // Check for immediate score goal victory (handling simultaneous ties fairly) or lead change ("NEW KING!")
        std::vector<std::uint8_t> goal_winners;
        std::int64_t top_goal_sc = 0;
        std::uint8_t leader = 0xFF;
        std::int64_t best_sc = 0;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            const std::int64_t sc = read_player_int(net, i, "score");
            if (!teams && sc >= koth_score_goal_) {
                if (sc > top_goal_sc) {
                    top_goal_sc = sc;
                    goal_winners.clear();
                    goal_winners.push_back(i);
                } else if (sc == top_goal_sc) {
                    goal_winners.push_back(i);
                }
            }
            if (sc > best_sc) {
                best_sc = sc;
                leader = i;
            }
        }
        if (!goal_winners.empty()) {
            timer_sec_ = 10.0f;
            last_published_timer_ = 10;
            g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
            g.set("timer", static_cast<std::int64_t>(10));
            if (goal_winners.size() == 1) {
                const std::uint8_t wi = goal_winners.front();
                add_player_int(net, wi, "wins", 1);
                g.set("winner", players[wi].display_name);
                net.send_chat("King of the Mind Champion: " + players[wi].display_name +
                              " reached " + std::to_string(top_goal_sc) + " pts!");
            } else {
                for (std::uint8_t wi : goal_winners) {
                    add_player_int(net, wi, "wins", 1);
                }
                g.set("winner", std::string("TIE"));
                net.send_chat("King of the Mind ended in a TIE at " + std::to_string(top_goal_sc) + " pts!");
            }
            return;
        }
        if (!teams && leader != 0xFF && best_sc >= 20 && leader != koth_leader_index_) {
            const bool had_prior = (koth_leader_index_ != 0xFF);
            koth_leader_index_ = leader;
            if (had_prior) {
                net.send_chat("NEW KING! " + players[leader].display_name +
                              " takes the lead (" + std::to_string(best_sc) + " pts)!");
            }
        }
    }

    if (timer_sec_ <= 0.0f) {
        std::int64_t best_score = 0;
        const std::string winner_name = find_top_scorer_and_award_win(net, best_score);
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        g.set("timer", static_cast<std::int64_t>(10));
        g.set("winner", winner_name);
        net.send_chat("King of the Mind over! Winner: " + winner_name +
                      " (" + std::to_string(best_score) + " pts)!");
    }
}

// The first to finish wins, and the rest have a moment to finish for second and third place.
void GameModeManager::finish_race(CoopNetworkManager& net, std::uint8_t player) {
    constexpr float kFinishSec = 20.0f;
    static constexpr std::array<int, 4> kBonus = {100, 60, 30, 10};
    static constexpr std::array<const char*, 4> kPlace = {"1st", "2nd", "3rd", nullptr};
    const std::string& name = net.session().network_players()[player].display_name;
    const int place = ++race_finished_;
    const auto k = static_cast<std::size_t>(std::min(place, 4) - 1);
    add_player_int(net, player, "score", kBonus[k]);
    net.session().player_sync_table(player).set("racePlace", static_cast<std::int64_t>(place));
    if (place == 1) {
        race_first_ = player;
        race_first_name_ = name;
        net.session().global_sync_table().set("raceFirst", name);
        award_merit(net, player, MeritId::AstralSprinter);
        timer_sec_ = kFinishSec;   // also when the round was almost over
    }
    int racing = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i) && read_player_int(net, i, "checkpoint") < race_total_) ++racing;
    }
    if (racing == 0) timer_sec_ = 0.0f;
    run_clock(net, 0.0f);
    net.send_chat(name + " finished " + (kPlace[k] ? std::string(kPlace[k]) : std::to_string(place) + "th") + " (+" +
                  std::to_string(kBonus[k]) + " bonus)!" +
                  (place == 1 && racing > 0 ? " " + std::to_string(static_cast<int>(std::ceil(timer_sec_))) + " seconds left for everyone else!" : ""));
}

// Checkpoints are on spots the map gives, and now and then nobody can get to one. The start line can always be reached.
void GameModeManager::move_stuck_checkpoint(CoopNetworkManager& net, float dt_seconds) {
    constexpr float kStuckSec = 60.0f;
    std::int64_t lead = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) lead = std::max(lead, read_player_int(net, i, "checkpoint"));
    }
    if (lead != race_lead_) {
        race_lead_ = lead;
        race_lead_sec_ = 0.0f;
    }
    race_lead_sec_ += dt_seconds;
    if (race_first_ != 0xFF || lead >= race_total_ || race_lead_sec_ < kStuckSec) return;
    const auto cp = static_cast<std::size_t>(lead % kRaceCheckpointCount);
    if (race_cp_moved_[cp]) return;
    race_cp_moved_[cp] = true;
    race_checkpoints_[cp] = race_start_;
    auto& g = net.session().global_sync_table();
    const std::string prefix = "raceCp" + std::to_string(cp);
    g.set(prefix + "X", static_cast<double>(race_start_.x));
    g.set(prefix + "Y", static_cast<double>(race_start_.y));
    g.set(prefix + "Z", static_cast<double>(race_start_.z));
    net.send_chat("Nobody has reached checkpoint " + std::to_string(cp + 1) + " for a minute, so it's now at the start line.");
}

void GameModeManager::tick_mental_race(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_mental_race(net, adapter, play_level(net), race_round_duration_sec_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
            }
        }
        return;
    }

    if (state != RoundState::Active) {
        return;
    }
    if (!pending_arena_reanchor_level_.empty()) return;   // still loading into the arena
    if (hold_race_start(net, dt_seconds, adapter, play_level(net))) return;

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }
    if (race_first_ < kMaxPlayers && !mode_player(net, race_first_)) {   // left, so the best of the rest wins
        race_first_ = kMaxPlayers;
        race_first_name_.clear();
        g.set("raceFirst", std::string(""));
    }
    move_stuck_checkpoint(net, dt_seconds);

    const std::string host_lvl = play_level(net);
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i) || !net.has_player_state(i)) continue;
        if (!host_lvl.empty() && players[i].level_code != host_lvl) continue;
        const std::int64_t cp = read_player_int(net, i, "checkpoint");
        if (cp < 0 || cp >= race_total_) continue;

        const Vec3& target = race_checkpoints_[static_cast<std::size_t>(cp % kRaceCheckpointCount)];
        const Vec3& at = net.latest_player_state(i).position;
        // A floating checkpoint can't be reached from the ground below it
        const bool high_enough = settings_[RaceAir] < 1.0f || at.y >= target.y - std::min(150.0f, settings_[RaceAir] * 0.5f);
        if (high_enough && inside_marker(at, target, race_radius_)) {
            const std::int64_t next_cp = cp + 1;
            net.session().player_sync_table(i).set("checkpoint", next_cp);
            add_player_int(net, i, "score", 25);
            if (next_cp >= race_total_) {
                finish_race(net, i);
                continue;
            }
            net.send_chat(players[i].display_name + " cleared Checkpoint " +
                          std::to_string(next_cp) + "/" + std::to_string(race_total_) +
                          " (+25 pts)!");
        }
    }

    if (timer_sec_ <= 0.0f) {
        std::string winner_name = race_first_name_;
        std::int64_t best_score = 0;
        if (winner_name.empty()) winner_name = find_top_scorer_and_award_win(net, best_score);
        else if (race_first_ < kMaxPlayers) add_player_int(net, race_first_, "wins", 1);
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        g.set("timer", static_cast<std::int64_t>(10));
        g.set("winner", winner_name);
        net.send_chat(race_first_name_.empty()
                          ? "Mental Race time's up! Winner: " + winner_name + " (" + std::to_string(best_score) + " pts)!"
                          : "Mental Race over! Winner: " + winner_name + "!");
    }
}

std::vector<int> GameModeManager::picked_bosses() const {
    std::vector<int> out;
    for (int i = 0; i < kBossRushStageCount; ++i) {
        if (settings_[static_cast<std::size_t>(BossPick + i)] > 0.5f) out.push_back(i);
    }
    if (out.empty()) for (int i = 0; i < kBossRushStageCount; ++i) out.push_back(i);   // none picked is no run at all
    return out;
}

void GameModeManager::finish_boss_rush(CoopNetworkManager& net, const std::string& winner, const std::string& chat) {
    boss_rush_advance_delay_sec_ = 0.0f;
    boss_rush_boss_seen_ = false;
    timer_sec_ = 12.0f;
    last_published_timer_ = 12;
    auto& g = net.session().global_sync_table();
    g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
    g.set("timer", static_cast<std::int64_t>(12));
    g.set("winner", winner);
    net.send_chat(chat);
}

// With shared lives, each knockout costs the team one. The run ends when someone goes down with none left.
void GameModeManager::track_boss_lives(CoopNetworkManager& net) {
    if (settings_[BossLives] < 0.5f) {
        if (boss_rush_lives_ > 0) net.session().global_sync_table().set("bossLives", std::int64_t{-1});   // turned off mid-run
        boss_rush_lives_ = 0;
        return;
    }
    if (boss_rush_lives_ <= 0) return;   // turned on mid-run, so it counts from the next one
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const bool down = mode_player(net, i) && is_player_downed(net, i);
        const bool fell = down && !boss_rush_downed_[i];
        boss_rush_downed_[i] = down;
        if (!fell) continue;
        --boss_rush_lives_;
        net.session().global_sync_table().set("bossLives", static_cast<std::int64_t>(boss_rush_lives_));
        if (boss_rush_lives_ > 0) {
            net.send_chat(players[i].display_name + " is down! " + std::to_string(boss_rush_lives_) +
                          (boss_rush_lives_ == 1 ? " life" : " lives") + " left.");
            continue;
        }
        finish_boss_rush(net, "NO ONE", "Out of lives! The run is over after " + std::to_string(boss_rush_defeated_) + "/" +
                         std::to_string(boss_rush_order_.size()) + " bosses.");
        return;
    }
}

// One spot per line: the level, then where it is in centimeters
std::vector<Vec3> GameModeManager::marked_spots(const std::string& level) const {
    std::vector<Vec3> out;
    if (arena_spots_file_.empty() || level.empty()) return out;
    std::ifstream in(arena_spots_file_);
    for (std::string line; out.size() < kMaxMarkedSpots && std::getline(in, line);) {
        std::istringstream words(line);
        std::string at;
        Vec3 spot;
        if (words >> at >> spot.x >> spot.y >> spot.z && at == level &&
            std::isfinite(spot.x) && std::isfinite(spot.y) && std::isfinite(spot.z)) {
            out.push_back(spot);
        }
    }
    return out;
}

bool GameModeManager::save_marked_spots(const std::string& level, const std::vector<Vec3>& spots) const {
    std::string text;
    {
        std::ifstream in(arena_spots_file_);
        for (std::string line; std::getline(in, line);) {
            std::istringstream words(line);
            std::string at;
            if (words >> at && at != level) text += line + '\n';
        }
    }
    char line[96];
    for (const Vec3& s : spots) {
        std::snprintf(line, sizeof(line), "%s %.0f %.0f %.0f\n", level.c_str(), s.x, s.y, s.z);
        text += line;
    }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(arena_spots_file_).parent_path(), ec);
    std::ofstream out(arena_spots_file_, std::ios::trunc);
    out << text;
    out.flush();
    return out.good();
}

std::vector<Vec3> GameModeManager::map_spots(EngineAdapter* adapter, const std::string& level) const {
    std::vector<Vec3> marked = marked_spots(level);
    return marked.size() >= 2 ? marked : read_map_spots(adapter);
}

void GameModeManager::mark_spot(CoopNetworkManager& net, EngineAdapter* adapter, const std::string& what) {
    const auto tell = [&](const std::string& text) {
        if (adapter) adapter->show_hud_message("[multiplayer] " + text);
    };
    const std::uint8_t me = net.local_global_index();
    const std::string level = net.session().network_players()[me].level_code;
    if (net.role() != NetworkRole::Host) return tell("Only the host can mark spots.");
    if (arena_spots_file_.empty()) return tell("Spots can't be saved here.");
    if (net.dedicated_server() || !net.has_player_state(me) || level.empty()) return tell("Go into a level first.");
    std::vector<Vec3> spots = marked_spots(level);
    if (what == "undo") {
        if (!spots.empty()) spots.pop_back();
    } else if (what == "clear") {
        spots.clear();
    } else if (!what.empty()) {
        return tell("Use /markspot, /markspot undo or /markspot clear.");
    } else {
        const Vec3 here = net.latest_player_state(me).position;
        if (spots.size() >= kMaxMarkedSpots) return tell("This map already has " + std::to_string(kMaxMarkedSpots) + " spots.");
        for (const Vec3& s : spots) {
            if (distance_3d(s, here) < kMarkedSpotGap) return tell("Too close to another spot. Move at least 6.5 m away.");
        }
        spots.push_back(here);
    }
    if (!save_marked_spots(level, spots)) return tell("Couldn't save the spots.");
    tell(WorldRegistry::short_label(level) + ": " + std::to_string(spots.size()) + (spots.size() == 1 ? " spot marked." : " spots marked.") +
         (spots.size() < 2 ? " Modes use yours once there are 2." : ""));
}

// Which bosses a run had, such as "0123456". Times only compare between the same ones.
std::string GameModeManager::boss_run_key() const {
    std::string key;
    for (const int boss : boss_rush_order_) key += static_cast<char>('0' + boss);
    return key;
}

// One time per line: the run, the seconds and the players, with tabs between
std::vector<GameModeManager::BossTime> GameModeManager::load_boss_times() const {
    std::vector<BossTime> out;
    if (boss_times_file_.empty()) return out;
    std::ifstream in(boss_times_file_);
    for (std::string line; out.size() < 1000 && std::getline(in, line);) {
        const auto a = line.find('\t');
        const auto b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        const long long sec = std::strtoll(line.c_str() + a + 1, nullptr, 10);
        if (sec <= 0 || sec > 360000) continue;
        out.push_back({line.substr(0, a), sec, line.substr(b + 1, 200)});
    }
    return out;
}

std::vector<GameModeManager::BossTime> GameModeManager::best_boss_times(const std::string& run) const {
    std::vector<BossTime> out = load_boss_times();
    out.erase(std::remove_if(out.begin(), out.end(), [&](const BossTime& t) { return t.run != run; }), out.end());
    std::stable_sort(out.begin(), out.end(), [](const BossTime& a, const BossTime& b) { return a.sec < b.sec; });
    return out;
}

void GameModeManager::save_boss_time(CoopNetworkManager& net, std::int64_t sec) {
    if (boss_times_file_.empty() || sec <= 0) return;
    BossTime mine{boss_run_key(), sec, {}};
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        std::string name = net.session().network_players()[i].display_name;
        for (char& c : name) if (static_cast<unsigned char>(c) < 32 || c == '|') c = ' ';   // highlights are split at |
        mine.names += (mine.names.empty() ? "" : " & ") + name;
    }
    const auto before = best_boss_times(mine.run);
    // The five best of every set of bosses
    std::vector<BossTime> keep = load_boss_times();
    keep.erase(std::remove_if(keep.begin(), keep.end(), [&](const BossTime& t) { return t.run == mine.run; }), keep.end());
    std::vector<BossTime> same = before;
    same.push_back(mine);
    std::stable_sort(same.begin(), same.end(), [](const BossTime& a, const BossTime& b) { return a.sec < b.sec; });
    if (same.size() > 5) same.resize(5);
    keep.insert(keep.end(), same.begin(), same.end());
    std::error_code ec;
    const std::filesystem::path path(boss_times_file_);
    std::filesystem::create_directories(path.parent_path(), ec);
    const std::filesystem::path part(boss_times_file_ + ".part");
    {
        std::ofstream out(part, std::ios::trunc);
        for (const auto& t : keep) out << t.run << '\t' << t.sec << '\t' << t.names << '\n';
        if (!out) return;
    }
    std::filesystem::rename(part, path, ec);
    if (ec) { // Windows may not replace a file that exists
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(part, path, ec);
        if (ec) return;
    }
    if (!before.empty() && sec < before[0].sec) {
        net.send_chat("NEW BEST TIME! The old one was " + clock_text(before[0].sec) + ".");
    }
}

namespace { constexpr float kPlaylistBossSec = 10.0f * 60.0f; }

void GameModeManager::tick_boss_rush(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
            g.set("timer", static_cast<std::int64_t>(0));
        }
        return;
    }

    if (state != RoundState::Active) {
        return;
    }

    boss_rush_elapsed_sec_ += dt_seconds;
    boss_rush_stage_elapsed_sec_ += dt_seconds;
    const std::int64_t elapsed_i = static_cast<std::int64_t>(boss_rush_elapsed_sec_);
    if (elapsed_i != last_published_timer_) {
        last_published_timer_ = elapsed_i;
        g.set("timer", elapsed_i);
    }

    track_boss_lives(net);
    if (round_state(net) != RoundState::Active || boss_rush_stage_ >= static_cast<int>(boss_rush_order_.size())) return;

    const auto& boss = boss_rush_stages()[static_cast<std::size_t>(boss_rush_order_[static_cast<std::size_t>(boss_rush_stage_)])];
    const std::string want_lvl = boss.level_code;

    // A boss nobody can beat, or one that never turns up, can't hold up the playlist
    if (playlist_enabled_ && boss_rush_single_stage_) {
        const float left = kPlaylistBossSec - boss_rush_stage_elapsed_sec_;
        if (left <= 0.0f) {
            finish_boss_rush(net, "NO ONE", "Time's up! " + std::string(boss.boss_title) + " wins this one.");
            return;
        }
        if (left <= 60.0f && left + dt_seconds > 60.0f) net.send_chat("One minute left to beat " + std::string(boss.boss_title) + "!");
    }

    // Observe active boss status from GlobalSyncTable on the target stage map
    std::string bname;
    std::string blvl;
    if (auto v = g.get("bossName"); v && std::holds_alternative<std::string>(*v)) bname = std::get<std::string>(*v);
    if (auto v = g.get("bossLevel"); v && std::holds_alternative<std::string>(*v)) blvl = std::get<std::string>(*v);

    // Any player in the arena counts: the host may be on a dedicated server or still loading.
    bool team_there = false;
    bool moved_on = false;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        const std::string& at = net.session().network_players()[i].level_code;
        if (at == want_lvl) team_there = true;
        if (!at.empty() && at == boss.next_level) moved_on = true;
    }
    const auto count_down = [&] {
        boss_rush_advance_delay_sec_ -= dt_seconds;
        if (boss_rush_advance_delay_sec_ <= 0.0f) advance_boss_rush_stage(net, adapter, false);
    };
    const auto announce = [&] {
        boss_rush_advance_delay_sec_ = 4.5f;
        const bool last = boss_rush_single_stage_ || boss_rush_stage_ + 1 >= static_cast<int>(boss_rush_order_.size());
        net.send_chat("BOSS DEFEATED! (" + std::string(boss.boss_title) + ")" + (last ? "" : " Advancing to next arena in 5s..."));
    };
    if (boss_rush_boss_seen_ && moved_on && !team_there) {
        if (boss_rush_advance_delay_sec_ <= 0.0f) announce();
        else count_down();
    } else if (!team_there) {
        boss_rush_boss_seen_ = false;
        boss_rush_advance_delay_sec_ = 0.0f;
        boss_rush_gone_sec_ = 0.0f;
    } else if (!bname.empty() && blvl == want_lvl) {
        boss_rush_boss_seen_ = true;
        boss_rush_advance_delay_sec_ = 0.0f;
        boss_rush_gone_sec_ = 0.0f;
        const auto hp = g.get("bossHpPct");
        boss_rush_last_hp_ = hp && std::holds_alternative<std::int64_t>(*hp) ? std::get<std::int64_t>(*hp) : 0;
    } else if (boss_rush_boss_seen_ && bname.empty() && boss_rush_stage_elapsed_sec_ >= 3.0f) {
        // Some bosses hide between phases. One that vanished with plenty of health left only
        // counts as beaten if it stays away.
        boss_rush_gone_sec_ += dt_seconds;
        if (boss_rush_last_hp_ > 20 && boss_rush_gone_sec_ < 12.0f) return;
        // Boss was alive in this stage and is now defeated! Wait 4.5s for victory celebration then auto-advance.
        if (boss_rush_advance_delay_sec_ <= 0.0f) {
            announce();
        } else {
            count_down();
        }
    }
}

void GameModeManager::start_psychic_crown(CoopNetworkManager& net,
                                          EngineAdapter* adapter,
                                          const std::string& arena_level,
                                          float round_seconds,
                                          std::int64_t score_goal) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;
    if (mode_ != GameMode::PsychicCrown) {
        round_number_ = 0;
    }
    mode_ = GameMode::PsychicCrown;
    pending_arena_reanchor_level_.clear();
    crown_round_duration_sec_ = std::max(20.0f, round_seconds);
    crown_score_goal_ = std::max<std::int64_t>(20, score_goal);
    timer_sec_ = crown_round_duration_sec_;
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
    last_published_cooldown_ = 0;
    ++round_number_;

    const auto& players = net.session().network_players();
    const std::string target_lvl = arena_level.empty() ? anchor_level(net) : arena_level;
    rebuild_koth_zones(net, adapter, target_lvl);
    if (koth_zones_.size() >= 2) {
        crown_pos_ = koth_zones_[1];
    } else if (!koth_zones_.empty()) {
        crown_pos_ = koth_zones_[0];
    } else {
        const Vec3 anchor = net.latest_player_state(net.anchor_slot()).position;
        crown_pos_ = Vec3{anchor.x + 380.0f, anchor.y, anchor.z + 180.0f};
    }

    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string("keep_away"));
    g.set("arenaLevel", target_lvl);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_timer_);
    g.set("scoreGoal", crown_score_goal_);
    g.set("winner", std::string(""));
    g.set("crownCooldown", static_cast<std::int64_t>(0));
    give_crown(net, 0xFF);
    reset_hits(net);
    force_friendly_fire(net, adapter);   // knocking the holder out takes it too

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("tags", static_cast<std::int64_t>(0));
    }

    gather_in_arena(net, adapter, arena_level, true);
    net.send_chat("Psychic Crown Round #" + std::to_string(round_number_) + "! Hold the Golden Crown (+5 pts/s), or take it from whoever has it. First to " +
                  std::to_string(crown_score_goal_) + " pts wins!");
}

void GameModeManager::give_crown(CoopNetworkManager& net, std::uint8_t player) {
    const bool held = player < kMaxPlayers;
    crown_holder_idx_ = held ? player : std::uint8_t{0xFF};
    crown_cooldown_sec_ = held ? 2.5f : 0.0f;
    crown_score_accum_ = 0.0f;
    crown_pos_sync_accum_ = 0.0f;
    crown_hold_sec_ = 0.0f;
    crown_value_ = kCrownBaseValue;
    if (held) crown_pos_ = net.latest_player_state(player).position;
    auto& g = net.session().global_sync_table();
    g.set("crownHolder", held ? net.session().network_players()[player].display_name : std::string());
    g.set("crownHolderIdx", held ? static_cast<std::int64_t>(player) : std::int64_t{-1});
    g.set("crownValue", crown_value_);
    g.set("crownX", static_cast<double>(crown_pos_.x));
    g.set("crownY", static_cast<double>(crown_pos_.y));
    g.set("crownZ", static_cast<double>(crown_pos_.z));
}

void GameModeManager::tick_psychic_crown(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_psychic_crown(net, adapter, play_level(net), crown_round_duration_sec_, crown_score_goal_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
                g.set("timer", static_cast<std::int64_t>(0));
            }
        }
        return;
    }
    if (state != RoundState::Active) return;
    if (!pending_arena_reanchor_level_.empty()) return;   // still loading into the arena

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }

    if (crown_cooldown_sec_ > 0.0f) {
        crown_cooldown_sec_ = std::max(0.0f, crown_cooldown_sec_ - dt_seconds);
    }
    const std::int64_t cd_i = static_cast<std::int64_t>(std::ceil(crown_cooldown_sec_));
    if (cd_i != last_published_cooldown_) {
        last_published_cooldown_ = cd_i;
        g.set("crownCooldown", cd_i);
    }

    const std::string host_lvl = play_level(net);
    const auto in_arena = [&](std::uint8_t p) {
        return mode_player(net, p) && (host_lvl.empty() || players[p].level_code == host_lvl);
    };
    const auto wins_round = [&](std::uint8_t p) {
        const std::int64_t score = read_player_int(net, p, "score");
        if (teams_on(net) || score < crown_score_goal_) return false;
        add_player_int(net, p, "wins", 1);
        g.set("winner", players[p].display_name);
        g.set("podiumSummary", build_podium_summary(net));
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("timer", static_cast<std::int64_t>(10));
        net.send_chat("PSYCHIC CROWN CHAMPION: " + players[p].display_name + " reached " + std::to_string(score) + " pts!");
        return true;
    };
    // Takes the crown from its holder, and pays what it's worth. True when that wins the round.
    const auto steal = [&](std::uint8_t p, const char* how) {
        const std::string from = players[crown_holder_idx_].display_name;
        const std::int64_t worth = crown_value_;
        ++round_stats_[p].steals;
        add_player_int(net, p, "tags", 1);
        add_player_int(net, p, "score", worth);
        if (worth >= 70) award_merit(net, p, MeritId::CrownThief, p == net.local_global_index() ? adapter : nullptr);
        give_crown(net, p);
        net.send_chat(players[p].display_name + how + from + " (+" + std::to_string(worth) + " pts)!");
        return wins_round(p);
    };

    track_hits(net, dt_seconds);
    std::array<bool, kMaxPlayers> knocked_out{};   // a quick return can hide the moment at 0 health
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        knocked_out[i] = knocked_down_[i] || is_player_downed(net, i) || net.down_count(i) != br_down_count_[i];
        br_down_count_[i] = net.down_count(i);
    }

    if (crown_holder_idx_ < kMaxPlayers && !in_arena(crown_holder_idx_)) {
        give_crown(net, 0xFF);
        net.send_chat("The Psychic Crown was dropped! Follow the golden beacon to grab it!");
    } else if (crown_holder_idx_ < kMaxPlayers && knocked_out[crown_holder_idx_]) {
        const std::uint8_t by = knockout_credit(net, crown_holder_idx_);
        if (by < kMaxPlayers && in_arena(by) && !knocked_out[by] && net.has_player_state(by) && !same_team(net, by, crown_holder_idx_)) {
            if (steal(by, " KNOCKED OUT AND TOOK THE CROWN FROM ")) return;
        } else {
            const std::string from = players[crown_holder_idx_].display_name;
            give_crown(net, 0xFF);
            net.send_chat(from + " was knocked out and dropped the Psychic Crown!");
        }
    }

    if (crown_holder_idx_ == 0xFF) {
        const std::uint8_t i = nearest_player(net, crown_pos_, crown_radius_, [&](std::uint8_t p) { return in_arena(p) && !knocked_out[p]; });
        if (i < kMaxPlayers) {
            give_crown(net, i);
            net.send_chat(players[i].display_name + " CLAIMED THE PSYCHIC CROWN! (+5 pts/s)");
        }
    } else {
        if (net.has_player_state(crown_holder_idx_)) {
            crown_pos_ = net.latest_player_state(crown_holder_idx_).position;
            crown_pos_sync_accum_ += dt_seconds;
            if (crown_pos_sync_accum_ >= 0.40f) {
                crown_pos_sync_accum_ = 0.0f;
                g.set("crownX", static_cast<double>(crown_pos_.x));
                g.set("crownY", static_cast<double>(crown_pos_.y));
                g.set("crownZ", static_cast<double>(crown_pos_.z));
            }
        }

        if (crown_cooldown_sec_ <= 0.0f) {
            const std::uint8_t i = nearest_player(net, crown_pos_, crown_radius_, [&](std::uint8_t p) {
                return p != crown_holder_idx_ && !same_team(net, p, crown_holder_idx_) && in_arena(p) && !knocked_out[p];
            });
            if (i < kMaxPlayers && steal(i, " STOLE THE PSYCHIC CROWN from ")) return;
        }

        crown_hold_sec_ += dt_seconds;
        if (crown_hold_sec_ >= 30.0f) {
            award_merit(net, crown_holder_idx_, MeritId::Untouchable, crown_holder_idx_ == net.local_global_index() ? adapter : nullptr);
        }
        const std::int64_t worth = std::min<std::int64_t>(kCrownMaxValue,
            kCrownBaseValue + static_cast<std::int64_t>(crown_hold_sec_ / 10.0f) * static_cast<std::int64_t>(settings_[CrownStep]));
        if (worth > crown_value_) {
            crown_value_ = worth;
            g.set("crownValue", crown_value_);
            net.send_chat("The Psychic Crown is now worth " + std::to_string(crown_value_) + " pts to whoever takes it from " +
                          players[crown_holder_idx_].display_name + "!");
        }

        crown_score_accum_ += dt_seconds;
        while (crown_score_accum_ >= 1.0f) {
            crown_score_accum_ -= 1.0f;
            add_player_int(net, crown_holder_idx_, "score", 5);
            if (wins_round(crown_holder_idx_)) return;
        }
    }

    if (timer_sec_ <= 0.0f) {
        std::int64_t best_sc = 0;
        const std::string champ = find_top_scorer_and_award_win(net, best_sc);
        g.set("winner", champ);
        g.set("podiumSummary", build_podium_summary(net));
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("timer", static_cast<std::int64_t>(10));
        net.send_chat("Psychic Crown over! Winner: " + champ + " (" + std::to_string(best_sc) + " pts)!");
    }
}

void GameModeManager::scan_lava_height(EngineAdapter* adapter) {
    const std::string text = adapter ? adapter->read_highest_collectible() : std::string();
    float y = 0.0f;
    lava_item_known_ = std::sscanf(text.c_str(), "%f", &y) == 1 && std::isfinite(y) && std::fabs(y) < 1.0e6f;
    lava_item_y_ = lava_item_known_ ? y : 0.0f;
    lava_low_items_.clear();
    std::istringstream list(text);
    std::string token;
    std::getline(list, token, ';');   // the highest one
    while (lava_low_items_.size() < 5 && std::getline(list, token, ';')) {
        Vec3 at{};
        if (std::sscanf(token.c_str(), "%f,%f,%f", &at.x, &at.y, &at.z) == 3 && std::isfinite(at.x) && std::isfinite(at.y) &&
            std::isfinite(at.z)) {
            lava_low_items_.push_back(at);
        }
    }
}

// Finds the lowest place to start from. Nothing says where the ground is, so the anchor player tries the
// lowest places first, while everyone waits, and the first one they can stand on is where all start.
void GameModeManager::begin_lava_start(CoopNetworkManager& net, EngineAdapter* adapter) {
    scan_lava_height(adapter);
    if (!adapter) return;
    const auto& players = net.session().network_players();
    const std::string level = play_level(net);
    lava_from_ = net.latest_player_state(net.anchor_slot()).position;
    lava_tries_.clear();
    const auto add = [&](const Vec3& at, float drop) {
        for (const Vec3& bad : lava_bad_[level]) if (distance_3d(bad, at) < 100.0f) return;
        lava_tries_.push_back({at, drop});
    };
    const auto lower = [](const auto& a, const auto& b) { return a.y < b.y; };
    const std::vector<Vec3> marked = marked_spots(level);
    const auto known = lava_start_.find(level);
    const auto stood = lava_low_stood_.find(level);
    if (!marked.empty()) {
        add(*std::min_element(marked.begin(), marked.end(), lower), 25.0f);
    } else {
        if (stood != lava_low_stood_.end() && (known == lava_start_.end() || stood->second.y < known->second.y - 100.0f)) add(stood->second, 25.0f);
        if (known != lava_start_.end()) {
            add(known->second, 25.0f);
        } else {
            for (const Vec3& item : lava_low_items_) add(Vec3{item.x, item.y - 150.0f, item.z}, 160.0f);   // they float
            std::vector<Vec3> here;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i) && net.has_player_state(i) && players[i].level_code == level) here.push_back(net.latest_player_state(i).position);
            }
            if (!here.empty()) add(*std::min_element(here.begin(), here.end(), lower), 25.0f);
        }
        std::stable_sort(lava_tries_.begin(), lava_tries_.end(), [](const LavaTry& a, const LavaTry& b) { return a.at.y < b.at.y; });
    }
    lava_try_ = 0;
    lava_scouting_ = true;
    begin_start_hold(net);
    try_lava_start(net, adapter);
}

void GameModeManager::try_lava_start(CoopNetworkManager& net, EngineAdapter* adapter) {
    lava_try_sec_ = 0.0f;
    lava_try_still_sec_ = 0.0f;
    const bool any = lava_try_ < lava_tries_.size();
    const LavaTry next = any ? lava_tries_[lava_try_] : LavaTry{lava_from_};
    net.move_player_to(net.anchor_slot(), Vec3{next.at.x, next.at.y + next.drop, next.at.z}, adapter);
}

// Everyone waits until the starting place is found, then for 3, 2, 1, GO. True until the round is on.
bool GameModeManager::hold_lava_start(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    if (lava_scouting_) {
        const std::string level = play_level(net);
        const Vec3 pos = net.latest_player_state(net.anchor_slot()).position;
        Vec3 found = lava_from_;
        if (lava_try_ < lava_tries_.size()) {
            const Vec3 at = lava_tries_[lava_try_].at;
            lava_try_sec_ += dt_seconds;
            const bool beside = std::hypot(pos.x - at.x, pos.z - at.z) < 300.0f;
            const bool fell = beside && pos.y < at.y - 600.0f;
            const bool still = beside && !fell && pos.y < at.y + 400.0f && std::fabs(pos.y - lava_try_y_) < 5.0f;
            lava_try_still_sec_ = still ? lava_try_still_sec_ + dt_seconds : 0.0f;
            lava_try_y_ = pos.y;
            if (lava_try_still_sec_ < 0.75f) {
                if (!(fell && lava_try_sec_ > 0.5f) && lava_try_sec_ < 3.0f) return true;
                lava_bad_[level].push_back(at);
                ++lava_try_;
                try_lava_start(net, adapter);
                return true;
            }
            found = pos;
        }
        lava_scouting_ = false;
        lava_start_[level] = found;
        race_start_ = found;
        race_start_known_ = true;
        lava_base_y_ = found.y;
        lava_y_ = lava_base_y_ + 55.0f;
        net.session().global_sync_table().set("lavaY", static_cast<double>(lava_y_));
    }
    if (!race_hold_) return false;
    hold_race_start(net, dt_seconds, adapter, play_level(net));
    if (!race_hold_) {
        scan_lava_height(adapter);   // the climb is measured from where everyone is now
        lava_still_sec_.fill(0.0f);
    }
    return true;
}

// Anyone who stands still somewhere has shown that players can get there.
void GameModeManager::learn_lava_height(const CoopNetworkManager& net, float dt_seconds, const std::string& level) {
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        const bool playing = mode_player(net, i) && !is_player_caught(net, i) && net.has_player_state(i) &&
                             players[i].level_code == level;
        const float y = playing ? net.latest_player_state(i).position.y : 0.0f;
        if (!playing || std::fabs(y - lava_still_y_[i]) > 10.0f) {
            lava_still_y_[i] = y;
            lava_still_sec_[i] = 0.0f;
            continue;
        }
        lava_still_sec_[i] += dt_seconds;
        if (lava_still_sec_[i] < 0.75f) continue;
        const auto [it, added] = lava_stood_y_.try_emplace(lava_height_key(net, level), y);
        if (!added) it->second = std::max(it->second, y);
        const auto [low, first] = lava_low_stood_.try_emplace(level, net.latest_player_state(i).position);
        if (!first && y < low->second.y) low->second = net.latest_player_state(i).position;
    }
}

std::string GameModeManager::lava_height_key(const CoopNetworkManager& net, const std::string& level) {
    return level + "/" + std::to_string(net.gravity_pct()) + "/" + std::to_string(net.player_speed_pct()) + "/" +
           std::to_string(net.player_scale_pct());
}

float GameModeManager::lava_top(const CoopNetworkManager& net, const std::string& level) const {
    // Collectibles float about a metre and a half up. Without any to go by, 4.6 m is a fair climb on most maps.
    float top = lava_item_known_ ? lava_item_y_ - 150.0f : lava_base_y_ + 460.0f;
    if (const auto it = lava_stood_y_.find(lava_height_key(net, level)); it != lava_stood_y_.end()) top = std::max(top, it->second - 40.0f);
    return std::max(top, lava_base_y_ + 155.0f);
}

void GameModeManager::start_floor_is_lava(CoopNetworkManager& net,
                                          EngineAdapter* adapter,
                                          const std::string& arena_level,
                                          float round_seconds) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;
    if (mode_ != GameMode::FloorIsLava) {
        round_number_ = 0;
    }
    mode_ = GameMode::FloorIsLava;
    pending_arena_reanchor_level_.clear();
    lava_round_duration_sec_ = std::max(30.0f, round_seconds);
    timer_sec_ = lava_round_duration_sec_;
    lava_active_ = false;
    lava_wave_ = 1;
    lava_phase_sec_ = settings_[LavaRest];
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
    last_published_lava_phase_ = static_cast<std::int64_t>(std::ceil(lava_phase_sec_));
    ++round_number_;

    const auto& players = net.session().network_players();
    const std::string target_lvl = arena_level.empty() ? anchor_level(net) : arena_level;

    // Anchor starting ground floor from minimum connected player altitude in arena
    bool found_y = false;
    float min_y = 0.0f;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        if (!target_lvl.empty() && players[i].level_code != target_lvl) continue;
        if (!net.has_player_state(i)) continue;
        const float py = net.latest_player_state(i).position.y;
        if (!found_y || py < min_y) {
            min_y = py;
            found_y = true;
        }
    }
    lava_base_y_ = found_y ? min_y : 0.0f;
    lava_y_ = lava_base_y_ + 55.0f;
    lava_still_sec_.fill(0.0f);
    reset_hits(net);
    // Players can knock each other in. The host's own PvP setting comes back when the round ends.
    force_friendly_fire(net, adapter);

    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string("floor_is_lava"));
    g.set("arenaLevel", target_lvl);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_timer_);
    g.set("winner", std::string(""));
    g.set("lavaActive", false);
    g.set("lavaWave", static_cast<std::int64_t>(lava_wave_));
    g.set("lavaPhaseSec", last_published_lava_phase_);
    g.set("lavaY", static_cast<double>(lava_y_));

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
    }

    capture_round_roster(net);

    gather_in_arena(net, adapter, arena_level, true);
    if (pending_arena_reanchor_level_.empty()) begin_lava_start(net, adapter);
    net.send_chat("Floor Is Lava Round #" + std::to_string(round_number_) +
                  "! Climb to high ground! Wave 1 erupts in " + std::to_string(last_published_lava_phase_) + "s!");
}

void GameModeManager::tick_floor_is_lava(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_floor_is_lava(net, adapter, play_level(net), lava_round_duration_sec_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
                g.set("timer", static_cast<std::int64_t>(0));
            }
        }
        return;
    }
    if (state != RoundState::Active) return;
    // Wait until Host arrives in warped arena before counting down Wave 1
    if (!pending_arena_reanchor_level_.empty()) return;
    if (hold_lava_start(net, dt_seconds, adapter)) return;

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }

    const std::string host_lvl = play_level(net);
    track_hits(net, dt_seconds);
    learn_lava_height(net, dt_seconds, host_lvl);
    lava_phase_sec_ -= dt_seconds;
    if (lava_phase_sec_ <= 0.0f) {
        if (!lava_active_) {
            lava_active_ = true;
            lava_phase_sec_ = settings_[LavaTime];
            g.set("lavaActive", true);
            net.send_chat("WAVE " + std::to_string(lava_wave_) + ": PSYCHIC LAVA ERUPTED! STAY OFF THE FLOOR!");
        } else {
            lava_active_ = false;
            lava_phase_sec_ = settings_[LavaRest];
            g.set("lavaActive", false);
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (!mode_player(net, i)) continue;
                if (!host_lvl.empty() && players[i].level_code != host_lvl) continue;
                auto cv = net.session().player_sync_table(i).get("isCaught");
                const bool elim = cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv);
                if (!elim) {
                    add_player_int(net, i, "score", 30);
                }
            }
            ++lava_wave_;
            const float before = lava_y_;
            // Reach the top with a quarter of the round left
            const float left = lava_top(net, host_lvl) - lava_y_;
            float rise = settings_[LavaRise];
            if (rise < 1.0f) {
                const float waves = std::floor((timer_sec_ - lava_round_duration_sec_ * 0.25f) / (settings_[LavaRest] + settings_[LavaTime]));
                rise = std::clamp(left / std::max(1.0f, waves), 20.0f, 600.0f);
            }
            lava_y_ += std::clamp(rise, 0.0f, std::max(0.0f, left));
            g.set("lavaWave", static_cast<std::int64_t>(lava_wave_));
            g.set("lavaY", static_cast<double>(lava_y_));
            net.send_chat(std::string("Wave cleared (+30 pts)! ") + (lava_y_ > before ? "Lava rises higher" : "Lava stays at its highest") + " for Wave " + std::to_string(lava_wave_) + " in " +
                          std::to_string(static_cast<int>(settings_[LavaRest])) + "s!");
        }
    }
    const std::int64_t phase_i = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(lava_phase_sec_)));
    if (phase_i != last_published_lava_phase_) {
        last_published_lava_phase_ = phase_i;
        g.set("lavaPhaseSec", phase_i);
    }

    int total_players = 0;
    int alive_count = 0;
    std::uint8_t last_alive = 0xFF;
    std::vector<std::uint8_t> fallen;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++total_players;
        // Someone still loading into the arena is still in the round.
        if (!host_lvl.empty() && players[i].level_code != host_lvl) {
            if (!is_player_caught(net, i)) {
                ++alive_count;
                last_alive = i;
            }
            continue;
        }
        auto& pst = net.session().player_sync_table(i);
        auto cv = pst.get("isCaught");
        bool elim = cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv);
        if (!elim && lava_active_ && net.has_player_state(i)) {
            const float gap = net.latest_player_state(i).position.y - lava_y_;
            float& closest = round_stats_[i].escape;
            if (gap >= 0.0f && (closest < 0.0f || gap < closest)) closest = gap;
            if (net.latest_player_state(i).position.y < lava_y_) {
                elim = true;
                fallen.push_back(i);
            }
        }
        if (!elim) {
            ++alive_count;
            last_alive = i;
        }
    }

    // If it takes everyone who was left at once, whoever got highest wins.
    if (alive_count == 0 && fallen.size() >= 2) {
        const auto height = [&](std::uint8_t i) { return net.latest_player_state(i).position.y; };
        std::sort(fallen.begin(), fallen.end(), [&](std::uint8_t a, std::uint8_t b) { return height(a) > height(b); });
        if (height(fallen[0]) - height(fallen[1]) > 5.0f) {
            last_alive = fallen[0];
            alive_count = 1;
            fallen.erase(fallen.begin());
        }
    }
    for (const std::uint8_t i : fallen) {
        net.session().player_sync_table(i).set("isCaught", true);
        const std::uint8_t pusher = knockout_credit(net, i);
        if (pusher != 0xFF) {
            add_player_int(net, pusher, "score", 40);
            add_player_int(net, pusher, "tags", 1);
            net.send_chat(players[pusher].display_name + " knocked " + players[i].display_name + " into the Psychic Lava! (+40 pts)");
        } else {
            net.send_chat(players[i].display_name + " fell into the Psychic Lava!");
        }
    }

    const bool ended_by_elim = (total_players >= 2 && alive_count <= 1) ||
                               (total_players == 1 && alive_count == 0);
    if (ended_by_elim || timer_sec_ <= 0.0f) {
        restore_friendly_fire(net, adapter);
        std::string winner_str = "SURVIVORS";
        if (alive_count == 1 && last_alive < kMaxPlayers) {
            add_player_int(net, last_alive, "score", 150);
            add_player_int(net, last_alive, "wins", 1);
            winner_str = players[last_alive].display_name;
        } else if (alive_count >= 2) {
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (!mode_player(net, i)) continue;
                if (!host_lvl.empty() && players[i].level_code != host_lvl) continue;
                auto cv = net.session().player_sync_table(i).get("isCaught");
                const bool elim = cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv);
                if (!elim) {
                    add_player_int(net, i, "score", 150);
                    add_player_int(net, i, "wins", 1);
                }
            }
            winner_str = "SURVIVORS";
        } else {
            winner_str = "PSYCHIC LAVA";
        }
        g.set("lavaActive", false);
        g.set("winner", winner_str);
        g.set("podiumSummary", build_podium_summary(net));
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("timer", static_cast<std::int64_t>(10));
        net.send_chat("Floor Is Lava Over! Winner: " + winner_str + "!");
    }
}

void GameModeManager::start_freeze_tag(CoopNetworkManager& net,
                                       EngineAdapter* adapter,
                                       const std::string& arena_level,
                                       float round_seconds) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;
    if (mode_ != GameMode::FreezeTag) {
        round_number_ = 0;
    }
    mode_ = GameMode::FreezeTag;
    pending_arena_reanchor_level_.clear();
    freeze_round_duration_sec_ = std::max(30.0f, round_seconds);
    timer_sec_ = freeze_round_duration_sec_;
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
    freeze_grace_sec_.fill(0.0f);
    freeze_lock_sec_.fill(0.0f);
    ++round_number_;

    const auto& players = net.session().network_players();
    const std::string target_lvl = arena_level.empty() ? anchor_level(net) : arena_level;
    // One Tagger can't keep up with a crowd that thaws each other, so there's at least one for every five players
    int here = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) here += mode_player(net, i) ? 1 : 0;
    const auto taggers = pick_initial_seekers(net, std::max(rules_.initial_seekers, (here + 4) / 5), round_number_ == 1);
    freeze_head_start_sec_ = kFreezeHeadStartSec;

    auto& g = net.session().global_sync_table();
    g.set("headStart", static_cast<std::int64_t>(freeze_head_start_sec_));
    g.set("gamemode", std::string("freeze_tag"));
    g.set("arenaLevel", target_lvl);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_timer_);
    g.set("winner", std::string(""));

    std::string tagger_names;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        const bool is_tagger = std::find(taggers.begin(), taggers.end(), i) != taggers.end();
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", is_tagger);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("tags", static_cast<std::int64_t>(0));
        if (is_tagger) {
            if (!tagger_names.empty()) tagger_names += ", ";
            tagger_names += players[i].display_name;
        }
    }

    gather_in_arena(net, adapter, target_lvl, true);
    net.send_chat("Psychic Freeze Tag Round #" + std::to_string(round_number_) + "! Tagger(s): " +
                  (tagger_names.empty() ? "Host" : tagger_names) + " - Runners can touch frozen allies to thaw them!");
}

void GameModeManager::tick_freeze_tag(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_freeze_tag(net, adapter, play_level(net), freeze_round_duration_sec_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
                g.set("timer", static_cast<std::int64_t>(0));
            }
        }
        return;
    }
    if (state != RoundState::Active) return;

    int connected_count = 0;
    int active_taggers = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++connected_count;
        if (is_player_seeker(net, i)) ++active_taggers;
    }
    if (connected_count < 2) {
        timer_sec_ = 0.0f;
        last_published_timer_ = 0;
        freeze_grace_sec_.fill(0.0f);
        g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
        g.set("timer", static_cast<std::int64_t>(0));
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            auto& pst = net.session().player_sync_table(i);
            pst.set("isSeeker", false);
            pst.set("isCaught", false);
        }
        net.send_chat("Freeze Tag paused: waiting for at least 2 players.");
        return;
    }
    if (active_taggers == 0) {
        const std::uint8_t promoted = pick_replacement_seeker(net);
        if (promoted < kMaxPlayers && mode_player(net, promoted)) {
            last_seeker_index_ = promoted;
            auto& pst = net.session().player_sync_table(promoted);
            pst.set("isSeeker", true);
            pst.set("isCaught", false);
            net.send_chat("Tagger disconnected! " + players[promoted].display_name + " is now the Freeze Tagger!");
        }
    }
    if (!pending_arena_reanchor_level_.empty()) return;   // still loading into the arena
    if (freeze_head_start_sec_ > 0.0f) {
        const auto before = static_cast<std::int64_t>(std::ceil(freeze_head_start_sec_));
        freeze_head_start_sec_ = std::max(0.0f, freeze_head_start_sec_ - dt_seconds);
        const auto left = static_cast<std::int64_t>(std::ceil(freeze_head_start_sec_));
        if (left != before) g.set("headStart", left);
        if (left > 0) return;
        net.send_chat("The Taggers are loose!");
    }

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }
    for (std::size_t i = 0; i < kMaxPlayers; ++i) {
        if (freeze_grace_sec_[i] > 0.0f) {
            freeze_grace_sec_[i] = std::max(0.0f, freeze_grace_sec_[i] - dt_seconds);
        }
        freeze_lock_sec_[i] = std::max(0.0f, freeze_lock_sec_[i] - dt_seconds);
    }

    const std::string host_lvl = play_level(net);
    // 1. Taggers freeze unfrozen Runners (respecting post-thaw grace shield)
    for (std::uint8_t t = 0; t < kMaxPlayers; ++t) {
        if (!mode_player(net, t) || !is_player_seeker(net, t) || !net.has_player_state(t) || knocked_down_[t]) continue;
        if (!host_lvl.empty() && players[t].level_code != host_lvl) continue;
        const Vec3& tpos = net.latest_player_state(t).position;
        for (std::uint8_t r = 0; r < kMaxPlayers; ++r) {
            if (r == t || !mode_player(net, r) || is_player_seeker(net, r) || !net.has_player_state(r)) continue;
            if (!host_lvl.empty() && players[r].level_code != host_lvl) continue;
            if (freeze_grace_sec_[r] > 0.0f) continue;
            auto& rpst = net.session().player_sync_table(r);
            auto cv = rpst.get("isCaught");
            const bool frozen = cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv);
            if (frozen) continue;
            if (distance_3d(tpos, net.latest_player_state(r).position) <= tag_radius_) {
                rpst.set("isCaught", true);
                // Otherwise two runners side by side thaw each other at once and can't be beaten.
                freeze_lock_sec_[r] = kMinFreezeSec;
                add_player_int(net, t, "tags", 1);
                add_player_int(net, t, "score", 25);
                net.send_chat(players[t].display_name + " FROZE " + players[r].display_name +
                              " (+25 pts)! Teammates can touch them to thaw!");
            }
        }
    }

    // 2. Unfrozen Runners thaw frozen teammates on contact!
    for (std::uint8_t rescuer = 0; rescuer < kMaxPlayers; ++rescuer) {
        if (!mode_player(net, rescuer) || is_player_seeker(net, rescuer) || !net.has_player_state(rescuer) || knocked_down_[rescuer]) continue;
        if (!host_lvl.empty() && players[rescuer].level_code != host_lvl) continue;
        auto rcv = net.session().player_sync_table(rescuer).get("isCaught");
        if (rcv && std::holds_alternative<bool>(*rcv) && std::get<bool>(*rcv)) continue;
        const Vec3& rpos = net.latest_player_state(rescuer).position;
        for (std::uint8_t ally = 0; ally < kMaxPlayers; ++ally) {
            if (ally == rescuer || !mode_player(net, ally) || is_player_seeker(net, ally) || !net.has_player_state(ally)) continue;
            if (!host_lvl.empty() && players[ally].level_code != host_lvl) continue;
            auto& apst = net.session().player_sync_table(ally);
            auto acv = apst.get("isCaught");
            const bool frozen = acv && std::holds_alternative<bool>(*acv) && std::get<bool>(*acv);
            if (!frozen || freeze_lock_sec_[ally] > 0.0f) continue;
            if (distance_3d(rpos, net.latest_player_state(ally).position) <= freeze_rescue_radius_) {
                apst.set("isCaught", false);
                freeze_grace_sec_[ally] = 2.5f;
                add_player_int(net, rescuer, "score", 25);
                net.send_chat(players[rescuer].display_name + " THAWED " + players[ally].display_name +
                              " (+25 pts)! 2.5s thaw shield active!");
            }
        }
    }

    int connected_runners = 0;
    int total_runners = 0;
    int unfrozen_runners = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i) || is_player_seeker(net, i)) continue;
        ++connected_runners;
        if (!host_lvl.empty() && players[i].level_code != host_lvl) continue;
        ++total_runners;
        auto cv = net.session().player_sync_table(i).get("isCaught");
        const bool frozen = cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv);
        if (!frozen) ++unfrozen_runners;
    }

    // Runners who all left the arena haven't outlasted anyone.
    if (connected_runners == 0 || (unfrozen_runners == 0 && (total_runners > 0 || timer_sec_ <= 0.0f))) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i) || !is_player_seeker(net, i)) continue;
            add_player_int(net, i, "score", 150);
            add_player_int(net, i, "wins", 1);
        }
        g.set("winner", std::string("TAGGERS"));
        g.set("podiumSummary", build_podium_summary(net));
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("timer", static_cast<std::int64_t>(10));
        net.send_chat("No runners left free! Taggers win Psychic Freeze Tag (+150 pts)!");
        return;
    }

    if (timer_sec_ <= 0.0f) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i) || is_player_seeker(net, i)) continue;
            if (!host_lvl.empty() && players[i].level_code != host_lvl) continue;
            auto cv = net.session().player_sync_table(i).get("isCaught");
            const bool frozen = cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv);
            if (!frozen) {
                add_player_int(net, i, "score", 100);
                add_player_int(net, i, "wins", 1);
            }
        }
        g.set("winner", std::string("RUNNERS"));
        g.set("podiumSummary", build_podium_summary(net));
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("timer", static_cast<std::int64_t>(10));
        net.send_chat("TIME'S UP! Unfrozen Runners win Psychic Freeze Tag (+100 pts)!");
    }
}

void GameModeManager::start_hot_potato(CoopNetworkManager& net,
                                       EngineAdapter* adapter,
                                       const std::string& arena_level,
                                       float fuse_seconds) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;
    if (mode_ != GameMode::HotPotato) {
        round_number_ = 0;
    }
    mode_ = GameMode::HotPotato;
    pending_arena_reanchor_level_.clear();
    potato_base_fuse_sec_ = std::clamp(fuse_seconds, 8.0f, 30.0f);
    potato_fuse_sec_ = potato_base_fuse_sec_;
    potato_shield_sec_ = 1.5f;
    potato_wave_ = 1;
    last_published_potato_fuse_ = static_cast<std::int64_t>(std::ceil(potato_fuse_sec_));
    last_published_timer_ = last_published_potato_fuse_;
    ++round_number_;

    const auto& players = net.session().network_players();
    const std::string target_lvl = arena_level.empty() ? anchor_level(net) : arena_level;
    const auto holders = pick_initial_seekers(net, 1, round_number_ == 1);
    potato_holder_idx_ = holders.empty() ? 0 : holders.front();

    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string("hot_potato"));
    g.set("arenaLevel", target_lvl);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_potato_fuse_);
    g.set("winner", std::string(""));
    g.set("potatoFuse", last_published_potato_fuse_);
    g.set("potatoWave", static_cast<std::int64_t>(potato_wave_));
    g.set("potatoHolder", players[potato_holder_idx_].display_name);
    g.set("potatoShield", static_cast<std::int64_t>(2));

    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", i == potato_holder_idx_);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("tags", static_cast<std::int64_t>(0));
    }

    capture_round_roster(net);

    gather_in_arena(net, adapter, arena_level, false);
    net.send_chat("Psychic Hot Potato Round #" + std::to_string(round_number_) + "! " +
                  players[potato_holder_idx_].display_name + " holds the Psychic Bomb (" +
                  std::to_string(last_published_potato_fuse_) + "s fuse) - PASS IT QUICK!");
}

void GameModeManager::tick_hot_potato(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_hot_potato(net, adapter, play_level(net), potato_base_fuse_sec_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
                g.set("timer", static_cast<std::int64_t>(0));
            }
        }
        return;
    }
    if (state != RoundState::Active) return;

    const std::string host_lvl = play_level(net);
    auto is_alive_connected = [&](std::uint8_t i) -> bool {
        if (!mode_player(net, i)) return false;
        auto cv = net.session().player_sync_table(i).get("isCaught");
        return !(cv && std::holds_alternative<bool>(*cv) && std::get<bool>(*cv));
    };
    auto is_alive_in_arena = [&](std::uint8_t i) -> bool {
        if (!is_alive_connected(i)) return false;
        if (!host_lvl.empty() && players[i].level_code != host_lvl) return false;
        return true;
    };

    int connected_count = 0;
    std::vector<std::uint8_t> alive_connected;
    std::vector<std::uint8_t> alive_in_arena;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++connected_count;
        if (is_alive_connected(i)) alive_connected.push_back(i);
        if (is_alive_in_arena(i)) alive_in_arena.push_back(i);
    }
    if (connected_count < 2) {
        potato_holder_idx_ = 0xFF;
        potato_shield_sec_ = 0.0f;
        potato_fuse_sec_ = 0.0f;
        last_published_potato_fuse_ = 0;
        last_published_cooldown_ = 0;
        last_published_timer_ = 0;
        g.set("potatoHolder", std::string(""));
        g.set("potatoShield", static_cast<std::int64_t>(0));
        g.set("potatoFuse", static_cast<std::int64_t>(0));
        g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
        g.set("timer", static_cast<std::int64_t>(0));
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            auto& pst = net.session().player_sync_table(i);
            pst.set("isSeeker", false);
            pst.set("isCaught", false);
        }
        net.send_chat("Hot Potato paused: waiting for at least 2 players.");
        return;
    }
    if (alive_connected.size() <= 1) {
        std::string winner_str = "PSYCHIC BOMB";
        if (alive_connected.size() == 1) {
            const std::uint8_t wi = alive_connected.front();
            add_player_int(net, wi, "score", 150);
            add_player_int(net, wi, "wins", 1);
            winner_str = players[wi].display_name;
        }
        potato_holder_idx_ = 0xFF;
        potato_shield_sec_ = 0.0f;
        potato_fuse_sec_ = 0.0f;
        last_published_potato_fuse_ = 0;
        last_published_cooldown_ = 0;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            net.session().player_sync_table(i).set("isSeeker", false);
        }
        g.set("potatoHolder", std::string(""));
        g.set("potatoShield", static_cast<std::int64_t>(0));
        g.set("potatoFuse", static_cast<std::int64_t>(0));
        g.set("winner", winner_str);
        g.set("podiumSummary", build_podium_summary(net));
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        timer_sec_ = 10.0f;
        last_published_timer_ = 10;
        g.set("timer", static_cast<std::int64_t>(10));
        net.send_chat("Psychic Hot Potato Over! Winner: " + winner_str +
                          (winner_str == "PSYCHIC BOMB" ? "!" : " (+150 pts)!"));
        return;
    }
    if (alive_in_arena.size() < 2) {
        // Wait while warping players finish loading into the arena before ticking the bomb fuse
        return;
    }

    // If bomb holder disconnected or left arena, assign bomb to next alive player
    if (potato_holder_idx_ >= kMaxPlayers || !is_alive_in_arena(potato_holder_idx_)) {
        potato_holder_idx_ = alive_in_arena[round_rng_() % alive_in_arena.size()];
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            net.session().player_sync_table(i).set("isSeeker", i == potato_holder_idx_);
        }
        if (potato_holder_idx_ < kMaxPlayers) {
            potato_fuse_sec_ = std::max(potato_fuse_sec_, 5.0f);
            potato_shield_sec_ = 1.0f;
            g.set("potatoHolder", players[potato_holder_idx_].display_name);
            net.send_chat("HOT POTATO reassigned to " + players[potato_holder_idx_].display_name + " (5s grace)!");
        }
    }

    if (potato_shield_sec_ > 0.0f) {
        potato_shield_sec_ = std::max(0.0f, potato_shield_sec_ - dt_seconds);
    }
    const std::int64_t sh_i = static_cast<std::int64_t>(std::ceil(potato_shield_sec_));
    if (sh_i != last_published_cooldown_) {
        last_published_cooldown_ = sh_i;
        g.set("potatoShield", sh_i);
    }

    // Pass bomb on contact after shield expires
    if (potato_holder_idx_ < kMaxPlayers && potato_shield_sec_ <= 0.0f && net.has_player_state(potato_holder_idx_)) {
        const Vec3& hpos = net.latest_player_state(potato_holder_idx_).position;
        const std::uint8_t i = nearest_player(net, hpos, potato_pass_radius_, [&](std::uint8_t p) {
            return p != potato_holder_idx_ && is_alive_in_arena(p);
        });
        {
            if (i < kMaxPlayers) {
                const std::uint8_t old_h = potato_holder_idx_;
                potato_holder_idx_ = i;
                potato_shield_sec_ = 1.5f;
                net.session().player_sync_table(old_h).set("isSeeker", false);
                net.session().player_sync_table(i).set("isSeeker", true);
                add_player_int(net, old_h, "tags", 1);
                add_player_int(net, old_h, "score", 20);
                g.set("potatoHolder", players[i].display_name);
                net.send_chat(players[old_h].display_name + " passed the Psychic Bomb to " +
                              players[i].display_name + " (+20 pts)!");
            }
        }
    }

    // Tick bomb fuse
    potato_fuse_sec_ = std::max(0.0f, potato_fuse_sec_ - dt_seconds);
    const std::int64_t fuse_i = static_cast<std::int64_t>(std::ceil(potato_fuse_sec_));
    if (fuse_i != last_published_potato_fuse_) {
        last_published_potato_fuse_ = fuse_i;
        last_published_timer_ = fuse_i;
        g.set("potatoFuse", fuse_i);
        g.set("timer", fuse_i);
    }

    if (potato_fuse_sec_ <= 0.0f) {
        if (potato_holder_idx_ < kMaxPlayers && mode_player(net, potato_holder_idx_)) {
            auto& hpst = net.session().player_sync_table(potato_holder_idx_);
            hpst.set("isSeeker", false);
            hpst.set("isCaught", true);
            net.send_chat("BOOM!! " + players[potato_holder_idx_].display_name + " detonated!");
        }
        // Someone still loading into the arena is still in the round.
        std::vector<std::uint8_t> survivors;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!is_alive_connected(i)) continue;
            if (is_alive_in_arena(i)) add_player_int(net, i, "score", 30);
            survivors.push_back(i);
        }
        if (survivors.size() <= 1) {
            std::string winner_str = "PSYCHIC BOMB";
            if (survivors.size() == 1) {
                const std::uint8_t wi = survivors.front();
                add_player_int(net, wi, "score", 150);
                add_player_int(net, wi, "wins", 1);
                award_merit(net, wi, MeritId::Untouchable);
                winner_str = players[wi].display_name;
            }
            potato_holder_idx_ = 0xFF;
            potato_shield_sec_ = 0.0f;
            potato_fuse_sec_ = 0.0f;
            last_published_potato_fuse_ = 0;
            last_published_cooldown_ = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (!mode_player(net, i)) continue;
                net.session().player_sync_table(i).set("isSeeker", false);
            }
            g.set("potatoHolder", std::string(""));
            g.set("potatoShield", static_cast<std::int64_t>(0));
            g.set("potatoFuse", static_cast<std::int64_t>(0));
            g.set("winner", winner_str);
            g.set("podiumSummary", build_podium_summary(net));
            g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
            timer_sec_ = 10.0f;
            last_published_timer_ = 10;
            g.set("timer", static_cast<std::int64_t>(10));
            net.send_chat("Psychic Hot Potato Over! Winner: " + winner_str +
                          (winner_str == "PSYCHIC BOMB" ? "!" : " (+150 pts)!"));
            return;
        }
        // Start next bomb wave with shorter fuse!
        ++potato_wave_;
        potato_fuse_sec_ = std::max(8.0f, potato_base_fuse_sec_ - static_cast<float>(potato_wave_ - 1) * settings_[PotatoShrink]);
        potato_shield_sec_ = 1.5f;
        potato_holder_idx_ = survivors[round_rng_() % survivors.size()];
        net.session().player_sync_table(potato_holder_idx_).set("isSeeker", true);
        last_published_potato_fuse_ = static_cast<std::int64_t>(std::ceil(potato_fuse_sec_));
        last_published_timer_ = last_published_potato_fuse_;
        g.set("potatoWave", static_cast<std::int64_t>(potato_wave_));
        g.set("potatoFuse", last_published_potato_fuse_);
        g.set("timer", last_published_potato_fuse_);
        g.set("potatoHolder", players[potato_holder_idx_].display_name);
        net.send_chat("Wave " + std::to_string(potato_wave_) + " (+30 pts to survivors)! " +
                      players[potato_holder_idx_].display_name + " got the new Psychic Bomb (" +
                      std::to_string(last_published_potato_fuse_) + "s fuse)!");
    }
}

namespace {
struct ChaosMutator {
    const char* name;
    const char* about;
    int gravity, speed, scale;   // percent
    bool collision, friendly_fire, one_hit;
};
constexpr std::array<ChaosMutator, GameModeManager::kChaosCount> kChaos = {{
    {"MOON GIANTS", "50% Gravity + 160% Giant", 50, 100, 160, false, false, false},
    {"TINY TURBO", "55% Tiny + 165% Turbo Speed", 100, 165, 55, false, false, false},
    {"HEAVY BRAWLERS", "150% Gravity + Collision + PvP", 150, 100, 125, true, true, false},
    {"GLASS CANNON", "150% Turbo + One-Hit KO!", 100, 150, 100, false, false, true},
    {"PSYCHIC ANARCHY", "75% Low-G + 135% Big + 135% Spd + PvP", 75, 135, 135, true, true, false},
    {"TURBO", "150% Speed", 100, 150, 100, false, false, false},
    {"ONE-HIT KO", "One hit knocks you out", 100, 100, 100, false, false, true},
    {"BUMPER BRAWL", "Collision + PvP", 100, 100, 100, true, true, false},
}};
}  // namespace

void GameModeManager::clear_chaos_mutator(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) return;
    if (last_chaos_mutator_ == 0 && !chaos_restore_valid_) {
        // Nothing to undo, so the host's settings stay as they are.
        net.session().global_sync_table().set("chaosMutator", std::string(""));
        if (adapter) adapter->show_hud_message("[multiplayer] No Chaos Mutator is on.");
        return;
    }
    // Put back what the host had before the first mutator, not hard-coded defaults.
    const ChaosRestorePoint r = chaos_restore_valid_ ? chaos_restore_ : ChaosRestorePoint{};
    chaos_restore_valid_ = false;
    last_chaos_mutator_ = 0;
    second_chaos_mutator_ = 0;
    net.set_physics_modifiers(r.gravity_pct, r.speed_pct, adapter);
    net.set_player_scale_pct(r.scale_pct, adapter);
    net.set_player_collision(r.collision, adapter);
    net.set_friendly_fire(r.friendly_fire, adapter);
    net.set_one_hit_ko(r.one_hit_ko, adapter);
    net.session().global_sync_table().set("chaosMutator", std::string(""));
    net.send_chat("Chaos Mutators OFF - physics, scale and combat rules are back to the host's settings.");
}

void GameModeManager::apply_chaos_mutator(CoopNetworkManager& net, EngineAdapter* adapter, int mutator_idx, int second) {
    if (net.role() != NetworkRole::Host) return;
    int chosen = mutator_idx;
    if (chosen < 0) chosen = (last_chaos_mutator_ % kChaosCount) + 1;   // the next one, never the same twice
    chosen = std::clamp(chosen, 0, kChaosCount);
    if (!chaos_can_stack(chosen, second)) second = 0;
    // Some modes turn PvP on for the round and restore it afterwards.
    // A mutator changing PvP mid-round would end the round with the wrong setting.
    if (round_in_progress(net) && ff_override_active_) {
        if (adapter) adapter->show_hud_message("[multiplayer] Chaos mutators can change after this round ends.");
        return;
    }
    if (chosen != 0 && last_chaos_mutator_ == 0 && !chaos_restore_valid_) {
        chaos_restore_ = ChaosRestorePoint{
            net.gravity_pct(), net.player_speed_pct(), net.player_scale_pct(),
            net.player_collision(), net.friendly_fire(), net.one_hit_ko(),
        };
        chaos_restore_valid_ = true;
    }
    if (chosen == 0) {
        clear_chaos_mutator(net, adapter);
        return;
    }
    last_chaos_mutator_ = chosen;
    second_chaos_mutator_ = second;
    ChaosMutator rules = kChaos[static_cast<std::size_t>(chosen - 1)];
    std::string label = std::string(rules.name) + " (" + rules.about + ")";
    if (second > 0) {
        const ChaosMutator& more = kChaos[static_cast<std::size_t>(second - 1)];
        label = std::string(rules.name) + " + " + more.name + " (" + rules.about + " + " + more.about + ")";
        if (more.gravity != 100) rules.gravity = more.gravity;
        if (more.speed != 100) rules.speed = more.speed;
        if (more.scale != 100) rules.scale = more.scale;
        rules.collision |= more.collision;
        rules.friendly_fire |= more.friendly_fire;
        rules.one_hit |= more.one_hit;
    }
    net.set_physics_modifiers(rules.gravity, rules.speed, adapter);
    net.set_player_scale_pct(rules.scale, adapter);
    net.set_player_collision(rules.collision, adapter);
    net.set_friendly_fire(rules.friendly_fire, adapter);
    net.set_one_hit_ko(rules.one_hit, adapter);
    net.session().global_sync_table().set("chaosMutator", label);
    if (adapter) {
        adapter->play_sound_cue("GoalAppear");
        adapter->show_hud_message("[multiplayer] CHAOS MUTATOR: " + label);
    }
    net.send_chat("CHAOS MUTATOR ACTIVE: " + label + " (/chaos off to reset)");
}

const char* GameModeManager::chaos_name(int mutator_idx) {
    return mutator_idx >= 1 && mutator_idx <= kChaosCount ? kChaos[static_cast<std::size_t>(mutator_idx - 1)].name : "NORMAL RULES";
}

// Two stack when they don't set the same thing, and each adds something
bool GameModeManager::chaos_can_stack(int a, int b) {
    if (a < 1 || b < 1 || a > kChaosCount || b > kChaosCount || a == b) return false;
    const ChaosMutator& x = kChaos[static_cast<std::size_t>(a - 1)];
    const ChaosMutator& y = kChaos[static_cast<std::size_t>(b - 1)];
    return (x.gravity == 100 || y.gravity == 100) && (x.speed == 100 || y.speed == 100) && (x.scale == 100 || y.scale == 100) &&
           !(x.collision && y.collision) && !(x.friendly_fire && y.friendly_fire) && !(x.one_hit && y.one_hit);
}

void GameModeManager::set_chaos_vote(CoopNetworkManager& net, bool on) {
    if (net.role() != NetworkRole::Host) return;
    chaos_vote_ = on;
    net.session().global_sync_table().set("chaosVote", on);
    net.send_chat(on ? "Chaos vote ON: after each round, everyone picks the next round's silly rules."
                     : "Chaos vote OFF.");
    if (on && round_state(net) == RoundState::Ended) open_chaos_vote(net);
}

void GameModeManager::open_chaos_vote(CoopNetworkManager& net) {
    std::vector<int> deck;
    for (int i = 1; i <= kChaosCount; ++i) if (i != last_chaos_mutator_) deck.push_back(i);
    std::shuffle(deck.begin(), deck.end(), round_rng_);
    chaos_vote_options_ = {{deck[0], 0}, {deck[1], 0}};
    for (std::size_t a = 0; a < deck.size() && chaos_vote_options_.size() < 3; ++a) {
        for (std::size_t b = a + 1; b < deck.size(); ++b) {
            if (!chaos_can_stack(deck[a], deck[b])) continue;
            chaos_vote_options_.push_back({deck[a], deck[b]});
            break;
        }
    }
    ++chaos_vote_id_;
    std::string list, chat;
    for (std::size_t i = 0; i < chaos_vote_options_.size(); ++i) {
        const auto [a, b] = chaos_vote_options_[i];
        const std::string name = std::string(chaos_name(a)) + (b ? std::string(" + ") + chaos_name(b) : std::string());
        list += (list.empty() ? "" : "|") + name;
        chat += (chat.empty() ? "" : ", ") + std::to_string(i + 1) + " " + name;
    }
    auto& g = net.session().global_sync_table();
    g.set("chaosVoteId", chaos_vote_id_);
    g.set("chaosVoteOptions", list);
    net.send_chat("Pick the next round's chaos with /pick or the F2 menu: " + chat + ", 0 NORMAL RULES.");
}

std::vector<GameModeManager::ChaosChoice> GameModeManager::chaos_choices(const CoopNetworkManager& net) {
    std::vector<ChaosChoice> out;
    const auto& g = net.session().global_sync_table();
    const auto v = g.get("chaosVoteOptions");
    if (!v || !std::holds_alternative<std::string>(*v) || std::get<std::string>(*v).empty()) return out;
    out.push_back({"NORMAL RULES", 0});
    std::istringstream list(std::get<std::string>(*v));
    for (std::string name; out.size() < 4 && std::getline(list, name, '|');) out.push_back({name, 0});
    const auto id = g.get("chaosVoteId");
    const std::string mine = std::to_string(id && std::holds_alternative<std::int64_t>(*id) ? std::get<std::int64_t>(*id) : 0) + ":";
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        const auto pick = net.session().player_sync_table(i).get("chaosPick");
        if (!pick || !std::holds_alternative<std::string>(*pick)) continue;
        const std::string& text = std::get<std::string>(*pick);
        if (text.size() != mine.size() + 1 || text.rfind(mine, 0) != 0) continue;
        const std::size_t n = static_cast<std::size_t>(text.back() - '0');
        if (n < out.size()) ++out[n].votes;
    }
    return out;
}

void GameModeManager::pick_chaos_choice(CoopNetworkManager& net, int choice) {
    const auto id = net.session().global_sync_table().get("chaosVoteId");
    if (!id || !std::holds_alternative<std::int64_t>(*id) || choice < 0 || choice > 9) return;
    net.session().player_sync_table(net.local_global_index())
        .set("chaosPick", std::to_string(std::get<std::int64_t>(*id)) + ":" + std::to_string(choice));
}

bool GameModeManager::close_chaos_vote(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (chaos_vote_options_.empty()) return false;
    const auto options = chaos_vote_options_;
    const auto choices = chaos_choices(net);
    chaos_vote_options_.clear();
    net.session().global_sync_table().set("chaosVoteOptions", std::string(""));
    int most = 0;
    std::vector<std::size_t> winners;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        if (choices[i].votes > most) { most = choices[i].votes; winners.clear(); }
        if (most > 0 && choices[i].votes == most) winners.push_back(i);
    }
    if (winners.empty()) return false;
    const std::size_t won = winners[round_rng_() % winners.size()];
    net.send_chat("Chaos vote: " + choices[won].name + " it is" + (winners.size() > 1 ? ", after a tie." : "."));
    if (won > 0 && won <= options.size()) apply_chaos_mutator(net, adapter, options[won - 1].first, options[won - 1].second);
    else if (last_chaos_mutator_ != 0) clear_chaos_mutator(net, adapter);
    return true;
}

GameMode GameModeManager::pick_random_party_mode(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) return current_mode(net);
    static constexpr GameMode kPartyModes[] = {
        GameMode::HideAndSeek,
        GameMode::FigmentHunt,
        GameMode::KingOfTheMind,
        GameMode::MentalRace,
        GameMode::BossRush,
        GameMode::PsychicCrown,
        GameMode::FloorIsLava,
        GameMode::FreezeTag,
        GameMode::HotPotato,
        GameMode::BattleRoyale,
        GameMode::CaptureBrain,
    };
    const GameMode cur = current_mode(net);
    // Deal from a shuffled deck, so every mode comes up once before any repeats.
    if (party_deck_.empty()) {
        party_deck_.assign(std::begin(kPartyModes), std::end(kPartyModes));
        std::shuffle(party_deck_.begin(), party_deck_.end(), round_rng_);
    }
    if (party_deck_.back() == cur && party_deck_.size() > 1) std::swap(party_deck_.back(), party_deck_.front());
    GameMode next = party_deck_.back();
    party_deck_.pop_back();
    if (next == cur) next = (cur == GameMode::HotPotato) ? GameMode::HideAndSeek : GameMode::HotPotato;
    set_mode(net, next, adapter);
    if (adapter) adapter->play_sound_cue("GoalAppear");
    net.send_chat("Random Party Mode rolled! Press F10 to start!");
    return next;
}

void GameModeManager::set_party_playlist(CoopNetworkManager& net,
                                         EngineAdapter* adapter,
                                         bool enabled,
                                         bool with_chaos) {
    if (net.role() != NetworkRole::Host) return;
    playlist_enabled_ = enabled;
    const GameMode mode = current_mode(net);
    playlist_leaves_hangout_ = enabled && mode == GameMode::FreeRoam;
    if (playlist_leaves_hangout_) auto_start_held_ = false;
    playlist_chaos_ = enabled && with_chaos;
    auto& g = net.session().global_sync_table();
    if (!playlist_enabled_) {
        g.set("playlistMode", std::string(""));
        net.send_chat("Party Playlist OFF - modes will stay fixed between rounds.");
        if (adapter) adapter->play_sound_cue("MenuCancel");
        return;
    }
    const std::string tag = playlist_chaos_ ? "CHAOS" : "ON";
    g.set("playlistMode", tag);
    if (adapter) adapter->play_sound_cue("GoalAppear");
    net.send_chat(playlist_chaos_
                      ? "PARTY PLAYLIST: CHAOS ON! Auto-rotating party modes + fresh Chaos Mutators every round! (/nextmode to skip)"
                      : "PARTY PLAYLIST: ON! Auto-rotating through every party mode after each round! (/nextmode to skip)");
    // Leaving the story is the host's call
    if (mode == GameMode::Coop) net.send_chat("The playlist waits while you play Co-op. Use /nextmode to start it.");
}

std::vector<std::string> GameModeManager::playlist_modes() const {
    // Not Scavenger Hunt, which can take twenty minutes
    static constexpr GameMode kPlaylistModes[] = {
        GameMode::HideAndSeek,
        GameMode::FigmentHunt,
        GameMode::KingOfTheMind,
        GameMode::MentalRace,
        GameMode::PsychicCrown,
        GameMode::FloorIsLava,
        GameMode::FreezeTag,
        GameMode::HotPotato,
        GameMode::BattleRoyale,
        GameMode::CaptureBrain,
        GameMode::BossRush,
    };
    std::vector<std::string> out;
    for (const GameMode mode : kPlaylistModes) out.push_back(builtin_modes()[static_cast<std::size_t>(mode)].id);
    for (const auto& mode : custom_modes_) {
        if (mode.round_sec > 0.0f) out.push_back(mode.id);
    }
    return out;
}

void GameModeManager::set_playlist_share(CoopNetworkManager& net, EngineAdapter* adapter, const std::string& name, int share) {
    const std::string id = resolve_mode(net, name);
    const auto modes = playlist_modes();
    if (id.empty() || std::find(modes.begin(), modes.end(), id) == modes.end()) {
        if (adapter) adapter->show_hud_message("[multiplayer] Usage: /playlist skip or /playlist twice <hideseek|hunt|koth|race|bossrush|crown|lava|freeze|potato|br|brain>, or a mod's mode with a time limit");
        return;
    }
    // Mods' modes don't count: they can need more players than there are, or go away with their mod
    const auto is_mod = [](const std::string& m) { return m.rfind("mod_", 0) == 0; };
    const auto left = std::count_if(modes.begin(), modes.end(),
                                    [&](const std::string& m) { return !is_mod(m) && playlist_skipped_.count(m) == 0; });
    if (share <= 0 && !is_mod(id) && playlist_skipped_.count(id) == 0 && left <= 2) {
        if (adapter) adapter->show_hud_message("[multiplayer] The playlist needs at least two built-in modes.");
        return;
    }
    std::string label = name;
    for (const auto& m : list_modes(net)) if (m.id == id) label = m.name;
    playlist_skipped_.erase(id);
    playlist_doubled_.erase(id);
    if (share <= 0) playlist_skipped_.insert(id);
    if (share >= 2) playlist_doubled_.insert(id);
    net.send_chat("Party Playlist: " + label + (share <= 0 ? " is out." : share == 1 ? " is in." : " comes up twice as often."));
}

GameMode GameModeManager::advance_playlist_mode(CoopNetworkManager& net,
                                                EngineAdapter* adapter,
                                                bool auto_start) {
    if (net.role() != NetworkRole::Host) return current_mode(net);
    auto modes = playlist_modes();
    const std::size_t once = modes.size();
    for (std::size_t i = 0; i < once; ++i) if (playlist_doubled_.count(modes[i])) modes.push_back(modes[i]);
    int players = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) if (mode_player(net, i)) ++players;
    // A mod's mode that can't start would leave the playlist waiting on it
    const auto can_start = [&](const std::string& id) {
        for (const auto& m : custom_modes_) if (m.id == id) return !auto_start || players >= m.min_players;
        return true;
    };
    const GameMode cur = current_mode(net);
    const std::string cur_id = cur == GameMode::Custom ? custom_id_ : builtin_modes()[static_cast<std::size_t>(cur)].id;
    std::string next_id = cur_id;   // stays on this mode only when every other one is skipped
    for (std::size_t tried = 0; tried < modes.size() && next_id == cur_id; ++tried) {
        const std::string& candidate = modes[playlist_cursor_ % modes.size()];
        playlist_cursor_ = (playlist_cursor_ + 1) % modes.size();
        if (playlist_skipped_.count(candidate) == 0 && can_start(candidate)) next_id = candidate;
    }
    const auto builtin = mode_from_name(next_id);
    if (!builtin) custom_id_ = next_id;
    set_mode(net, builtin.value_or(GameMode::Custom), adapter);
    const GameMode next = mode_;
    if (next == GameMode::BossRush) {   // a boss fight keeps the host's own rules
        chaos_vote_options_.clear();
        net.session().global_sync_table().set("chaosVoteOptions", std::string(""));
    } else if (!close_chaos_vote(net, adapter) && playlist_chaos_) {
        apply_chaos_mutator(net, adapter, -1);
    }
    if (auto_start) {
        start_active_mode_round(net, adapter);
    } else if (adapter) {
        adapter->play_sound_cue("GoalAppear");
    }
    return next;
}

void GameModeManager::apply_vote_result(CoopNetworkManager& net, EngineAdapter* adapter,
                                        const std::string& kind, const std::string& target) {
    if (kind == "world") {
        if (net.story_waiting()) {
            net.send_chat("World warp vote skipped: everyone is waiting here for the story to start.");
        } else if (net.is_coop_gated() || net.is_teleport_blocked_by_mode()) {
            net.send_chat("World warp vote skipped: warps are locked during active rounds or gated Co-op.");
        } else {
            net.broadcast_warp(target, adapter);
        }
    } else if (kind == "mode") {
        handle_chat_command(net, adapter, "/mode " + target);
    } else if (kind == "rule") {
        if (target == "pvp") {
            net.set_friendly_fire(!net.friendly_fire(), adapter);
        } else if (target == "lowgrav") {
            const int next_grav = (net.gravity_pct() == 50) ? 100 : 50;
            net.set_physics_modifiers(next_grav, net.player_speed_pct(), adapter);
        } else if (target == "turbo") {
            const int next_spd = (net.player_speed_pct() == 150) ? 100 : 150;
            net.set_physics_modifiers(net.gravity_pct(), next_spd, adapter);
        } else if (target == "onehit") {
            net.set_one_hit_ko(!net.one_hit_ko(), adapter);
        } else if (target == "portal") {
            net.set_hub_warp_portal(!net.hub_warp_portal(), adapter);
        } else if (target == "freeroam") {
            net.set_free_roam_override(!net.free_roam_override(), adapter);
        } else if (target == "collision") {
            net.set_player_collision(!net.player_collision(), adapter);
        }
    }
}

void GameModeManager::tick_lobby_vote(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) return;
    if (!held_vote_kind_.empty() && !round_in_progress(net)) {
        const std::string kind = held_vote_kind_;
        const std::string target = held_vote_target_;
        held_vote_kind_.clear();
        held_vote_target_.clear();
        apply_vote_result(net, adapter, kind, target);
    }
    const auto& players = net.session().network_players();
    auto& g = net.session().global_sync_table();

    for (std::size_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) {
            last_seen_vote_req_[i].clear();
            vote_propose_cd_sec_[i] = 0.0f;
            continue;
        }
        if (vote_propose_cd_sec_[i] > 0.0f) {
            vote_propose_cd_sec_[i] = std::max(0.0f, vote_propose_cd_sec_[i] - dt_seconds);
        }
    }

    vote_refused_note_sec_ = std::max(0.0f, vote_refused_note_sec_ - dt_seconds);

    // 1. Check for new vote proposals when no vote is currently active
    if (!vote_active_) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            auto rv = net.session().player_sync_table(i).get("voteReq");
            if (!rv || !std::holds_alternative<std::string>(*rv)) continue;
            const std::string& req = std::get<std::string>(*rv);
            if (req.empty() || req == last_seen_vote_req_[i]) continue;
            last_seen_vote_req_[i] = req;
            if (vote_propose_cd_sec_[i] > 0.0f) continue;

            const std::size_t c1 = req.find(':');
            const std::size_t c2 = (c1 != std::string::npos) ? req.find(':', c1 + 1) : std::string::npos;
            if (c1 == std::string::npos || c2 == std::string::npos) continue;
            const std::string kind = req.substr(0, c1);
            const std::string tgt = req.substr(c1 + 1, c2 - c1 - 1);
            // Changing the mode or the rules mid-round would abort or unbalance it.
            if ((kind == "mode" || kind == "rule") && round_in_progress(net)) {
                if (vote_refused_note_sec_ <= 0.0f) {   // asking again and again must not flood the chat
                    vote_refused_note_sec_ = 10.0f;
                    net.send_chat("Votes to change the mode or rules can start once this round ends.");
                }
                continue;
            }
            if (kind == "world") {
                if (net.is_coop_gated() || net.is_teleport_blocked_by_mode()) continue;
                auto resolved = WorldRegistry::resolve_level_code(tgt);
                if (!resolved) continue;
                vote_kind_ = "world";
                vote_target_ = *resolved;
                vote_label_ = "Warp to " + WorldRegistry::short_label(*resolved);
            } else if (kind == "mode") {
                const std::string id = resolve_mode(net, tgt);
                if (id.empty()) continue;
                vote_kind_ = "mode";
                vote_target_ = id;
                vote_label_ = "Play " + id;
                for (const auto& m : list_modes(net)) if (m.id == id) vote_label_ = "Play " + m.name;
            } else if (kind == "rule") {
                const std::string low = to_lower_ascii(tgt);
                if (low == "pvp") {
                    vote_label_ = std::string("Toggle PvP / Friendly Fire ") + (net.friendly_fire() ? "OFF" : "ON");
                } else if (low == "lowgrav") {
                    vote_label_ = std::string("Toggle Low Gravity ") + (net.gravity_pct() == 50 ? "OFF" : "ON");
                } else if (low == "turbo") {
                    vote_label_ = std::string("Toggle Turbo Speed ") + (net.player_speed_pct() == 150 ? "OFF" : "ON");
                } else if (low == "onehit") {
                    vote_label_ = std::string("Toggle One-Hit KO ") + (net.one_hit_ko() ? "OFF" : "ON");
                } else if (low == "portal") {
                    vote_label_ = std::string("Toggle Hub Warp Portal ") + (net.hub_warp_portal() ? "OFF" : "ON");
                } else if (low == "freeroam") {
                    vote_label_ = std::string("Toggle Free-Roam Override ") + (net.free_roam_override() ? "OFF" : "ON");
                } else if (low == "collision") {
                    vote_label_ = std::string("Toggle Player Collision ") + (net.player_collision() ? "OFF" : "ON");
                } else {
                    continue;
                }
                vote_kind_ = "rule";
                vote_target_ = low;
            } else {
                continue;
            }
            vote_propose_cd_sec_[i] = 20.0f;
            vote_active_ = true;
            ++vote_id_;
            vote_proposer_ = i;
            vote_remaining_sec_ = 20.0f;
            last_published_vote_sec_ = 20;
            g.set("voteActive", true);
            g.set("voteId", vote_id_);
            g.set("voteLabel", vote_label_);
            g.set("voteSec", static_cast<std::int64_t>(20));
            g.set("voteYes", static_cast<std::int64_t>(1));
            net.send_chat("VOTE STARTED by " + players[i].display_name + ": " + vote_label_ +
                          " (Type /yes or /no - 20s)");
            if (adapter) adapter->play_sound_cue("MenuPopup");
            break;
        }
    }

    if (!vote_active_) return;

    // 2. Tally connected votes
    int connected_cnt = 0;
    int yes_cnt = 0;
    int no_cnt = 0;
    const std::string y_tag = "Y:" + std::to_string(vote_id_);
    const std::string n_tag = "N:" + std::to_string(vote_id_);
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++connected_cnt;
        auto cv = net.session().player_sync_table(i).get("voteChoice");
        const std::string cstr = (cv && std::holds_alternative<std::string>(*cv)) ? std::get<std::string>(*cv) : "";
        if (cstr == y_tag) {
            ++yes_cnt;
        } else if (cstr == n_tag) {
            ++no_cnt;
        } else if (i == vote_proposer_) {
            ++yes_cnt;
        }
    }
    const int needed = (connected_cnt / 2) + 1;
    g.set("voteYes", static_cast<std::int64_t>(yes_cnt));
    g.set("voteNeeded", static_cast<std::int64_t>(needed));

    vote_remaining_sec_ = std::max(0.0f, vote_remaining_sec_ - dt_seconds);
    const std::int64_t vsec = static_cast<std::int64_t>(std::ceil(vote_remaining_sec_));
    if (vsec != last_published_vote_sec_) {
        last_published_vote_sec_ = vsec;
        g.set("voteSec", vsec);
    }

    if (yes_cnt >= needed) {
        const std::string lbl = vote_label_;
        const std::string knd = vote_kind_;
        const std::string tgt = vote_target_;
        vote_active_ = false;
        g.set("voteActive", false);
        net.send_chat("VOTE PASSED (" + std::to_string(yes_cnt) + "/" + std::to_string(connected_cnt) + "): " + lbl + "!");
        if (adapter) adapter->play_sound_cue("GoalAppear");
        if ((knd == "mode" || knd == "rule") && round_in_progress(net)) {
            held_vote_kind_ = knd;
            held_vote_target_ = tgt;
            net.send_chat("Vote passed during the round: it applies when this round ends.");
        } else {
            apply_vote_result(net, adapter, knd, tgt);
        }
        return;
    }

    const int undecided = connected_cnt - yes_cnt - no_cnt;
    if (vote_remaining_sec_ <= 0.0f || (yes_cnt + undecided) < needed) {
        const std::string lbl = vote_label_;
        vote_active_ = false;
        g.set("voteActive", false);
        net.send_chat("VOTE FAILED: " + lbl + " (" + std::to_string(yes_cnt) + " YES / " + std::to_string(no_cnt) + " NO).");
    }
}

void GameModeManager::tick_psychic_duel(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host) return;
    const auto& players = net.session().network_players();
    auto& g = net.session().global_sync_table();

    for (std::size_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) {
            last_seen_duel_req_[i].clear();
            duel_cd_sec_[i] = 0.0f;
            continue;
        }
        if (duel_cd_sec_[i] > 0.0f) {
            duel_cd_sec_[i] = std::max(0.0f, duel_cd_sec_[i] - dt_seconds);
        }
    }

    auto end_duel_clean = [&](bool restore_ff) {
        if (restore_ff) {
            net.set_friendly_fire(duel_saved_ff_, adapter);
        }
        duel_state_ = 0;
        duel_p1_ = 0xFF;
        duel_p2_ = 0xFF;
        duel_level_.clear();
        duel_remaining_sec_ = 0.0f;
        last_published_duel_sec_ = -1;
        g.set("duelState", static_cast<std::int64_t>(0));
        g.set("duelSec", static_cast<std::int64_t>(0));
    };

    const RoundState rs = round_state(net);
    const bool duel_blocked = net.is_teleport_blocked_by_mode() ||
                              (mode_ != GameMode::Coop && (rs == RoundState::Active || rs == RoundState::Hiding));
    if (duel_state_ != 0 && duel_blocked) {
        const bool was_active = (duel_state_ == 2);
        end_duel_clean(was_active);
        return;
    }

    if (duel_state_ == 0 && !duel_blocked) {
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i)) continue;
            auto rv = net.session().player_sync_table(i).get("duelReq");
            if (!rv || !std::holds_alternative<std::string>(*rv)) continue;
            const std::string& req = std::get<std::string>(*rv);
            if (req.empty() || req == last_seen_duel_req_[i]) continue;
            last_seen_duel_req_[i] = req;
            if (duel_cd_sec_[i] > 0.0f) continue;

            const std::size_t sep = req.find(':');
            if (sep == std::string::npos || sep == 0 || sep > 2) continue;
            bool all_digits = true;
            for (std::size_t k = 0; k < sep; ++k) {
                if (req[k] < '0' || req[k] > '9') { all_digits = false; break; }
            }
            if (!all_digits) continue;
            const int tgt = std::atoi(req.substr(0, sep).c_str());
            if (tgt < 0 || tgt >= static_cast<int>(kMaxPlayers) || static_cast<std::uint8_t>(tgt) == i) continue;
            const std::uint8_t p2 = static_cast<std::uint8_t>(tgt);
            if (!mode_player(net, p2)) continue;
            if (!players[i].level_code.empty() && !players[p2].level_code.empty() &&
                players[i].level_code != players[p2].level_code) {
                continue;
            }

            duel_cd_sec_[i] = 15.0f;
            duel_state_ = 1;
            ++duel_id_;
            duel_p1_ = i;
            duel_p2_ = p2;
            duel_level_ = players[i].level_code;
            duel_remaining_sec_ = 15.0f;
            last_published_duel_sec_ = 15;
            g.set("duelState", static_cast<std::int64_t>(1));
            g.set("duelId", duel_id_);
            g.set("duelP1", static_cast<std::int64_t>(duel_p1_));
            g.set("duelP2", static_cast<std::int64_t>(duel_p2_));
            g.set("duelP1Name", players[duel_p1_].display_name);
            g.set("duelP2Name", players[duel_p2_].display_name);
            g.set("duelSec", static_cast<std::int64_t>(15));
            net.send_chat("PSYCHIC DUEL CHALLENGE: " + players[duel_p1_].display_name +
                          " challenged " + players[duel_p2_].display_name +
                          "! Type /accept or /decline (15s).");
            break;
        }
    }

    if (duel_state_ == 0) return;

    if (duel_state_ == 1) {
        if (duel_p1_ >= kMaxPlayers || duel_p2_ >= kMaxPlayers ||
            !mode_player(net, duel_p1_) || !mode_player(net, duel_p2_)) {
            end_duel_clean(false);
            return;
        }
        if (!duel_level_.empty() &&
            ((!players[duel_p1_].level_code.empty() && players[duel_p1_].level_code != duel_level_) ||
             (!players[duel_p2_].level_code.empty() && players[duel_p2_].level_code != duel_level_))) {
            net.send_chat("Psychic Duel challenge cancelled (player changed area).");
            end_duel_clean(false);
            return;
        }
        auto rv = net.session().player_sync_table(duel_p2_).get("duelResp");
        const std::string rstr = (rv && std::holds_alternative<std::string>(*rv)) ? std::get<std::string>(*rv) : "";
        const std::string acc_tag = "A:" + std::to_string(duel_id_);
        const std::string dec_tag = "D:" + std::to_string(duel_id_);
        if (rstr == acc_tag) {
            duel_saved_ff_ = net.friendly_fire();
            net.set_friendly_fire(true, adapter);
            net.start_countdown(3, adapter);
            duel_state_ = 2;
            duel_remaining_sec_ = 60.0f;
            last_published_duel_sec_ = 60;
            g.set("duelState", static_cast<std::int64_t>(2));
            g.set("duelSec", static_cast<std::int64_t>(60));
            net.send_chat("PSYCHIC DUEL ACCEPTED! " + players[duel_p1_].display_name + " vs " +
                          players[duel_p2_].display_name + " - PvP ON! First KO wins (+50 pts, 1W)!");
            return;
        }
        if (rstr == dec_tag) {
            net.send_chat("Psychic Duel declined by " + players[duel_p2_].display_name + ".");
            end_duel_clean(false);
            return;
        }
        duel_remaining_sec_ = std::max(0.0f, duel_remaining_sec_ - dt_seconds);
        const std::int64_t sec = static_cast<std::int64_t>(std::ceil(duel_remaining_sec_));
        if (sec != last_published_duel_sec_) {
            last_published_duel_sec_ = sec;
            g.set("duelSec", sec);
        }
        if (duel_remaining_sec_ <= 0.0f) {
            net.send_chat("Psychic Duel challenge to " + players[duel_p2_].display_name + " expired.");
            end_duel_clean(false);
        }
        return;
    }

    if (duel_state_ == 2) {
        const bool p1_ok = (duel_p1_ < kMaxPlayers) && mode_player(net, duel_p1_) &&
                           (duel_level_.empty() || players[duel_p1_].level_code == duel_level_);
        const bool p2_ok = (duel_p2_ < kMaxPlayers) && mode_player(net, duel_p2_) &&
                           (duel_level_.empty() || players[duel_p2_].level_code == duel_level_);
        const std::uint16_t hp1 = (p1_ok && net.has_player_state(duel_p1_)) ? net.latest_player_state(duel_p1_).health : 0;
        const std::uint16_t hp2 = (p2_ok && net.has_player_state(duel_p2_)) ? net.latest_player_state(duel_p2_).health : 0;
        const bool p1_ko = !p1_ok || (net.has_player_state(duel_p1_) && hp1 == 0);
        const bool p2_ko = !p2_ok || (net.has_player_state(duel_p2_) && hp2 == 0);

        auto award_winner = [&](std::uint8_t win_idx, std::uint8_t lose_idx, const char* reason) {
            add_player_int(net, win_idx, "score", 50);
            add_player_int(net, win_idx, "wins", 1);
            award_merit(net, win_idx, MeritId::MindDuelist, win_idx == net.local_global_index() ? adapter : nullptr);
            if (adapter) adapter->play_sound_cue("YouWin");
            net.send_chat("PSYCHIC DUEL WINNER: " + players[win_idx].display_name + " defeated " +
                          players[lose_idx].display_name + " (" + reason + ", +50 pts, 1W)!");
            end_duel_clean(true);
        };

        if (p1_ko && p2_ko) {
            net.send_chat("PSYCHIC DUEL DRAW! Double knockout!");
            end_duel_clean(true);
            return;
        }
        if (p1_ko) {
            award_winner(duel_p2_, duel_p1_, "KO");
            return;
        }
        if (p2_ko) {
            award_winner(duel_p1_, duel_p2_, "KO");
            return;
        }

        duel_remaining_sec_ = std::max(0.0f, duel_remaining_sec_ - dt_seconds);
        const std::int64_t sec = static_cast<std::int64_t>(std::ceil(duel_remaining_sec_));
        if (sec != last_published_duel_sec_) {
            last_published_duel_sec_ = sec;
            g.set("duelSec", sec);
        }
        if (duel_remaining_sec_ <= 0.0f) {
            if (hp1 > hp2) {
                award_winner(duel_p1_, duel_p2_, "higher HP");
            } else if (hp2 > hp1) {
                award_winner(duel_p2_, duel_p1_, "higher HP");
            } else {
                net.send_chat("PSYCHIC DUEL DRAW! Time expired with tied health.");
                end_duel_clean(true);
            }
        }
    }
}

void GameModeManager::restore_friendly_fire(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (!ff_override_active_) return;
    ff_override_active_ = false;
    if (net.role() == NetworkRole::Host) {
        net.set_friendly_fire(saved_ff_, adapter);
    }
}

void GameModeManager::reset_hits(const CoopNetworkManager& net) {
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        br_hit_by_[i] = last_hit_by(net, i);
        br_hit_age_sec_[i] = 1e6f;
        br_attacker_[i] = 0xFF;
        br_attack_age_sec_[i] = 1e6f;
        br_downed_[i] = is_player_downed(net, i);
        br_down_count_[i] = net.down_count(i);
    }
}

// Who last hit each player still in the round, for knockout credit in Battle Royale, Psychic Crown and Floor Is Lava.
void GameModeManager::track_hits(const CoopNetworkManager& net, float dt_seconds) {
    const auto& players = net.session().network_players();
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        br_attack_age_sec_[i] += dt_seconds;
        if (!net.has_player_state(i)) continue;
        const std::string& anim = net.latest_player_state(i).anim_name;
        if (!is_attack_anim(anim)) continue;
        br_attack_age_sec_[i] = 0.0f;
    }
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i) || is_player_caught(net, i)) continue;
        br_hit_age_sec_[i] += dt_seconds;
        if (const std::string hit = last_hit_by(net, i); hit != br_hit_by_[i]) {
            br_hit_by_[i] = hit;
            br_hit_age_sec_[i] = 0.0f;
            // Hits land on the victim's game, so the victim reports them. That alone proves nothing: the
            // attacker's own game must also have shown the host an attack just before, on the same map and
            // in range. Blasts reach 950, and both may have moved since.
            const int slot = !hit.empty() && hit[0] >= '0' && hit[0] <= '9' ? std::atoi(hit.c_str()) : -1;
            const auto from = static_cast<std::uint8_t>(slot);
            const bool seen = slot >= 0 && slot < static_cast<int>(kMaxPlayers) && from != i && mode_player(net, from) &&
                !is_player_caught(net, from) && net.has_player_state(from) && net.has_player_state(i) &&
                players[from].level_code == players[i].level_code && br_attack_age_sec_[from] <= 2.0f &&
                distance_3d(net.latest_player_state(from).position, net.latest_player_state(i).position) <= 1600.0f;
            br_attacker_[i] = seen ? from : std::uint8_t{0xFF};
        }
    }
}

std::uint8_t GameModeManager::knockout_credit(const CoopNetworkManager& net, std::uint8_t victim) const {
    const std::uint8_t from = br_attacker_[victim];
    return br_hit_age_sec_[victim] <= 8.0f && from != 0xFF && mode_player(net, from) ? from : std::uint8_t{0xFF};
}

bool GameModeManager::start_ready_check(CoopNetworkManager& net,
                                        EngineAdapter* adapter,
                                        float duration_seconds) {
    if (net.role() != NetworkRole::Host) return false;
    const auto& players = net.session().network_players();
    int connected_cnt = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++connected_cnt;
        net.session().player_sync_table(i).set("ready", i == net.local_global_index());
    }
    readycheck_active_ = true;
    ++readycheck_id_;
    readycheck_remaining_sec_ = std::clamp(duration_seconds, 5.0f, 60.0f);
    last_published_readycheck_sec_ = static_cast<std::int64_t>(std::ceil(readycheck_remaining_sec_));
    auto& g = net.session().global_sync_table();
    g.set("readyCheckActive", true);
    g.set("readyCheckId", readycheck_id_);
    g.set("readyCheckReady", static_cast<std::int64_t>(connected_cnt > 0 ? 1 : 0));
    g.set("readyCheckTotal", static_cast<std::int64_t>(connected_cnt));
    g.set("readyCheckSec", last_published_readycheck_sec_);
    if (adapter) adapter->play_sound_cue("MenuPopup");
    net.send_chat("LOBBY READY-CHECK STARTED! Type /ready or open F2 to confirm Ready (" +
                  std::to_string(last_published_readycheck_sec_) + "s)!");
    return true;
}

bool GameModeManager::cancel_ready_check(CoopNetworkManager& net, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host || !readycheck_active_) return false;
    readycheck_active_ = false;
    readycheck_remaining_sec_ = 0.0f;
    last_published_readycheck_sec_ = 0;
    auto& g = net.session().global_sync_table();
    g.set("readyCheckActive", false);
    g.set("readyCheckSec", static_cast<std::int64_t>(0));
    if (adapter) adapter->play_sound_cue("MenuCancel");
    net.send_chat("Lobby Ready-Check cancelled by Host.");
    return true;
}

void GameModeManager::tick_ready_check(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    if (net.role() != NetworkRole::Host || !readycheck_active_) return;
    const auto& players = net.session().network_players();
    auto& g = net.session().global_sync_table();

    int connected_cnt = 0;
    int ready_cnt = 0;
    std::string unready_names;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++connected_cnt;
        auto rv = net.session().player_sync_table(i).get("ready");
        if (rv && std::holds_alternative<bool>(*rv) && std::get<bool>(*rv)) {
            ++ready_cnt;
        } else {
            if (!unready_names.empty()) unready_names += ", ";
            unready_names += players[i].display_name;
        }
    }
    g.set("readyCheckReady", static_cast<std::int64_t>(ready_cnt));
    g.set("readyCheckTotal", static_cast<std::int64_t>(connected_cnt));

    if (connected_cnt > 0 && ready_cnt >= connected_cnt) {
        readycheck_active_ = false;
        readycheck_remaining_sec_ = 0.0f;
        last_published_readycheck_sec_ = 0;
        g.set("readyCheckActive", false);
        g.set("readyCheckSec", static_cast<std::int64_t>(0));
        if (adapter) adapter->play_sound_cue("YouWin");
        net.send_chat("ALL PLAYERS READY (" + std::to_string(ready_cnt) + "/" +
                      std::to_string(connected_cnt) + ")! Launching countdown!");
        const GameMode active_mode = current_mode(net);
        const RoundState rs = round_state(net);
        if (active_mode != GameMode::Coop && active_mode != GameMode::FreeRoam && connected_cnt >= 2 &&
            (rs == RoundState::Waiting || rs == RoundState::Ended)) {
            start_active_mode_round(net, adapter);
            if (has_shared_start(active_mode)) return;   // it counts down once everyone is at the start line
        }
        net.start_countdown(3, adapter);
        return;
    }

    readycheck_remaining_sec_ = std::max(0.0f, readycheck_remaining_sec_ - dt_seconds);
    const std::int64_t sec = static_cast<std::int64_t>(std::ceil(readycheck_remaining_sec_));
    if (sec != last_published_readycheck_sec_) {
        last_published_readycheck_sec_ = sec;
        g.set("readyCheckSec", sec);
    }
    if (readycheck_remaining_sec_ <= 0.0f) {
        readycheck_active_ = false;
        g.set("readyCheckActive", false);
        g.set("readyCheckSec", static_cast<std::int64_t>(0));
        if (adapter) adapter->play_sound_cue("MenuCancel");
        net.send_chat("READY-CHECK EXPIRED (" + std::to_string(ready_cnt) + "/" +
                      std::to_string(connected_cnt) + " ready). Waiting on: " +
                      (unready_names.empty() ? "players" : unready_names) + ".");
    }
}

const char* GameModeManager::power_name(PsiPowerId power) {
    switch (power) {
        case PsiPowerId::Levitation:   return "Levitation";
        case PsiPowerId::Telekinesis:  return "Telekinesis";
        case PsiPowerId::Invisibility: return "Invisibility";
        case PsiPowerId::Pyrokinesis:  return "Pyrokinesis";
        case PsiPowerId::Clairvoyance: return "Clairvoyance";
        case PsiPowerId::Confusion:    return "Confusion";
        case PsiPowerId::Shield:       return "Shield";
        case PsiPowerId::PsiBlast:     return "PSI Blast";
        default:                       return "None";
    }
}

ModePowerLoadout GameModeManager::recommended_loadout(GameMode mode, bool is_special_role) {
    switch (mode) {
        case GameMode::Coop:
            return {PsiPowerId::Levitation, PsiPowerId::PsiBlast, PsiPowerId::Telekinesis, "Co-op"};
        case GameMode::FreeRoam:
            return {PsiPowerId::Levitation, PsiPowerId::PsiBlast, PsiPowerId::Telekinesis, "Free-Roam"};
        case GameMode::HideAndSeek:
            return is_special_role
                ? ModePowerLoadout{PsiPowerId::Clairvoyance, PsiPowerId::Levitation, PsiPowerId::PsiBlast, "Seeker"}
                : ModePowerLoadout{PsiPowerId::Invisibility, PsiPowerId::Levitation, PsiPowerId::Confusion, "Hider"};
        case GameMode::FigmentHunt:
            return {PsiPowerId::Levitation, PsiPowerId::PsiBlast, PsiPowerId::Telekinesis, "Figment Hunter"};
        case GameMode::KingOfTheMind:
            return {PsiPowerId::Shield, PsiPowerId::PsiBlast, PsiPowerId::Levitation, "King of the Mind"};
        case GameMode::MentalRace:
            return {PsiPowerId::Levitation, PsiPowerId::Shield, PsiPowerId::Invisibility, "Mental Racer"};
        case GameMode::BossRush:
            return {PsiPowerId::PsiBlast, PsiPowerId::Shield, PsiPowerId::Levitation, "Boss Slayer"};
        case GameMode::PsychicCrown:
            return is_special_role
                ? ModePowerLoadout{PsiPowerId::Levitation, PsiPowerId::Shield, PsiPowerId::Invisibility, "Crown Holder"}
                : ModePowerLoadout{PsiPowerId::Levitation, PsiPowerId::PsiBlast, PsiPowerId::Confusion, "Challenger"};
        case GameMode::FloorIsLava:
            return {PsiPowerId::Levitation, PsiPowerId::Shield, PsiPowerId::PsiBlast, "Lava Survivor"};
        case GameMode::FreezeTag:
            return is_special_role
                ? ModePowerLoadout{PsiPowerId::Levitation, PsiPowerId::PsiBlast, PsiPowerId::Confusion, "Freezer"}
                : ModePowerLoadout{PsiPowerId::Levitation, PsiPowerId::Invisibility, PsiPowerId::Shield, "Runner"};
        case GameMode::HotPotato:
            return is_special_role
                ? ModePowerLoadout{PsiPowerId::Levitation, PsiPowerId::Confusion, PsiPowerId::PsiBlast, "Bomb Carrier"}
                : ModePowerLoadout{PsiPowerId::Levitation, PsiPowerId::Invisibility, PsiPowerId::Shield, "Runner"};
        case GameMode::BattleRoyale:
            return {PsiPowerId::PsiBlast, PsiPowerId::Levitation, PsiPowerId::Shield, "Battle Royale"};
        case GameMode::CaptureBrain:
            return {PsiPowerId::Levitation, PsiPowerId::PsiBlast, PsiPowerId::Shield, "Brain Thief"};
        case GameMode::ScavengerHunt:
            return {PsiPowerId::Levitation, PsiPowerId::Invisibility, PsiPowerId::Telekinesis, "Scavenger"};
        default:
            return {PsiPowerId::Levitation, PsiPowerId::PsiBlast, PsiPowerId::Telekinesis, "Default"};
    }
}

void GameModeManager::start_battle_royale(CoopNetworkManager& net,
                                          EngineAdapter* adapter,
                                          const std::string& arena_level,
                                          float round_seconds) {
    if (net.role() != NetworkRole::Host || nobody_to_play(net, adapter)) return;
    if (mode_ != GameMode::BattleRoyale) {
        round_number_ = 0;
    }
    mode_ = GameMode::BattleRoyale;
    pending_arena_reanchor_level_.clear();
    br_round_duration_sec_ = std::clamp(round_seconds, 60.0f, 360.0f);
    br_drop_duration_sec_ = 12.0f;
    br_zone_initial_radius_ = settings_[ZoneStart];
    br_zone_min_radius_ = settings_[ZoneEnd];
    net.session().global_sync_table().set("brZoneStart", static_cast<double>(br_zone_initial_radius_));
    net.session().global_sync_table().set("brZoneEnd", static_cast<double>(br_zone_min_radius_));
    br_zone_radius_ = br_zone_initial_radius_;
    br_storm_tick_accum_ = 0.0f;
    br_survive_accum_ = 0.0f;
    br_shrink_half_announced_ = false;
    br_shrink_final_announced_ = false;
    br_prev_hp_.fill(100.0f);
    br_hit_safe_sec_.fill(0.0f);
    reset_hits(net);
    br_storm_exposure_sec_.fill(0.0f);
    br_storm_damage_accum_.fill(0.0f);
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (mode_player(net, i)) net.session().player_sync_table(i).set("brStormHits", std::int64_t{0});
    }
    br_load_wait_sec_ = 0.0f;
    timer_sec_ = br_drop_duration_sec_;
    last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
    ++round_number_;

    if (!ff_override_active_) {
        saved_ff_ = net.friendly_fire();
        ff_override_active_ = true;
    }
    net.set_friendly_fire(false, adapter); // Safe during Sky Drop; PvP activates on landing!

    const auto& players = net.session().network_players();
    const std::string target_lvl = arena_level.empty() ? anchor_level(net) : arena_level;
    br_zone_center_ = net.has_player_state(net.anchor_slot()) ? net.latest_player_state(net.anchor_slot()).position : Vec3{0.0f, 0.0f, 0.0f};
    rebuild_koth_zones(net, adapter, target_lvl);
    if (!koth_zones_.empty()) {
        br_zone_center_ = koth_zones_[static_cast<std::size_t>(round_number_) % koth_zones_.size()];
    }

    int alive_cnt = 0;
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++alive_cnt;
        auto& pst = net.session().player_sync_table(i);
        pst.set("isSeeker", false);
        pst.set("isCaught", false);
        pst.set("score", static_cast<std::int64_t>(0));
        pst.set("tags", static_cast<std::int64_t>(0));
        pst.set("hitsLeft", static_cast<std::int64_t>(settings_[RoyaleHits]));
        if (net.has_player_state(i)) {
            br_prev_hp_[i] = static_cast<float>(net.latest_player_state(i).health);
        }
    }
    capture_round_roster(net);


    auto& g = net.session().global_sync_table();
    g.set("gamemode", std::string("battle_royale"));
    g.set("arenaLevel", target_lvl);
    g.set("roundState", static_cast<std::int64_t>(RoundState::Hiding)); // SKY DROP phase!
    g.set("roundNumber", round_number_);
    g.set("timer", last_published_timer_);
    g.set("winner", std::string(""));
    g.set("podiumSummary", std::string(""));
    g.set("scoreGoal", std::int64_t{0});
    g.set("brHits", static_cast<std::int64_t>(settings_[RoyaleHits]));
    g.set("brZoneX", static_cast<double>(br_zone_center_.x));
    g.set("brZoneY", static_cast<double>(br_zone_center_.y));
    g.set("brZoneZ", static_cast<double>(br_zone_center_.z));
    g.set("brZoneRadius", static_cast<double>(br_zone_radius_));
    g.set("brAliveCount", static_cast<std::int64_t>(alive_cnt));
    g.set("brStormTick", br_storm_tick_);

    gather_in_arena(net, adapter, arena_level, true);
    net.send_chat("PSYCHIC BATTLE ROYALE Round #" + std::to_string(round_number_) +
                  "! SKY DROP (" + std::to_string(static_cast<int>(br_drop_duration_sec_)) +
                  "s): Glide slowly into the map & steer with WASD! PvP activates on touchdown - stay inside the shrinking Safe Zone!");
}

void GameModeManager::tick_battle_royale(CoopNetworkManager& net, float dt_seconds, EngineAdapter* adapter) {
    (void)net.drain_collected_records();
    const RoundState state = round_state(net);
    auto& g = net.session().global_sync_table();
    const auto& players = net.session().network_players();

    if (state == RoundState::Ended) {
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            restore_friendly_fire(net, adapter);
            int connected_count = 0;
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i)) ++connected_count;
            }
            if (connected_count >= 2) {
                start_battle_royale(net, adapter, play_level(net), br_round_duration_sec_);
            } else {
                g.set("roundState", static_cast<std::int64_t>(RoundState::Waiting));
                g.set("timer", static_cast<std::int64_t>(0));
            }
        }
        return;
    }

    if (state == RoundState::Hiding) {
        // SKY DROP descent phase (safe from PvP while gliding down)
        if (!pending_arena_reanchor_level_.empty() && br_load_wait_sec_ < 30.0f) {
            br_load_wait_sec_ += dt_seconds;   // the drop starts once the arena has loaded
            return;
        }
        timer_sec_ -= dt_seconds;
        const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
        if (sec_left != last_published_timer_) {
            last_published_timer_ = sec_left;
            g.set("timer", sec_left);
        }
        if (timer_sec_ <= 0.0f) {
            timer_sec_ = br_round_duration_sec_;
            last_published_timer_ = static_cast<std::int64_t>(std::ceil(timer_sec_));
            g.set("roundState", static_cast<std::int64_t>(RoundState::Active));
            g.set("timer", last_published_timer_);
            net.set_friendly_fire(true, adapter);
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (mode_player(net, i) && net.has_player_state(i)) {
                    br_prev_hp_[i] = static_cast<float>(net.latest_player_state(i).health);
                }
            }
            net.send_chat("TOUCHDOWN! PvP ACTIVE & Psychic Storm closing in! Stay inside the golden SAFE ZONE beacon!");
        }
        return;
    }

    if (state != RoundState::Active) return;

    timer_sec_ -= dt_seconds;
    const std::int64_t sec_left = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(timer_sec_)));
    if (sec_left != last_published_timer_) {
        last_published_timer_ = sec_left;
        g.set("timer", sec_left);
    }

    // Shrink Psychic Storm Safe Zone smoothly over the round
    const float elapsed_frac = std::clamp(1.0f - (timer_sec_ / std::max(1.0f, br_round_duration_sec_)), 0.0f, 1.0f);
    br_zone_radius_ = br_zone_initial_radius_ - (br_zone_initial_radius_ - br_zone_min_radius_) * elapsed_frac;
    g.set("brZoneRadius", static_cast<double>(br_zone_radius_));
    if (!br_shrink_half_announced_ && elapsed_frac >= 0.45f) {
        br_shrink_half_announced_ = true;
        net.send_chat("PSYCHIC STORM SHRINKING! Move toward the golden SAFE ZONE beacon!");
    } else if (!br_shrink_final_announced_ && elapsed_frac >= 0.80f) {
        br_shrink_final_announced_ = true;
        net.send_chat("FINAL CIRCLE! Safe Zone shrinking to minimum radius!");
    }

    // Count connected / alive players and award survival points (+5 pts every 5s)
    br_survive_accum_ += dt_seconds;
    const bool give_survive = (br_survive_accum_ >= 5.0f);
    if (give_survive) br_survive_accum_ -= 5.0f;

    br_storm_tick_accum_ += dt_seconds;
    const auto storm_ticks = static_cast<std::int64_t>(br_storm_tick_accum_ / 2.0f);
    if (storm_ticks > 0) {
        br_storm_tick_accum_ -= static_cast<float>(storm_ticks) * 2.0f;
        br_storm_tick_ += storm_ticks;
        g.set("brStormTick", br_storm_tick_);  // older clients use the global tick
    }

    const std::string host_lvl = play_level(net);
    int connected_cnt = 0;
    int alive_cnt = 0;
    std::array<int, 3> team_alive{};
    // With a number of hits, a hit pushes and counts, and health only matters in the storm
    const auto round_hits = g.get("brHits");   // as it was when the round started
    const bool count_hits = round_hits && std::holds_alternative<std::int64_t>(*round_hits) && std::get<std::int64_t>(*round_hits) > 0;
    const auto hits_before = br_hit_by_;
    track_hits(net, dt_seconds);
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!mode_player(net, i)) continue;
        ++connected_cnt;
        const bool caught = is_player_caught(net, i);
        if (caught) continue;

        const bool in_arena = host_lvl.empty() || players[i].level_code == host_lvl;
        bool eliminated = false;
        bool in_storm = false;
        // The downed message always arrives, even if a quick respawn hides the moment at 0 health.
        const bool downed = is_player_downed(net, i);
        if (in_arena && ((downed && !br_downed_[i]) || net.down_count(i) != br_down_count_[i])) eliminated = true;
        br_downed_[i] = downed;
        br_down_count_[i] = net.down_count(i);
        if (in_arena && net.has_player_state(i)) {
            const auto& ps = net.latest_player_state(i);
            const float cur_hp = static_cast<float>(ps.health);
            // Eliminate on 0 HP (KO in PvP or storm)
            if (cur_hp <= 0.0f && br_prev_hp_[i] > 0.0f) {
                eliminated = true;
            }
            br_prev_hp_[i] = cur_hp;

            // Staying out in the storm is out, even for someone who keeps healing.
            const float dx = ps.position.x - br_zone_center_.x;
            const float dz = ps.position.z - br_zone_center_.z;
            in_storm = std::sqrt(dx * dx + dz * dz) > br_zone_radius_;
            br_storm_exposure_sec_[i] = in_storm ? br_storm_exposure_sec_[i] + dt_seconds
                                                 : std::max(0.0f, br_storm_exposure_sec_[i] - dt_seconds);
            if (br_storm_exposure_sec_[i] >= 30.0f) eliminated = true;
        }
        br_hit_safe_sec_[i] = std::max(0.0f, br_hit_safe_sec_[i] - dt_seconds);
        const std::uint8_t hitter = br_attacker_[i];
        if (count_hits && in_arena && !eliminated && hits_before[i] != br_hit_by_[i] && hitter < kMaxPlayers &&
            br_hit_safe_sec_[i] <= 0.0f && !same_team(net, i, hitter)) {
            br_hit_safe_sec_[i] = kRoyaleHitSafeSec;
            const std::int64_t left = read_player_int(net, i, "hitsLeft") - 1;
            net.session().player_sync_table(i).set("hitsLeft", std::max<std::int64_t>(0, left));
            add_player_int(net, hitter, "score", 10);
            if (left <= 0) eliminated = true;
            else net.send_chat(players[hitter].display_name + " hit " + players[i].display_name + " (" + std::to_string(left) + " left)");
        }
        auto& damage_time = br_storm_damage_accum_[i];
        if (in_storm && !eliminated) {
            damage_time += dt_seconds;
            const auto hits = static_cast<std::int64_t>(damage_time / 2.0f);
            if (hits > 0) {
                damage_time -= static_cast<float>(hits) * 2.0f;
                add_player_int(net, i, "brStormHits", hits);
            }
        } else {
            damage_time = 0.0f;
        }

        if (eliminated) {
            net.session().player_sync_table(i).set("isCaught", true);
            // +40 for whoever hit this player in the last 8 seconds
            if (net.has_player_state(i)) {
                const std::uint8_t killer = in_storm ? std::uint8_t{0xFF} : knockout_credit(net, i);
                if (killer != 0xFF) {
                    add_player_int(net, killer, "score", 40);
                    add_player_int(net, killer, "tags", 1);
                    net.send_chat(players[killer].display_name + " ELIMINATED " + players[i].display_name + "! (+40 pts)");
                } else {
                    net.send_chat(players[i].display_name +
                                  (in_storm ? " was consumed by the Psychic Storm!" : " was knocked out!"));
                }
            }
            continue;
        }

        if (give_survive) {
            add_player_int(net, i, "score", 5);
        }
        ++alive_cnt;
        ++team_alive[static_cast<std::size_t>(team_of(net, i))];
    }

    g.set("brAliveCount", static_cast<std::int64_t>(alive_cnt));

    const bool teams = teams_on(net);
    const bool multi_winner = connected_cnt >= 2 && (alive_cnt <= 1 || (teams && (team_alive[1] == 0 || team_alive[2] == 0)));
    const bool solo_eliminated = (connected_cnt == 1 && alive_cnt == 0);
    if (multi_winner || solo_eliminated || timer_sec_ <= 0.0f) {
        // The last one standing wins. If time runs out, the best score among those still in does.
        std::vector<std::uint8_t> winners;
        std::int64_t best = -1;
        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
            if (!mode_player(net, i) || is_player_caught(net, i)) continue;
            const std::int64_t sc = read_player_int(net, i, "score");
            if (sc > best) winners.clear();
            if (sc >= best) winners.push_back(i);
            best = std::max(best, sc);
        }
        std::string winner_name;
        if (teams) {
            // The side with the most players left, and everyone on it wins. Points settle a tie.
            publish_team_scores(net);
            const std::pair<std::int64_t, std::int64_t> red{team_alive[1], team_score(net, 1)}, blue{team_alive[2], team_score(net, 2)};
            winners.clear();
            for (std::uint8_t i = 0; i < kMaxPlayers && alive_cnt > 0; ++i) {
                const int team = mode_player(net, i) ? team_of(net, i) : 0;
                if ((team == 1 && red >= blue) || (team == 2 && blue >= red)) winners.push_back(i);
            }
            if (!winners.empty()) winner_name = red == blue ? "TIE: RED & BLUE" : std::string(team_name(red > blue ? 1 : 2)) + " TEAM";
        }
        for (std::uint8_t w : winners) {
            add_player_int(net, w, "score", 150);
            add_player_int(net, w, "wins", 1);
            if (alive_cnt == 1 && !teams) {
                award_merit(net, w, MeritId::PsychicChampion, w == net.local_global_index() ? adapter : nullptr);
            }
            if (!teams) winner_name += (winner_name.empty() ? "" : " & ") + players[w].display_name;
        }
        if (winners.empty()) winner_name = "PSYCHIC STORM";
        const std::string podium = build_podium_summary(net);
        g.set("roundState", static_cast<std::int64_t>(RoundState::Ended));
        g.set("winner", winner_name);
        g.set("podiumSummary", podium);
        timer_sec_ = 8.0f;
        last_published_timer_ = 8;
        g.set("timer", static_cast<std::int64_t>(8));
        restore_friendly_fire(net, adapter);
        net.send_chat(winners.empty() ? std::string("Battle Royale over! Nobody outlasted the Psychic Storm.")
                      : teams ? "VICTORY ROYALE! " + winner_name + " (+150 pts each)!"
                      : alive_cnt == 1 ? "VICTORY ROYALE! " + winner_name + " is the Last Mind Standing! (+150 pts)"
                                       : "Battle Royale time's up! Winner: " + winner_name + " (+150 pts)!");
    }
}

} // namespace psycoop
