#pragma once

// Zero-dependency, cross-platform controller for the Interactive In-Game Chat Box,
// Slash-Command Console (F3 / OPT+3 / '/'), and Quick-Action Menu (F2 / OPT+2).
// Works identically across Linux (SDL 1.2), macOS (CoreGraphics), Windows (Win32),
// and headless C++ unit tests.

#include "adapter/engine_adapter.h"
#include "mods/character_registry.h"
#include "mods/gamemode_manager.h"
#include "mods/lua_mod_host.h"
#include "mods/world_registry.h"
#include "net/network_manager.h"
#include "net/discord_presence.h"
#include "ui/clipboard.h"
#include "ui/game_rules.h"
#include "ui/help_pages.h"
#include "ui/mode_hud_types.h"
#include "ui/overlay_mouse.h"
#include "ui/pad_input.h"
#include "ui/screen_keyboard.h"

#include <algorithm>
#include <array>
#include <sstream>
#include <optional>
#include <cstdio>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace psycoop {

struct OverlayKeySnapshot {
    bool f2 = false;
    bool f3 = false;
    bool slash = false;
    bool enter = false;
    bool escape = false;
    bool backspace = false;
    bool tab = false;
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool shift = false;
    bool alt = false;
    bool space = false;
    bool minus = false;
    bool period = false;
    bool comma = false;
    bool quote = false;
    bool semicolon = false;
    std::array<bool, 26> letters{}; // a..z
    std::array<bool, 10> digits{};  // 0..9
    MouseInput mouse;
    std::uint32_t pad = 0;  // PadButton bits held on any controller
    bool focused = true;    // false while another window or the game's own menu is in front
    bool game_menu = false; // the game's own pause menu or journal is open

    // What the panels act on. Lists also take W, A, S and D, and Space, like the game's menus.
    bool nav_up() const { return up || letters['w' - 'a'] || (pad & kPadUp) != 0; }
    bool nav_down() const { return down || letters['s' - 'a'] || (pad & kPadDown) != 0; }
    bool nav_left() const { return left || letters['a' - 'a'] || (pad & kPadLeft) != 0; }
    bool nav_right() const { return right || letters['d' - 'a'] || (pad & kPadRight) != 0; }
    bool nav() const { return nav_up() || nav_down() || nav_left() || nav_right(); }
    bool pick() const { return enter || space || (pad & kPadA) != 0; }
    bool back() const { return escape || (pad & kPadB) != 0; }
};

// Shows a panel's hints for the controller while that's what the player is using.
class HintDevice {
public:
    void update(const OverlayKeySnapshot& keys) {
        if (keys.pad != 0) pad_ = true;
        else if (keys.enter || keys.space || keys.escape || keys.tab || keys.nav() || keys.mouse.clicked ||
                 keys.mouse.cancelled || keys.mouse.scroll != 0) pad_ = false;
    }
    bool pad() const { return pad_; }
    std::string text(std::string hint) const {
        if (!pad_) return hint;
        static constexpr std::pair<const char*, const char*> kSwaps[] = {
            {"LEFT/RIGHT", "D-PAD L/R"}, {"UP/DOWN", "D-PAD"}, {"MOUSE/ARROWS", "D-PAD"}, {"CLICK/ENTER", "A"}, {"ENTER", "A"},
            {"ESC/B", "B"}, {"ESC", "B"}, {"TAB", "Y"}, {"F FAVORITE", "Y FAVORITE"}};
        for (const auto& [from, to] : kSwaps) {
            if (const auto at = hint.find(from); at != std::string::npos) hint.replace(at, std::strlen(from), to);
        }
        return hint;
    }

private:
    bool pad_ = false;
};

// The characters typed since the last snapshot, on a US keyboard layout
inline std::string typed_characters(const OverlayKeySnapshot& keys, const OverlayKeySnapshot& prev) {
    std::string out;
    for (std::size_t i = 0; i < 26; ++i) {
        if (keys.letters[i] && !prev.letters[i]) {
            out.push_back(static_cast<char>((keys.shift ? 'A' : 'a') + static_cast<int>(i)));
        }
    }
    static constexpr const char* kShiftDigits = ")!@#$%^&*(";
    for (std::size_t i = 0; i < 10; ++i) {
        if (keys.digits[i] && !prev.digits[i]) {
            out.push_back(keys.shift ? kShiftDigits[i] : static_cast<char>('0' + static_cast<int>(i)));
        }
    }
    if (keys.space && !prev.space) out.push_back(' ');
    if (keys.slash && !prev.slash) out.push_back(keys.shift ? '?' : '/');
    if (keys.minus && !prev.minus) out.push_back(keys.shift ? '_' : '-');
    if (keys.period && !prev.period) out.push_back(keys.shift ? '>' : '.');
    if (keys.comma && !prev.comma) out.push_back(keys.shift ? '<' : ',');
    if (keys.quote && !prev.quote) out.push_back(keys.shift ? '"' : '\'');
    if (keys.semicolon && !prev.semicolon) out.push_back(keys.shift ? ':' : ';');
    return out;
}

class InGameOverlayController {
public:
    static constexpr std::size_t kMaxInputLen = 96;
    static constexpr std::size_t kMaxHistory = 16;
    static constexpr std::size_t kMaxRecentChat = 5;

    bool is_chat_open() const { return chat_open_ || password_prompt_open_; }
    bool is_menu_open() const { return menu_open_ || portal_picker_open_ || emote_wheel_open_ || char_picker_open_ || mode_picker_open_ || help_open_ || rules_open_; }
    bool is_portal_picker_open() const { return portal_picker_open_; }
    // Where Invite on Discord goes. Without it, the row says Discord is off.
    void set_discord(DiscordPresence* discord) { discord_ = discord; }
    void set_clipboard_writer(std::function<bool(const std::string&)> fn) { write_clipboard_ = std::move(fn); }

    // Copies the room's invite, with the password in it if the host chose that. The password never goes
    // on screen or into the log.
    void copy_invite(CoopNetworkManager& net, EngineAdapter& adapter) {
        const bool password = !net.invite_password().empty();
        copy_text(net.online_invite_with_password(),
                  password ? "Invite copied, with the password in it. Paste it to a friend." : "Invite copied. Paste it to a friend.",
                  net.online_invite() + (password ? " (tell them the password too)" : ""), adapter);
    }
    bool is_char_picker_open() const { return char_picker_open_; }
    bool is_mode_picker_open() const { return mode_picker_open_; }
    int menu_page() const { return menu_page_; }
    bool is_emote_wheel_open() const { return emote_wheel_open_; }
    bool is_password_prompt_open() const { return password_prompt_open_; }
    bool locks_controls() const { return chat_open_ || menu_open_ || portal_picker_open_ || emote_wheel_open_ || char_picker_open_ || mode_picker_open_ || help_open_ || rules_open_ || password_prompt_open_ || emote_release_sec_ > 0.0f; }
    const std::string& current_input() const { return input_; }
    int selected_menu_index() const {
        if (emote_wheel_open_) return emote_wheel_selected_;
        if (char_picker_open_) return char_picker_selected_;
        return portal_picker_open_ ? portal_selected_ : menu_selected_;
    }

    void tick(const OverlayKeySnapshot& keys,
              float dt_seconds,
              CoopNetworkManager& net,
              GameModeManager& gm,
              EngineAdapter& adapter,
              ChatOverlayState& out_chat,
              QuickMenuOverlayState& out_menu,
              LuaModHost* mods = nullptr) {
        panel_focused_ = keys.focused;
        if (const auto r = discord_ ? discord_->take_invite_result() : std::nullopt) {
            adapter.show_hud_message(
                *r == DiscordInviteResult::Opened ? "[multiplayer] Discord is ready. Switch to it to pick who to invite."
                : *r == DiscordInviteResult::Hidden
                    ? "[multiplayer] Discord is hiding your game. Set your status to Online, and turn on sharing in Settings, Activity Privacy."
                    : "[multiplayer] Discord couldn't open invites. Copy the invite instead.");
        }
        const bool was_open = is_chat_open() || is_menu_open();
        hints_.update(keys);
        // The game's own menu came up, such as from Start on a controller. Only one menu at a time.
        if (keys.game_menu) close_panels();
        const bool list_open = menu_open_ || portal_picker_open_ || char_picker_open_ || mode_picker_open_ || help_open_ || rules_open_;
        // Enter and A send or confirm typed text. In lists, Space and a left click pick too.
        const bool pad_a = (keys.pad & ~prev_.pad & kPadA) != 0;
        // A controller types with the keyboard on screen, where A picks a letter instead of sending
        const bool pad_types = hints_.pad() && is_chat_open();
        ScreenKeyboard::Result typed;
        if (!pad_types) {
            keyboard_.reset();
        } else {
            typed = keyboard_.tick(keys.pad, prev_.pad, dt_seconds);
            if (typed.erase && !input_.empty()) input_.pop_back();
            if (typed.typed && input_.size() < kMaxInputLen) input_.push_back(typed.typed);
            if (typed.erase || typed.typed) {
                history_cursor_ = -1;
                reset_tab_cycle();
            }
        }
        const bool enter_pressed = (keys.enter && !prev_.enter) || (pad_types ? typed.done : pad_a) ||
                                   (list_open && ((keys.space && !prev_.space) || keys.mouse.clicked));
        const bool esc_pressed = (keys.back() && !prev_.back()) || (list_open && keys.mouse.cancelled);

        // The click or key that closes the wheel is still down for a moment. Keep the player still
        // until it's released, so it doesn't also punch or jump. It never lasts longer than this.
        if (emote_release_sec_ > 0.0f) {
            const bool held = keys.mouse.held || keys.pick() || keys.back() || keys.letters['b' - 'a'];
            emote_release_sec_ = held ? emote_release_sec_ - dt_seconds : 0.0f;
        }

        if (net.role() == NetworkRole::Disconnected) {
            emote_release_sec_ = 0.0f;
            chat_open_ = false;
            menu_open_ = false;
            portal_picker_open_ = false;
            emote_wheel_open_ = false;
            char_picker_open_ = false;
            mode_picker_open_ = false;
            help_open_ = false;
            rules_open_ = false;
            popup_ = RulesPopup{};
            menu_page_ = 0;
            leave_confirm_armed_ = false;
            if (net.needs_password_prompt()) {
                if (!password_prompt_open_) {
                    password_prompt_open_ = true;
                    input_.clear();
                    adapter.play_sound_cue("MenuPopup");
                }
                if (esc_pressed) {
                    password_prompt_open_ = false;
                    input_.clear();
                    net.clear_password_prompt();
                    adapter.play_sound_cue("MenuCancel");
                } else if (enter_pressed) {
                    const std::string pw = trim_spaces(input_);
                    password_prompt_open_ = false;
                    input_.clear();
                    if (!pw.empty()) {
                        net.submit_retry_password(pw, adapter);
                        adapter.play_sound_cue("MenuPopup");
                    } else {
                        net.clear_password_prompt();
                        adapter.play_sound_cue("MenuCancel");
                    }
                } else {
                    handle_chat_typing(keys, dt_seconds, false, false, false, adapter, nullptr, nullptr);
                }
                prev_ = keys;
                out_chat = build_chat_state(net, mods);
                out_menu = QuickMenuOverlayState{};
                return;
            }
            password_prompt_open_ = false;
            input_.clear();
            reset_tab_cycle();
            history_cursor_ = -1;
            backspace_hold_sec_ = 0.0f;
            backspace_repeat_accum_ = 0.0f;
            prev_ = keys;
            out_chat = ChatOverlayState{};
            out_menu = QuickMenuOverlayState{};
            return;
        }
        password_prompt_open_ = false;

        const bool f2_pressed = (keys.f2 && !prev_.f2) || (keys.pad & ~prev_.pad & kPadSticks) != 0;
        const bool f3_pressed = keys.f3 && !prev_.f3;
        const bool slash_pressed = !keys.alt && keys.slash && !prev_.slash;
        const bool tab_pressed = (keys.tab && !prev_.tab) || (!pad_types && (keys.pad & ~prev_.pad & kPadY) != 0);
        // Holding a key scrolls the menus and pickers. In chat it's one step through the history.
        const bool typing = chat_open_;
        // A direction still held from walking when a panel opened doesn't move its cursor.
        const std::uint32_t nav_held = (keys.nav_up() ? kPadUp : 0u) | (keys.nav_down() ? kPadDown : 0u) |
                                       (keys.nav_left() ? kPadLeft : 0u) | (keys.nav_right() ? kPadRight : 0u);
        nav_wait_ = is_menu_open() ? nav_wait_ & nav_held : nav_held;
        const auto nav = [&](bool plain, std::uint32_t way) { return typing ? plain : (nav_held & ~nav_wait_ & way) != 0; };
        const bool up_now = nav(keys.up, kPadUp);
        const bool down_now = nav(keys.down, kPadDown);
        const bool left_now = nav(keys.left, kPadLeft);
        const bool right_now = nav(keys.right, kPadRight);
        const bool up_edge = up_now && !up_was_;
        const bool down_edge = down_now && !down_was_;
        const bool up_again = repeat_key(up_now, up_edge, dt_seconds, up_held_sec_);
        const bool down_again = repeat_key(down_now, down_edge, dt_seconds, down_held_sec_);
        const bool up_pressed = chat_open_ ? up_edge : up_again || (list_open && keys.mouse.scroll < 0);
        const bool down_pressed = chat_open_ ? down_edge : down_again || (list_open && keys.mouse.scroll > 0);
        const bool left_pressed = left_now && !left_was_;
        const bool right_pressed = right_now && !right_was_;
        up_was_ = up_now;
        down_was_ = down_now;
        left_was_ = left_now;
        right_was_ = right_now;
        const bool space_pressed = keys.space && !prev_.space;
        const bool b_pressed = !keys.alt && keys.letters['b' - 'a'] && !prev_.letters['b' - 'a'];
        const bool e_pressed = !keys.alt && keys.letters['e' - 'a'] && !prev_.letters['e' - 'a'];

        if (chat_open_) {
            if (esc_pressed || f3_pressed) {
                chat_open_ = false;
                input_.clear();
                reset_tab_cycle();
                history_cursor_ = -1;
                adapter.play_sound_cue("MenuCancel");
            } else if (f2_pressed) {
                chat_open_ = false;
                input_.clear();
                reset_tab_cycle();
                history_cursor_ = -1;
                portal_picker_open_ = false;
                open_menu(net, adapter);
            } else if (enter_pressed) {
                submit_chat_input(net, gm, adapter, mods);
                chat_open_ = false;
                input_.clear();
                reset_tab_cycle();
                history_cursor_ = -1;
            } else {
                handle_chat_typing(keys, dt_seconds, tab_pressed, up_pressed, down_pressed, adapter, mods, &net);
            }
        } else if (portal_picker_open_) {
            const auto cat = static_cast<WorldCategory>(portal_category_);
            const auto worlds = WorldRegistry::list_by_category(cat);
            if (!worlds.empty() &&
                (portal_selected_ < 0 || portal_selected_ >= static_cast<int>(worlds.size()))) {
                portal_selected_ = 0;
            }
            if (esc_pressed || f2_pressed) {
                portal_picker_open_ = false;
                menu_open_ = false;
                adapter.play_sound_cue("MenuCancel");
            } else if (left_pressed) {
                portal_category_ = (portal_category_ + 4) % 5;
                portal_selected_ = 0;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (right_pressed) {
                portal_category_ = (portal_category_ + 1) % 5;
                portal_selected_ = 0;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (tab_pressed) {
                if (net.role() == NetworkRole::Host) {
                    portal_action_mode_ = (portal_action_mode_ + 1) % 3;
                } else {
                    portal_action_mode_ = (portal_action_mode_ == 0) ? 1 : 0;
                }
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (up_pressed && !worlds.empty()) {
                portal_selected_ = (portal_selected_ + static_cast<int>(worlds.size()) - 1) %
                                   static_cast<int>(worlds.size());
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (down_pressed && !worlds.empty()) {
                portal_selected_ = (portal_selected_ + 1) % static_cast<int>(worlds.size());
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (enter_pressed && !worlds.empty()) {
                const int pick = portal_selected_;
                const WorldDefinition* chosen = worlds[static_cast<std::size_t>(pick)];
                portal_picker_open_ = false;
                menu_open_ = false;
                if (chosen) {
                    if (portal_action_mode_ == 0) {
                        // Diablo-style: drop a shared 3D Psychic Portal right in front of you!
                        net.drop_world_portal(chosen->code, adapter);
                    } else if (portal_action_mode_ == 2 && net.role() == NetworkRole::Host && !net.locked_map().empty()) {
                        adapter.play_sound_cue("MenuCancel");
                        adapter.show_hud_message(net.story_waiting() ? "[multiplayer] Everyone is waiting here for the story to start."
                                                                     : "[multiplayer] This round stays on its map. Stop the round first.");
                    } else if (portal_action_mode_ == 2 && net.role() == NetworkRole::Host) {
                        net.broadcast_warp(chosen->code, &adapter);
                        adapter.play_sound_cue("CensorPortalSwoosh");
                        net.send_chat("Host warping everyone to " + chosen->display_name + " (" + chosen->code + ")!");
                    } else if (chosen->code == "CAMA") {
                        net.return_to_main_hub(adapter);
                    } else {
                        net.goto_world(chosen->code, adapter);
                    }
                }
            }
        } else if (char_picker_open_) {
            const auto& chars = CharacterRegistry::builtins();
            const int total_c = static_cast<int>(chars.size());
            if (total_c > 0 && (char_picker_selected_ < 0 || char_picker_selected_ >= total_c)) {
                char_picker_selected_ = 0;
            }
            if (esc_pressed || f2_pressed) {
                char_picker_open_ = false;
                menu_open_ = false;
                adapter.play_sound_cue("MenuCancel");
            } else if (up_pressed && total_c > 0) {
                char_picker_selected_ = (char_picker_selected_ + total_c - 1) % total_c;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (down_pressed && total_c > 0) {
                char_picker_selected_ = (char_picker_selected_ + 1) % total_c;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (left_pressed && total_c > 0) {
                char_picker_selected_ = (char_picker_selected_ + total_c - 10) % total_c;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (right_pressed && total_c > 0) {
                char_picker_selected_ = (char_picker_selected_ + 10) % total_c;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (tab_pressed && total_c > 1) {
                const std::size_t ridx = (static_cast<std::size_t>(char_picker_selected_) + 13u +
                                          static_cast<std::size_t>(net.local_global_index() * 7u)) %
                                         static_cast<std::size_t>(total_c);
                char_picker_selected_ = static_cast<int>(ridx);
                char_picker_open_ = false;
                menu_open_ = false;
                if (net.try_switch_local_character(chars[ridx].id, adapter)) {
                    net.send_chat("Rolled random character: " + chars[ridx].display_name + "!");
                }
            } else if (enter_pressed && total_c > 0) {
                const auto& picked = chars[static_cast<std::size_t>(char_picker_selected_)];
                char_picker_open_ = false;
                menu_open_ = false;
                if (net.try_switch_local_character(picked.id, adapter)) {
                    net.send_chat("Switched character to " + picked.display_name + "!");
                }
            }
        } else if (emote_wheel_open_) {
            const int aimed = emote_pointer_.move(keys.mouse.dx, keys.mouse.dy, CoopNetworkManager::kEmoteWheelCount,
                                                  emote_wheel_selected_);
            if (!keys.focused || keys.mouse.lost_focus || adapter.is_in_cutscene() || adapter.get_current_level_code() != emote_wheel_level_) {
                close_emote_wheel();
            } else if (esc_pressed || b_pressed || keys.mouse.cancelled) {
                close_emote_wheel();
                adapter.play_sound_cue("MenuCancel");
            } else if (enter_pressed || space_pressed || keys.mouse.clicked) {
                emote_wheel_selected_ = aimed;
                close_emote_wheel();
                net.send_wheel_emote(emote_wheel_selected_, adapter);
                GameModeManager::award_merit(net, net.local_global_index(), MeritId::CampLegend, &adapter);
            } else if (right_pressed || down_pressed) {
                spin_emote_wheel(1, adapter);
            } else if (left_pressed || up_pressed) {
                spin_emote_wheel(CoopNetworkManager::kEmoteWheelCount - 1, adapter);
            } else if (aimed != emote_wheel_selected_) {
                emote_wheel_selected_ = aimed;
                adapter.play_sound_cue("MenuLetterToggle");
            }
        } else if (mode_picker_open_) {
            const auto modes = gm.list_modes(net);
            const int total = static_cast<int>(modes.size());
            mode_picker_selected_ = std::clamp(mode_picker_selected_, 0, total - 1);
            if (f2_pressed) {
                mode_picker_open_ = false;
                adapter.play_sound_cue("MenuCancel");
            } else if (esc_pressed || left_pressed) {
                mode_picker_open_ = false;
                open_menu(net, adapter);
            } else if (up_pressed || down_pressed) {
                mode_picker_selected_ = (mode_picker_selected_ + (down_pressed ? 1 : total - 1)) % total;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (enter_pressed) {
                const bool host = net.role() == NetworkRole::Host;
                mode_picker_open_ = false;
                gm.handle_chat_command(net, &adapter, (host ? "/mode " : "/vote ") +
                                                          modes[static_cast<std::size_t>(mode_picker_selected_)].id);
                if (host) {   // Start Round is next, at the top of the first page
                    menu_page_ = kPlayPage;
                    open_menu(net, adapter);
                } else {
                    adapter.play_sound_cue("MenuPopup");
                }
            }
        } else if (help_open_) {
            const auto& pages = help_pages();
            const int total = static_cast<int>(pages[static_cast<std::size_t>(help_page_)].lines.size());
            if (f2_pressed) {
                help_open_ = false;
                adapter.play_sound_cue("MenuCancel");
            } else if (esc_pressed) {
                help_open_ = false;
                open_menu(net, adapter);
            } else if (left_pressed || right_pressed) {
                const int n = static_cast<int>(pages.size());
                help_page_ = (help_page_ + (right_pressed ? 1 : n - 1)) % n;
                help_selected_ = 0;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (up_pressed || down_pressed) {
                help_selected_ = (help_selected_ + (down_pressed ? 1 : total - 1)) % total;
                adapter.play_sound_cue("MenuLetterToggle");
            }
        } else if (rules_open_) {
            const auto tabs = game_rules(net, gm);
            const int pages = static_cast<int>(tabs.size());
            const int total = static_cast<int>(tabs[static_cast<std::size_t>(rules_tab_)].rows.size());
            rules_selected_ = std::clamp(rules_selected_, 0, total - 1); // the host can change them meanwhile
            if (net.role() == NetworkRole::Disconnected) {
                rules_open_ = false;
            } else if (f2_pressed || (esc_pressed && !rules_from_menu_)) {
                rules_open_ = false;
                adapter.play_sound_cue("MenuCancel");
            } else if (esc_pressed) {
                rules_open_ = false;
                open_menu(net, adapter);
            } else if (left_pressed || right_pressed) {
                rules_tab_ = (rules_tab_ + (right_pressed ? 1 : pages - 1)) % pages;
                rules_selected_ = 0;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (up_pressed || down_pressed) {
                rules_selected_ = (rules_selected_ + (down_pressed ? 1 : total - 1)) % total;
                adapter.play_sound_cue("MenuLetterToggle");
            }
        } else if (menu_open_) {
            const auto actions = build_page_actions(net, gm);
            // Entries come and go, such as a vote starting. Stay on the one that was picked, so
            // Enter never runs something that just moved under the cursor.
            bool picked_gone = menu_selected_action_.has_value();
            for (std::size_t i = 0; menu_selected_action_ && i < actions.size(); ++i) {
                if (!actions[i].same(*menu_selected_action_)) continue;
                menu_selected_ = static_cast<int>(i);
                picked_gone = false;
            }
            menu_selected_ = std::clamp(menu_selected_, 0, std::max(0, static_cast<int>(actions.size()) - 1));
            // Up/Down picks, Left/Right changes page, Enter runs (1..9 shortcuts omitted to avoid overlapping in-game controls)
            if (esc_pressed || f2_pressed) {
                menu_open_ = false;
                leave_confirm_armed_ = false;
                adapter.play_sound_cue("MenuCancel");
            } else if (f3_pressed) {
                menu_open_ = false;
                leave_confirm_armed_ = false;
                chat_open_ = true;
                input_.clear();
                reset_tab_cycle();
                history_cursor_ = -1;
                adapter.play_sound_cue("MenuPopup");
            } else if (up_pressed && !actions.empty()) {
                menu_selected_ = (menu_selected_ + static_cast<int>(actions.size()) - 1) %
                                 static_cast<int>(actions.size());
                leave_confirm_armed_ = false;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (down_pressed && !actions.empty()) {
                menu_selected_ = (menu_selected_ + 1) % static_cast<int>(actions.size());
                leave_confirm_armed_ = false;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (left_pressed || right_pressed) {
                const int pages = menu_page_count(net);
                menu_page_ = (menu_page_ + (right_pressed ? 1 : pages - 1)) % pages;
                menu_selected_ = 0;
                menu_selected_action_.reset();
                leave_confirm_armed_ = false;
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (enter_pressed && picked_gone) {
                // The picked entry went away, such as a vote ending. This Enter only picks the one shown now.
                menu_selected_action_.reset();
                adapter.play_sound_cue("MenuLetterToggle");
            } else if (enter_pressed && !actions.empty()) {
                execute_menu_action(actions[static_cast<std::size_t>(menu_selected_)], net, gm, adapter);
            }
            // Remember what's under the cursor. Its page may have changed above.
            const auto shown = build_page_actions(net, gm);
            if (menu_selected_ < static_cast<int>(shown.size()) &&
                (!menu_selected_action_ || up_pressed || down_pressed || left_pressed || right_pressed)) {
                menu_selected_action_ = shown[static_cast<std::size_t>(menu_selected_)];
            }
        } else {
            if (f2_pressed) {
                open_menu(net, adapter);
            } else if (f3_pressed) {
                chat_open_ = true;
                input_.clear();
                reset_tab_cycle();
                history_cursor_ = -1;
                adapter.play_sound_cue("MenuPopup");
            } else if (slash_pressed && !keys.shift) {
                chat_open_ = true;
                input_ = "/";
                reset_tab_cycle();
                history_cursor_ = -1;
                adapter.play_sound_cue("MenuPopup");
            } else if (b_pressed) {
                open_emote_wheel(adapter);
            } else if (e_pressed && adapter.nearby_world_portal_slot() >= 0) {
                const int pslot = adapter.nearby_world_portal_slot();
                if (pslot >= 0 && pslot < static_cast<int>(kMaxPlayers)) {
                    net.enter_world_portal(static_cast<std::uint8_t>(pslot), adapter);
                }
            } else if (e_pressed && net.hub_warp_portal() && adapter.is_in_hub_portal()) {
                portal_picker_open_ = true;
                portal_category_ = static_cast<int>(WorldCategory::MentalWorldsI);
                portal_selected_ = 0;
                portal_action_mode_ = 1; // Solo Jump default inside Hub Portal; Tab changes it: Drop Portal / Party Warp
                adapter.play_sound_cue("MenuPopup");
            }
        }

        // The key that closed a panel is still down. The same as after the wheel: the player stays put
        // until it's up, so Space doesn't also jump and a click doesn't also punch.
        if (was_open && !locks_controls() && (keys.mouse.clicked || keys.mouse.held || keys.pick() || keys.back())) {
            emote_release_sec_ = kEmoteReleaseSec;
        }
        prev_ = keys;
        out_chat = build_chat_state(net, mods);
        out_menu = build_menu_state(net, gm);
        // Any panel takes the pop-up away. Typing in chat only hides it until it's sent.
        if (is_menu_open() || password_prompt_open_) popup_.dismiss();
        const std::string level = adapter.is_lua_ready() ? adapter.get_current_level_code() : std::string();
        popup_.tick(net, gm, !level.empty() && level != "STMU" && !adapter.is_in_cutscene() && !keys.game_menu &&
                                 !is_chat_open() && !is_menu_open() && !net.photo_mode(), dt_seconds);
        if (popup_.visible()) out_menu = build_popup(net, gm);
        out_chat.hint_line = hints_.text(std::move(out_chat.hint_line));
        out_menu.footer_hint = hints_.text(std::move(out_menu.footer_hint));
        out_menu.emote_wheel.footer_hint = hints_.text(std::move(out_menu.emote_wheel.footer_hint));
    }

    // Whether to keep new key, mouse and controller presses from the game. While a panel is open, Esc
    // would also open the pause menu behind it, and Enter or a click would act in the level.
    bool hides_game_keys() const { return panel_focused_ && (is_chat_open() || is_menu_open()); }

private:
    // A small card at the left that doesn't stop the player or take any keys
    QuickMenuOverlayState build_popup(const CoopNetworkManager& net, const GameModeManager& gm) const {
        QuickMenuOverlayState st;
        st.open = true;
        st.dock_left = true;
        st.notice = true;
        st.show_row_numbers = false;
        st.selected_index = -1;
        st.title = "RULES: " + gm.mode_label(net);
#ifdef __APPLE__
        st.footer_hint = (hints_.pad() ? std::string("L3+R3") : std::string("OPT+2")) + ": MENU, THEN READ THE RULES";
#else
        st.footer_hint = (hints_.pad() ? std::string("L3+R3") : std::string("F2")) + ": MENU, THEN READ THE RULES";
#endif
        for (const auto& r : popup_rows(net, gm)) {
            st.items.push_back(r.text);
            st.shortcuts.push_back(r.badge);
            st.section_breaks.push_back(r.group);
        }
        return st;
    }

    void open_rules(bool from_menu, EngineAdapter& adapter) {
        close_panels();
        rules_open_ = true;
        rules_from_menu_ = from_menu;
        rules_tab_ = 0;
        rules_selected_ = 0;
        adapter.play_sound_cue("MenuPopup");
    }

    void close_panels() {
        chat_open_ = menu_open_ = portal_picker_open_ = emote_wheel_open_ = char_picker_open_ = mode_picker_open_ = help_open_ = rules_open_ = false;
        leave_confirm_armed_ = false;
        input_.clear();
        reset_tab_cycle();
        history_cursor_ = -1;
    }

    void open_emote_wheel(EngineAdapter& adapter) {
        if (adapter.is_in_cutscene()) return;
        emote_wheel_open_ = true;
        emote_wheel_level_ = adapter.get_current_level_code();
        emote_pointer_.reset();
        adapter.play_sound_cue("MenuPopup");
    }

    void close_emote_wheel() {
        emote_wheel_open_ = false;
        emote_release_sec_ = kEmoteReleaseSec;
    }

    void spin_emote_wheel(int by, EngineAdapter& adapter) {
        emote_wheel_selected_ = (emote_wheel_selected_ + by) % CoopNetworkManager::kEmoteWheelCount;
        emote_pointer_.reset();
        adapter.play_sound_cue("MenuLetterToggle");
    }

    enum class MenuActionId {
        SwitchCharacter,
        BrowseCharacters,
        DropTownPortal,
        DropCuPortal,
        OpenWarpPortal,
        CloseMyPortal,
        EnterPortal,
        DropTeamCheckpoint,
        WarpToTeamCheckpoint,
        VisitCollectiveUnconscious,
        ReturnToHub,
        SaveCoopProgress,
        OpenChat,
        DropPing,
        QuickEmote,
        WarpToTeammate,
        ToggleSpectate,
        NextSpectateTarget,
        TogglePhotoMode,
        ToggleRadar,
        ToggleCompactHud,
        ShowLeaderboard,
        ShowMerits,
        CycleMeritTitle,
        StartReadyCheck,
        VoteYes,
        VoteNo,
        AcceptDuel,
        DeclineDuel,
        Unstuck,
        ToggleReady,
        ShowInvite,
        ChooseMode,
        CycleMode,
        CycleMatchWins,
        CycleAutoStart,
        CycleRoundBreak,
        ModeSetting,
        ShowLastRound,
        RollRandomMode,
        TogglePartyPlaylist,
        CycleChaosMutator,
        StartRound,
        NextBossStage,
        StopRound,
        SummonAll,
        ToggleCutscenes,
        ToggleFreeRoam,
        ToggleAllPowers,
        ToggleAllItems,
        TogglePlayerCollision,
        ToggleFriendlyFire,
        ToggleCoopRevive,
        ToggleHostMigration,
        ToggleSharedHealing,
        CycleGravity,
        CyclePlayerSpeed,
        CyclePlayerScale,
        ToggleOneHitKo,
        ToggleEnemiesAttack,
        ToggleAttackPassiveAnimals,
        TogglePeacefulAggressiveAnimals,
        ToggleSharedOption,
        StartCountdown,
        CycleDifficultyPreset,
        CycleEnemyDamage,
        CycleEnemyHealth,
        CycleEnemySpeed,
        ToggleHubPortal,
        CycleHideTime,
        ToggleCaughtSeekers,
        ToggleLobbyLock,
        ResetScores,
        LeaveMultiplayer,
        OpenInvites,
        InviteDiscord,
        CopyInvite,
        CopyCode,
        ToggleInvitePassword,
        OpenHelp,
        ReadRules,
        ShowRules,
        ToggleRulesPopup,
        PickChaos,
        PickTeam,
        ToggleChaosVote,
        PlaylistShare,
        BossTimes,
    };

    struct MenuAction {
        MenuActionId id;
        std::string label;
        std::string shortcut; // the key that does it anywhere, or what the setting is now
        int arg = 0;   // which mode setting or shared option

        bool same(const MenuAction& o) const { return id == o.id && arg == o.arg; }
    };

    // Where each action lives: page * 10 + section. Pages from kHostPage on are the host's.
    enum MenuPage : int { kPlayPage, kInvitePage, kCharacterPage, kTravelPage, kViewPage, kHostPage, kRulesPage, kMenuPages };
    static int menu_place(MenuActionId id) {
        using A = MenuActionId;
        switch (id) {
            case A::VoteYes: case A::VoteNo: case A::AcceptDuel: case A::DeclineDuel: case A::PickChaos: case A::PickTeam: case A::EnterPortal:
                return kPlayPage * 10;
            case A::OpenInvites:
                return kPlayPage * 10 + 1;
            case A::StartRound: case A::NextBossStage: case A::StopRound: case A::ChooseMode: case A::ReadRules: case A::ToggleReady:
                return kPlayPage * 10 + 2;
            case A::OpenChat: case A::QuickEmote: case A::DropPing: case A::WarpToTeammate: case A::ToggleSpectate:
            case A::NextSpectateTarget:
                return kPlayPage * 10 + 3;
            case A::SaveCoopProgress: case A::Unstuck: case A::OpenHelp: case A::LeaveMultiplayer:
                return kPlayPage * 10 + 4;
            case A::InviteDiscord: case A::CopyInvite: case A::CopyCode: case A::ShowInvite:
                return kInvitePage * 10;
            case A::ToggleLobbyLock: case A::ToggleInvitePassword:
                return kInvitePage * 10 + 1;
            case A::BrowseCharacters: case A::SwitchCharacter:
                return kCharacterPage * 10;
            case A::ShowMerits: case A::CycleMeritTitle:
                return kCharacterPage * 10 + 1;
            case A::DropTownPortal: case A::DropCuPortal: case A::OpenWarpPortal: case A::CloseMyPortal:
                return kTravelPage * 10 + 1;
            case A::DropTeamCheckpoint: case A::WarpToTeamCheckpoint:
                return kTravelPage * 10 + 2;
            case A::VisitCollectiveUnconscious: case A::ReturnToHub:
                return kTravelPage * 10;
            case A::ShowLastRound: case A::ShowLeaderboard: case A::BossTimes:
                return kViewPage * 10;
            case A::ToggleRadar: case A::ToggleCompactHud: case A::TogglePhotoMode:
                return kViewPage * 10 + 1;
            case A::CycleMode: case A::RollRandomMode: case A::TogglePartyPlaylist: case A::CycleMatchWins: case A::CycleAutoStart: case A::CycleRoundBreak: case A::CycleChaosMutator:
            case A::ToggleChaosVote:
                return kHostPage * 10;
            case A::PlaylistShare:
                return kHostPage * 10 + 3;
            case A::ModeSetting: case A::CycleHideTime: case A::ToggleCaughtSeekers:
                return kHostPage * 10 + 1;
            case A::ToggleHostMigration: case A::ShowRules: case A::ToggleRulesPopup:
            case A::SummonAll: case A::StartReadyCheck: case A::StartCountdown: case A::ResetScores:
                return kHostPage * 10 + 2;
            case A::TogglePlayerCollision: case A::ToggleFriendlyFire: case A::ToggleCoopRevive: case A::ToggleSharedHealing:
            case A::CycleGravity: case A::CyclePlayerSpeed: case A::CyclePlayerScale: case A::ToggleOneHitKo: case A::ToggleSharedOption:
                return kRulesPage * 10 + 1;
            case A::ToggleEnemiesAttack: case A::ToggleAttackPassiveAnimals: case A::TogglePeacefulAggressiveAnimals:
            case A::CycleDifficultyPreset: case A::CycleEnemyDamage: case A::CycleEnemyHealth: case A::CycleEnemySpeed:
                return kRulesPage * 10 + 2;
            default:
                return kRulesPage * 10;
        }
    }
    // Order inside the Game Mode group. Everything else keeps the order it's added in.
    static int menu_rank(MenuActionId id) {
        switch (id) {
            case MenuActionId::ChooseMode: return 1;
            case MenuActionId::ReadRules: return 2;
            case MenuActionId::ToggleReady: return 3;
            default: return 0;
        }
    }
    static const char* menu_section_title(int place) {
        switch (place) {
            case kPlayPage * 10: return "WAITING FOR YOU";
            case kPlayPage * 10 + 1: return "FRIENDS";
            case kPlayPage * 10 + 2: return "GAME MODE";
            case kPlayPage * 10 + 3: return "TOGETHER";
            case kPlayPage * 10 + 4: return "GAME";
            case kInvitePage * 10: return "INVITE";
            case kInvitePage * 10 + 1: return "ROOM";
            case kCharacterPage * 10: return "CHARACTER";
            case kCharacterPage * 10 + 1: return "MERITS";
            case kTravelPage * 10: return "GO TO";
            case kTravelPage * 10 + 1: return "PORTALS";
            case kTravelPage * 10 + 2: return "CHECKPOINT";
            case kViewPage * 10: return "SCORES";
            case kViewPage * 10 + 1: return "HUD";
            case kHostPage * 10: return "GAME MODE";
            case kHostPage * 10 + 1: return "THIS MODE";
            case kHostPage * 10 + 2: return "EVERYONE";
            case kHostPage * 10 + 3: return "IN THE PLAYLIST";
            case kRulesPage * 10: return "WORLD";
            case kRulesPage * 10 + 1: return "PLAYERS";
            case kRulesPage * 10 + 2: return "ENEMIES";
            default: return "";
        }
    }
    static const char* menu_page_name(int page) {
        static constexpr const char* kNames[kMenuPages] = {"PLAY", "INVITE", "CHARACTER", "TRAVEL", "VIEW", "MATCH", "RULES"};
        return kNames[page];
    }
    // One line about the highlighted entry
    std::string menu_help(const MenuAction& action, const CoopNetworkManager& net) const {
        using A = MenuActionId;
        const bool host = net.role() == NetworkRole::Host;
        switch (action.id) {
            case A::VoteYes: case A::VoteNo: return "The group is voting. Pick your answer.";
            case A::AcceptDuel: case A::DeclineDuel: return "Someone wants a one-on-one duel with you.";
            case A::OpenInvites: return "Invite on Discord, or copy an invite to send any way you like.";
            case A::StartRound: return "Starts the round for everyone, or starts it over.";
            case A::NextBossStage: return "Moves everyone on to the next boss.";
            case A::StopRound: return "Ends this round without a winner.";
            case A::ChooseMode: return host ? "Pick what everyone plays, from the full list." : "Suggest a mode. Everyone gets to vote on it.";
            case A::ReadRules: return "How this mode works, and everything the host has set.";
            case A::ShowRules: return "Shows everyone the rules pop-up now.";
            case A::ToggleRulesPopup: return "Shows players the rules when they join, or when the mode or rules change.";
            case A::ToggleReady: return "Tells the group you're ready to start.";
            case A::OpenChat: return "Talk to everyone, or type / for commands.";
            case A::QuickEmote: return "Pick an animation and a voice line for the others to see.";
            case A::DropPing: return "Marks this spot for everyone.";
            case A::WarpToTeammate: return "Takes you to a teammate, in their world too.";
            case A::ToggleSpectate: return "Watch a teammate play. Pick it again to stop.";
            case A::NextSpectateTarget: return "Watch the next player in this map.";
            case A::SaveCoopProgress: {
                if (!net.story_has_slot()) return "This story isn't being saved. Pick this to keep it in an empty slot.";
                const std::string when = CoopSaveStore::ago(net.story_saved_at(), CoopSaveStore::now_epoch());
                return (when.empty() ? std::string() : "Saved " + when + ". ") + "It also saves by itself every minute, and when you leave.";
            }
            case A::Unstuck: return "Moves you to a safe spot when you're stuck.";
            case A::OpenHelp: return "How to play, the hotkeys, chat commands and what each mode is.";
            case A::LeaveMultiplayer:
                if (leave_confirm_armed_) return "Pick it once more to leave.";
                return host ? "Back to the main menu. This closes the game for everyone in it." : "Back to the main menu. The others keep playing.";
            case A::InviteDiscord:
                if (!discord_ || !discord_->invites_on()) return "Discord is off. Turn it on from the main menu: Profile & Options, then Options.";
                if (discord_->link() != DiscordLink::Connected) return "Open the Discord app on this computer. This can take half a minute to notice.";
                return "Opens Discord's list of friends and channels. Pick who to invite there.";
            case A::CopyInvite: return "Send it to friends. They copy it, then pick Join by Code in Join a Game.";
            case A::CopyCode: return "Friends can type this in Join a Game, Join by Code.";
            case A::ShowInvite:
                return net.relay_enabled() ? "Your room isn't online yet. This takes a few seconds."
                                           : "Friends on your network find it in Join a Game, Local. To play online, host an online room.";
            case A::ToggleInvitePassword:
                return net.invites_include_password() ? "Invited friends skip typing it. Anyone who gets the invite can join."
                                                      : "Friends type the password, even with an invite.";
            case A::ToggleLobbyLock: return "While it's locked, nobody new can join.";
            case A::BrowseCharacters: return "See the whole list and pick who you play as.";
            case A::SwitchCharacter: return "Changes you to the next character in the list.";
            case A::ShowMerits: return "Achievements you've earned this session.";
            case A::CycleMeritTitle: return "The title shown with your name.";
            case A::DropTownPortal: return "Opens a portal to camp that everyone can use.";
            case A::DropCuPortal: return "Opens a door to the Collective Unconscious that everyone can use.";
            case A::OpenWarpPortal: return "Pick any world, then open a portal there or go straight in.";
            case A::EnterPortal: return "Takes you where it leads.";
            case A::CloseMyPortal: return "Removes the portal you opened.";
            case A::DropTeamCheckpoint: return "Marks a spot here that the group can come back to.";
            case A::WarpToTeamCheckpoint: return "Takes you to the group's checkpoint.";
            case A::VisitCollectiveUnconscious: return "Goes to the room with a door to every mind.";
            case A::ReturnToHub: return net.is_coop_gated() && !net.server_is_dedicated()
                ? "Takes the whole group back to camp." : "Leaves this world and goes to camp.";
            case A::ShowLastRound: return "Who won the last round, and the scores.";
            case A::ShowLeaderboard: return "Scores for everyone since the session started.";
            case A::TogglePhotoMode: return "Hides everything on screen for a clean screenshot.";
            case A::ToggleRadar: return "The compass that points to other players.";
            case A::ToggleCompactHud: return "A smaller HUD that covers less of the screen.";
            case A::CycleMode: return "Changes everyone to the next mode in the list.";
            case A::RollRandomMode: return "Picks a party mode at random.";
            case A::TogglePartyPlaylist: return "Plays one party mode after another by itself.";
            case A::CycleAutoStart: return "The host starts the round, or it starts by itself once this many players are here.";
            case A::CycleRoundBreak: return "The time before the next round starts by itself, or the host starts each one.";
            case A::CycleMatchWins: return "How many rounds win the match. Off keeps going round after round.";
            case A::CycleChaosMutator: return "A set of silly rules for everyone. /chaos stacks two of them.";
            case A::ToggleChaosVote: return "After each round, everyone picks the next one's silly rules.";
            case A::PickTeam: return "The side you want from the next round. Teams are kept even.";
            case A::PickChaos: return "The next round's silly rules. The most picks win.";
            case A::PlaylistShare: return "Whether the Party Playlist plays it, or plays it twice as often.";
            case A::BossTimes: return "Your group's best times for the bosses picked now.";
            case A::ModeSetting: case A::CycleHideTime: case A::ToggleCaughtSeekers: return "A setting for this mode only. Enter changes it.";
            case A::SummonAll: return "Brings every player to where you are.";
            case A::StartReadyCheck: return "Asks everyone if they're ready, for 20 seconds.";
            case A::StartCountdown: return "Shows 3, 2, 1, GO on everyone's screen.";
            case A::ResetScores: return "Sets everyone's score back to zero.";
            case A::ToggleFreeRoam: return "Opens every area now, instead of as the story reaches them.";
            case A::ToggleCutscenes: return "Whether story scenes play for the group.";
            case A::ToggleAllPowers: return "Gives everyone all eight PSI powers now.";
            case A::ToggleAllItems: return "Gives everyone the key items, and opens the Collective Unconscious doors.";
            case A::ToggleHubPortal: return "A portal at camp that leads to any world.";
            case A::TogglePlayerCollision: return "Whether players bump into each other or pass through.";
            case A::ToggleFriendlyFire: return "Whether players can hurt each other.";
            case A::ToggleHostMigration: return "Another player becomes the host when you leave. Off ends the game for everyone.";
            case A::ToggleCoopRevive: return "Teammates can pick you up when you're knocked out.";
            case A::ToggleSharedHealing: return "Health one player picks up heals the whole group.";
            case A::CycleGravity: case A::CyclePlayerSpeed: case A::CyclePlayerScale: return "Changes it for everyone. Enter steps through the choices.";
            case A::ToggleOneHitKo: return "One hit knocks you out.";
            case A::ToggleSharedOption: return shared_options()[static_cast<std::size_t>(action.arg)].help;
            case A::ToggleEnemiesAttack: return "Off makes enemies leave everyone alone.";
            case A::ToggleAttackPassiveAnimals: return "Whether players can hurt harmless animals.";
            case A::TogglePeacefulAggressiveAnimals: return "On makes bears, cougars and other dangerous animals leave you alone.";
            case A::CycleDifficultyPreset: return "Sets the damage, health and speed below together.";
            case A::CycleEnemyDamage: case A::CycleEnemyHealth: case A::CycleEnemySpeed: return "Fine-tunes the enemies. Enter steps through the choices.";
        }
        return {};
    }
    static int menu_page_count(const CoopNetworkManager& net) {
        return net.role() == NetworkRole::Host ? static_cast<int>(kMenuPages) : static_cast<int>(kHostPage);
    }

    std::vector<MenuAction> build_page_actions(const CoopNetworkManager& net, const GameModeManager& gm) const {
        std::vector<MenuAction> page;
        for (auto& action : build_menu_actions(net, gm)) {
            if (menu_place(action.id) / 10 == menu_page_) page.push_back(std::move(action));
        }
        std::stable_sort(page.begin(), page.end(), [](const MenuAction& a, const MenuAction& b) {
            return menu_place(a.id) * 10 + menu_rank(a.id) < menu_place(b.id) * 10 + menu_rank(b.id);
        });
        return page;
    }

    void open_menu(const CoopNetworkManager& net, EngineAdapter& adapter) {
        menu_open_ = true;
        leave_confirm_armed_ = false;
        // Something waiting for an answer is on the first page.
        const auto& g = net.session().global_sync_table();
        const auto on = [&](const char* key) {
            const auto v = g.get(key);
            return v && std::holds_alternative<bool>(*v) && std::get<bool>(*v);
        };
        const auto duel = g.get("duelState");
        const bool asked = on("voteActive") || on("readyCheckActive") ||
                           !GameModeManager::chaos_choices(net).empty() ||
                           (duel && std::holds_alternative<std::int64_t>(*duel) && std::get<std::int64_t>(*duel) == 1);
        // So is the portal the player stands at, for a controller, which has no E
        near_portal_ = adapter.nearby_world_portal_slot();
        if (asked || near_portal_ >= 0 || menu_page_ >= menu_page_count(net)) menu_page_ = kPlayPage;
        menu_selected_ = 0;
        menu_selected_action_.reset();
        adapter.play_sound_cue("MenuPopup");
    }

    // True on the press, then again while it's held.
    static bool repeat_key(bool held, bool pressed, float dt, float& held_sec) {
        constexpr float kDelay = 0.35f, kEvery = 0.07f;
        if (!held || pressed) {
            held_sec = 0.0f;
            return pressed;
        }
        held_sec += std::clamp(dt, 0.0f, 0.1f);
        if (held_sec < kDelay) return false;
        held_sec -= kEvery;
        return true;
    }

    void reset_tab_cycle() {
        tab_active_ = false;
        tab_candidates_.clear();
        tab_index_ = 0;
    }

    static std::string trim_spaces(const std::string& s) {
        const auto start = s.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) return {};
        const auto end = s.find_last_not_of(" \t\r\n");
        return s.substr(start, end - start + 1);
    }

    static std::string to_lower_copy(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (unsigned char c : s) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
        return out;
    }

    static bool read_keep_cutscenes(const CoopNetworkManager& net) {
        auto v = net.session().global_sync_table().get("keep_cutscenes");
        if (v && std::holds_alternative<bool>(*v)) {
            return std::get<bool>(*v);
        }
        return false;
    }

    std::vector<MenuAction> build_menu_actions(const CoopNetworkManager& net,
                                               const GameModeManager& gm) const {
        std::vector<MenuAction> items;
        const auto& cdef = CharacterRegistry::find_by_id(net.local_character());
        const GameMode mode = gm.current_mode(net);
        const bool is_host = (net.role() == NetworkRole::Host);
#ifdef __APPLE__
        const char* kChatKey   = "OPT+3";
        const char* kEmoteKey  = "OPT+4";
        const char* kPingKey   = "OPT+5";
        const char* kCharKey   = "OPT+6";
        const char* kWarpKey   = "OPT+7";
        const char* kSummonKey = "OPT+8";
        const char* kRoundKey  = "OPT+0";
        const char* kModeKey   = "OPT+-";
        const char* kLeaveKey  = "OPT+DEL";
#else
        const char* kChatKey   = "F3";
        const char* kEmoteKey  = "F4";
        const char* kPingKey   = "F5";
        const char* kCharKey   = "F6";
        const char* kWarpKey   = "F7";
        const char* kSummonKey = "F8";
        const char* kRoundKey  = "F10";
        const char* kModeKey   = "F11";
        const char* kLeaveKey  = "F12";
#endif

        const auto& me = net.session().network_players()[net.local_global_index()];
        items.push_back({MenuActionId::BrowseCharacters, "Choose a Character", cdef.display_name});
        items.push_back({MenuActionId::SwitchCharacter, "Next Character", kCharKey});
        const bool lead_travel = !net.follows_story_host();
        if (lead_travel && !me.level_code.empty() && me.level_code != "CAMA") {
            items.push_back({MenuActionId::DropTownPortal, "Open a Portal to Camp", ""});
        }
        if (lead_travel && (net.are_all_areas_unlocked() || net.unlock_all_items())) {
            items.push_back({MenuActionId::DropCuPortal, "Open a Door to the Collective Unconscious", ""});
            items.push_back({MenuActionId::VisitCollectiveUnconscious, "Collective Unconscious", ""});
        }
        if (lead_travel && (net.hub_warp_portal() || (net.are_all_areas_unlocked() && is_host))) {
            items.push_back({MenuActionId::OpenWarpPortal, "Open a Portal to Any World...", ""});
        }
        if (lead_travel && near_portal_ >= 0 && near_portal_ < static_cast<int>(kMaxPlayers)) {
            if (const auto portal = net.active_world_portal(static_cast<std::uint8_t>(near_portal_)); portal && portal->source_level == me.level_code) {
                items.push_back({MenuActionId::EnterPortal, "Enter " + portal->owner_name + "'s Portal", "E", near_portal_});
            }
        }
        if (net.active_world_portal(net.local_global_index()).has_value()) {
            items.push_back({MenuActionId::CloseMyPortal, "Close My Portal", ""});
        }
        if (!me.level_code.empty() && !net.is_teleport_blocked_by_mode()) {
            items.push_back({MenuActionId::DropTeamCheckpoint, "Set a Checkpoint Here", ""});
            if (auto cp = net.active_team_checkpoint(); cp && cp->level_code == me.level_code) {
                items.push_back({MenuActionId::WarpToTeamCheckpoint, "Go to " + cp->owner_name + "'s Checkpoint", ""});
            }
        }
        if (lead_travel && !me.level_code.empty() && me.level_code != "CAMA") {
            items.push_back({MenuActionId::ReturnToHub, "Camp", ""});
        }
        if (is_host && mode == GameMode::Coop) {
            items.push_back({MenuActionId::SaveCoopProgress, "Save the Story",
                             net.story_has_slot() ? CoopSaveStore::slot_name(net.coop_save_slot()) : std::string("NOT SAVED")});
        }
        items.push_back({MenuActionId::OpenChat, "Chat", kChatKey});
        items.push_back({MenuActionId::DropPing, "Mark This Spot", kPingKey});
        items.push_back({MenuActionId::QuickEmote, "Emotes", "B"});
        items.push_back({MenuActionId::WarpToTeammate, "Go to a Teammate", kWarpKey});
        items.push_back({MenuActionId::ToggleSpectate, net.is_spectating() ? "Stop Watching " + net.spectate_target_name() : std::string("Watch a Teammate"), ""});
        if (net.is_spectating()) {
            int same_lvl_peers = 0;
            const auto& nps = net.session().network_players();
            for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                if (i != net.local_global_index() && nps[i].connected && nps[i].level_code == me.level_code) {
                    ++same_lvl_peers;
                }
            }
            if (same_lvl_peers >= 2) {
                items.push_back({MenuActionId::NextSpectateTarget, "Watch the Next Player", std::to_string(same_lvl_peers) + " HERE"});
            }
        }
        items.push_back({MenuActionId::TogglePhotoMode, std::string("Photo Mode: ") + (net.photo_mode() ? "ON" : "OFF"), ""});
        items.push_back({MenuActionId::ToggleRadar, std::string("Compass Radar: ") + (net.show_radar() ? "ON" : "OFF"), ""});
        items.push_back({MenuActionId::ToggleCompactHud, std::string("Compact HUD: ") + (net.compact_hud() ? "ON" : "OFF"), ""});
        items.push_back({MenuActionId::ShowLeaderboard, "Leaderboard", ""});
        {
            const std::int64_t mcnt = GameModeManager::count_player_merits(net, net.local_global_index());
            items.push_back({MenuActionId::ShowMerits, "My Merits", std::to_string(mcnt) + "/" + std::to_string(GameModeManager::kMeritCount)});
            if (mcnt > 0) {
                auto tv = net.session().player_sync_table(net.local_global_index()).get("meritTitle");
                const std::string cur_t = (tv && std::holds_alternative<std::string>(*tv)) ? std::get<std::string>(*tv) : "";
                items.push_back({MenuActionId::CycleMeritTitle, "My Title", cur_t.empty() ? std::string("NONE") : cur_t});
            }
        }
        bool ready_check_shown = false;
        {
            auto rca = net.session().global_sync_table().get("readyCheckActive");
            if (rca && std::holds_alternative<bool>(*rca) && std::get<bool>(*rca)) {
                ready_check_shown = true;
                items.push_back({MenuActionId::ToggleReady, net.local_ready() ? "You: READY" : "I'm Ready", ""});
            }
        }
        {
            auto va = net.session().global_sync_table().get("voteActive");
            if (va && std::holds_alternative<bool>(*va) && std::get<bool>(*va)) {
                auto vl = net.session().global_sync_table().get("voteLabel");
                const std::string lbl = (vl && std::holds_alternative<std::string>(*vl)) ? std::get<std::string>(*vl) : "Vote";
                items.push_back({MenuActionId::VoteYes, "Vote YES: " + lbl, ""});
                items.push_back({MenuActionId::VoteNo, "Vote NO: " + lbl, ""});
            }
        }
        {
            auto ds = net.session().global_sync_table().get("duelState");
            auto dp2 = net.session().global_sync_table().get("duelP2");
            if (ds && std::holds_alternative<std::int64_t>(*ds) && std::get<std::int64_t>(*ds) == 1 &&
                dp2 && std::holds_alternative<std::int64_t>(*dp2) &&
                std::get<std::int64_t>(*dp2) == static_cast<std::int64_t>(net.local_global_index())) {
                auto p1n = net.session().global_sync_table().get("duelP1Name");
                const std::string chal = (p1n && std::holds_alternative<std::string>(*p1n)) ? std::get<std::string>(*p1n) : "Challenger";
                items.push_back({MenuActionId::AcceptDuel, "Accept " + chal + "'s Duel", ""});
                items.push_back({MenuActionId::DeclineDuel, "Decline the Duel", ""});
            }
        }
        {
            const auto choices = GameModeManager::chaos_choices(net);
            for (std::size_t i = 1; i <= choices.size(); ++i) {   // normal rules, choice 0, last
                const auto n = i % choices.size();
                items.push_back({MenuActionId::PickChaos, "Next Round: " + choices[n].name,
                                 choices[n].votes ? std::to_string(choices[n].votes) + (choices[n].votes == 1 ? " PICK" : " PICKS") : std::string(),
                                 static_cast<int>(n)});
            }
        }
        if (gm.mode_has_teams(net)) {
            const char* sides[] = {"Any", "Red", "Blue"};
            items.push_back({MenuActionId::PickTeam, std::string("My Team: ") + sides[GameModeManager::picked_team(net, net.local_global_index())], ""});
        }
        items.push_back({MenuActionId::Unstuck, "I'm Stuck", ""});
        if (!ready_check_shown) {
            items.push_back({MenuActionId::ToggleReady, net.local_ready() ? "You: READY" : "I'm Ready", ""});
        }
        {
            // The room's code works once the server has it (a code already in use is someone else's room)
            const bool online = net.relay_enabled() && !net.room_code().empty() &&
                                (is_host ? net.relay_registered() : net.is_connected());
            items.push_back({MenuActionId::OpenInvites, "Invite Friends...", online ? net.room_code() : std::string()});
            if (online) {
                const char* link = !discord_ || !discord_->invites_on() ? "OFF"
                                   : discord_->link() == DiscordLink::Connected ? "CONNECTED" : "NOT RUNNING";
                items.push_back({MenuActionId::InviteDiscord, "Invite on Discord", link});
                if (is_host) items.push_back({MenuActionId::CopyInvite, "Copy Invite", ""});
                items.push_back({MenuActionId::CopyCode, "Copy Room Code", net.room_code()});
                if (net.has_room_password()) {
                    items.push_back({MenuActionId::ToggleInvitePassword,
                                     std::string("Invites Include Password: ") + (net.invites_include_password() ? "ON" : "OFF"), ""});
                }
            } else {
                items.push_back({MenuActionId::ShowInvite, "How Friends Can Join", net.relay_enabled() ? "GOING ONLINE" : "LOCAL GAME"});
            }
        }

        items.push_back({MenuActionId::ChooseMode, is_host ? "Choose a Mode..." : "Vote for a Mode...", gm.mode_label(net)});
        items.push_back({MenuActionId::ReadRules, "Read the Rules...", ""});
        if (const auto last = net.session().global_sync_table().get("lastRound");
            last && std::holds_alternative<std::string>(*last) && !std::get<std::string>(*last).empty()) {
            items.push_back({MenuActionId::ShowLastRound, "Last Round's Results", ""});
        }
        if (is_host && mode == GameMode::BossRush) items.push_back({MenuActionId::BossTimes, "Best Boss Rush Times", ""});
        if (is_host) {
            if (mode != GameMode::Coop && mode != GameMode::FreeRoam) {
                items.push_back({MenuActionId::CycleAutoStart, "Start a Round",
                                 gm.rules().auto_start_players ? std::to_string(gm.rules().auto_start_players) + " PLAYERS" : std::string("HOST STARTS")});
            }
            if (mode != GameMode::Coop && mode != GameMode::FreeRoam && mode != GameMode::BossRush) {
                items.push_back({MenuActionId::CycleRoundBreak, "Break Between Rounds",
                                 gm.rules().round_break_sec ? std::to_string(gm.rules().round_break_sec) + " S" : std::string("HOST STARTS")});
            }
            items.push_back({MenuActionId::CycleMatchWins, "Win the Match", gm.rules().match_wins ? "FIRST TO " + std::to_string(gm.rules().match_wins) : std::string("OFF")});
            for (int i = 0; i < GameModeManager::kSettingCount; ++i) {
                const auto& def = GameModeManager::mode_settings()[static_cast<std::size_t>(i)];
                if (def.mode != mode) continue;
                char value[32];
                std::snprintf(value, sizeof(value), "%g", static_cast<double>(gm.setting(static_cast<GameModeManager::SettingId>(i))));
                const bool on_off = def.min == 0.0f && def.max == 1.0f;
                items.push_back({MenuActionId::ModeSetting, def.label,
                                 on_off ? std::string(value[0] == '0' ? "OFF" : "ON") : std::string(value) + def.unit, i});
            }
            items.push_back({MenuActionId::CycleMode, "Next Mode", kModeKey});
            items.push_back({MenuActionId::RollRandomMode, "Random Party Mode", ""});
            {
                auto pl = net.session().global_sync_table().get("playlistMode");
                const std::string pstr = (pl && std::holds_alternative<std::string>(*pl)) ? std::get<std::string>(*pl) : "";
                items.push_back({MenuActionId::TogglePartyPlaylist, "Party Playlist", pstr.empty() ? std::string("OFF") : pstr});
                if (!pstr.empty()) {
                    const auto names = gm.list_modes(net);
                    const auto modes = gm.playlist_modes();
                    for (std::size_t i = 0; i < modes.size(); ++i) {
                        const auto it = std::find_if(names.begin(), names.end(), [&](const GameModeInfo& m) { return m.id == modes[i]; });
                        static constexpr const char* kShares[] = {"OUT", "IN", "TWICE AS OFTEN"};
                        items.push_back({MenuActionId::PlaylistShare, it == names.end() ? modes[i] : it->name,
                                         kShares[gm.playlist_share(modes[i])], static_cast<int>(i)});
                    }
                }
            }
            {
                auto cm = net.session().global_sync_table().get("chaosMutator");
                const std::string cstr = (cm && std::holds_alternative<std::string>(*cm)) ? std::get<std::string>(*cm) : "";
                items.push_back({MenuActionId::CycleChaosMutator, "Chaos Rules",
                                 cstr.empty() ? std::string("OFF") : cstr.substr(0, std::min<std::size_t>(24, cstr.find(" (")))});
                items.push_back({MenuActionId::ToggleChaosVote, "Vote for Chaos Rules", gm.chaos_vote_enabled() ? "ON" : "OFF"});
            }
            if (net.story_waiting()) {
                items.push_back({MenuActionId::StartRound, "Start the Story Now", kRoundKey});
            } else if (mode != GameMode::Coop && mode != GameMode::FreeRoam) {
                items.push_back({MenuActionId::StartRound, mode == GameMode::BossRush ? "Start Boss Rush" : "Start Round", kRoundKey});
                const RoundState rs = gm.round_state(net);
                if (mode == GameMode::BossRush && rs == RoundState::Active) {
                    items.push_back({MenuActionId::NextBossStage, "Next Boss", ""});
                }
                if (rs == RoundState::Hiding || rs == RoundState::Active) {
                    items.push_back({MenuActionId::StopRound, "Stop the Round", ""});
                }
            }
            items.push_back({MenuActionId::SummonAll, "Bring Everyone Here", kSummonKey});
            {
                auto rca = net.session().global_sync_table().get("readyCheckActive");
                const bool rc_on = rca && std::holds_alternative<bool>(*rca) && std::get<bool>(*rca);
                items.push_back({MenuActionId::StartReadyCheck, rc_on ? "Cancel the Ready Check" : "Start a Ready Check", ""});
            }
            items.push_back({MenuActionId::ToggleHostMigration, std::string("New Host When You Leave: ") + (net.host_migration() ? "ON" : "OFF"), ""});
            items.push_back({MenuActionId::ShowRules, "Show Everyone the Rules", ""});
            items.push_back({MenuActionId::ToggleRulesPopup, std::string("Rules Pop-Up: ") + (net.rules_popup() ? "ON" : "OFF"), ""});
            const bool keep_cs = read_keep_cutscenes(net);
            if (mode == GameMode::Coop) {
                items.push_back({MenuActionId::ToggleFreeRoam, std::string("Unlock All Areas: ") + (net.free_roam_override() ? "ON" : "OFF"), ""});
                items.push_back({MenuActionId::ToggleCutscenes, std::string("Story Cutscenes: ") + (keep_cs ? "ON" : "OFF"), ""});
                items.push_back({MenuActionId::ToggleAllPowers, std::string("Unlock All PSI Powers: ") + (net.unlock_all_powers() ? "ON" : "OFF"), ""});
                items.push_back({MenuActionId::ToggleAllItems, std::string("Unlock All Key Items: ") + (net.unlock_all_items() ? "ON" : "OFF"), ""});
            } else {
                items.push_back({MenuActionId::ToggleHubPortal, std::string("Warp Portal at Camp: ") + (net.hub_warp_portal() ? "ON" : "OFF"), ""});
                if (mode == GameMode::HideAndSeek) {
                    items.push_back({MenuActionId::CycleHideTime, "Hiding Countdown", std::to_string(static_cast<int>(gm.rules().hide_time_sec)) + " s"});
                    items.push_back({MenuActionId::ToggleCaughtSeekers, std::string("Caught Hiders Become Seekers: ") + (gm.rules().caught_join_seekers ? "ON" : "OFF"), ""});
                }
            }
            items.push_back({MenuActionId::TogglePlayerCollision, std::string("Player Collision: ") + (net.player_collision() ? "ON" : "OFF"), ""});
            items.push_back({MenuActionId::ToggleFriendlyFire, std::string("Friendly Fire: ") + (net.friendly_fire() ? "ON" : "OFF"), ""});
            if (mode == GameMode::Coop || mode == GameMode::BossRush) {
                items.push_back({MenuActionId::ToggleCoopRevive, std::string("Psychic Revive: ") + (net.coop_revive() ? "ON" : "OFF"), ""});
                items.push_back({MenuActionId::ToggleSharedHealing, std::string("Shared Healing: ") + (net.shared_healing() ? "ON" : "OFF"), ""});
            }
            const int gpct = net.gravity_pct();
            const int spct = net.player_speed_pct();
            std::string grav_lbl = std::to_string(gpct) + "%";
            if (gpct == 50) grav_lbl = "50% Moon";
            else if (gpct == 100) grav_lbl = "100% Normal";
            else if (gpct == 150) grav_lbl = "150% Heavy";
            std::string spd_lbl = std::to_string(spct) + "%";
            if (spct == 100) spd_lbl = "100% Normal";
            else if (spct == 150) spd_lbl = "150% Turbo";
            else if (spct == 200) spd_lbl = "200% Hyper";
            items.push_back({MenuActionId::CycleGravity, "Gravity", grav_lbl});
            items.push_back({MenuActionId::CyclePlayerSpeed, "Player Speed", spd_lbl});
            const int scpct = net.player_scale_pct();
            std::string scl_lbl = std::to_string(scpct) + "%";
            if (scpct <= 60) scl_lbl = std::to_string(scpct) + "% Tiny";
            else if (scpct == 100) scl_lbl = "100% Normal";
            else if (scpct >= 150) scl_lbl = std::to_string(scpct) + "% Giant";
            items.push_back({MenuActionId::CyclePlayerScale, "Player Size", scl_lbl});
            items.push_back({MenuActionId::ToggleOneHitKo, std::string("One-Hit KO: ") + (net.one_hit_ko() ? "ON" : "OFF"), ""});
            items.push_back({MenuActionId::ToggleEnemiesAttack, std::string("Enemies Attack: ") + (net.enemies_attack() ? "ON" : "OFF"), ""});
            items.push_back({MenuActionId::ToggleAttackPassiveAnimals, std::string("Attack Passive Animals: ") + (net.attack_passive_animals() ? "ON" : "OFF"), ""});
            items.push_back({MenuActionId::TogglePeacefulAggressiveAnimals, std::string("Peaceful Aggressive Animals: ") + (net.peaceful_aggressive_animals() ? "ON" : "OFF"), ""});
            for (std::size_t i = 0; i < kSharedOptionCount; ++i) {
                items.push_back({MenuActionId::ToggleSharedOption,
                                 std::string(shared_options()[i].label) + (net.shared_option(i) ? ": ON" : ": OFF"), "",
                                 static_cast<int>(i)});
            }
            items.push_back({MenuActionId::StartCountdown, "Start a 3-2-1 Countdown", ""});
            const int edmg = net.enemy_damage_pct();
            const int ehp = net.enemy_health_pct();
            const int espd = net.enemy_speed_pct();
            std::string diff_name = "Custom";
            if (edmg == 50 && ehp == 75 && espd == 85) diff_name = "Easy";
            else if (edmg == 100 && ehp == 100 && espd == 100) diff_name = "Normal";
            else if (edmg == 150 && ehp == 150 && espd == 125) diff_name = "Hard";
            else if (edmg == 200 && ehp == 250 && espd == 150) diff_name = "Nightmare";
            else if (edmg == 250 && ehp == 400 && espd == 150) diff_name = "Raid";
            items.push_back({MenuActionId::CycleDifficultyPreset, "Difficulty", diff_name});
            items.push_back({MenuActionId::CycleEnemyDamage, "Enemy Damage", std::to_string(edmg) + "%"});
            items.push_back({MenuActionId::CycleEnemyHealth, "Enemy Health", std::to_string(ehp) + "%"});
            items.push_back({MenuActionId::CycleEnemySpeed, "Enemy Speed", std::to_string(espd) + "%"});
            items.push_back({MenuActionId::ToggleLobbyLock, std::string("Lock the Room: ") + (net.lobby_locked() ? "ON" : "OFF"), ""});
            if (mode != GameMode::Coop && mode != GameMode::FreeRoam) {
                items.push_back({MenuActionId::ResetScores, "Reset Scores", ""});
            }
        }

        items.push_back({MenuActionId::OpenHelp, "Help", ""});
        items.push_back({MenuActionId::LeaveMultiplayer, leave_confirm_armed_ ? "CONFIRM: Leave the Game" : "Leave the Game", kLeaveKey});
        return items;
    }

    void execute_menu_action(const MenuAction& action,
                             CoopNetworkManager& net,
                             GameModeManager& gm,
                             EngineAdapter& adapter) {
        switch (action.id) {
            case MenuActionId::ChooseMode: {
                menu_open_ = false;
                leave_confirm_armed_ = false;
                mode_picker_open_ = true;
                mode_picker_selected_ = 0;
                const auto modes = gm.list_modes(net);
                const std::string now = gm.mode_label(net);
                for (std::size_t i = 0; i < modes.size(); ++i) {
                    if (modes[i].name == now) mode_picker_selected_ = static_cast<int>(i);
                }
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::CycleAutoStart: {
                const int now = gm.rules().auto_start_players;
                const int next = now == 0 ? 2 : now < 4 ? now + 1 : now < 8 ? now + 2 : now < 16 ? now + 4 : 0;
                gm.handle_chat_command(net, &adapter, "/autostart " + (next ? std::to_string(std::min(next, 16)) : std::string("off")));
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::CycleRoundBreak: {
                const int now = gm.rules().round_break_sec;
                const int next = now == 0 ? 15 : now < 60 ? now + 15 : now < 120 ? now + 30 : 0;
                gm.handle_chat_command(net, &adapter, "/roundbreak " + (next ? std::to_string(std::min(next, 120)) : std::string("off")));
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::CycleMatchWins: {
                const int now = gm.rules().match_wins;
                const int next = now == 0 ? 3 : (now < 5 ? 5 : (now < 10 ? 10 : 0));
                gm.handle_chat_command(net, &adapter, "/firstto " + (next ? std::to_string(next) : std::string("off")));
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::ModeSetting: {
                const auto id = static_cast<GameModeManager::SettingId>(action.arg);
                const auto& def = GameModeManager::mode_settings()[static_cast<std::size_t>(action.arg)];
                const float next = gm.setting(id) + def.step;
                char cmd[80];
                std::snprintf(cmd, sizeof(cmd), "/modeset %s %g", def.key,
                              static_cast<double>(next > def.max + 0.001f ? def.min : next));
                gm.handle_chat_command(net, &adapter, cmd);
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::ShowLastRound:
                gm.handle_chat_command(net, &adapter, "/lastround");
                menu_open_ = false;
                break;
            case MenuActionId::SwitchCharacter:
                net.cycle_local_character(adapter);
                break;
            case MenuActionId::BrowseCharacters: {
                menu_open_ = false;
                leave_confirm_armed_ = false;
                char_picker_open_ = true;
                char_picker_selected_ = 0;
                const auto& chars = CharacterRegistry::builtins();
                for (std::size_t i = 0; i < chars.size(); ++i) {
                    if (chars[i].id == net.local_character()) {
                        char_picker_selected_ = static_cast<int>(i);
                        break;
                    }
                }
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::EnterPortal:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.enter_world_portal(static_cast<std::uint8_t>(near_portal_), adapter);
                break;
            case MenuActionId::DropTownPortal:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.drop_world_portal("CAMA", adapter);
                break;
            case MenuActionId::DropCuPortal:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.drop_world_portal("CU", adapter);
                break;
            case MenuActionId::VisitCollectiveUnconscious:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.enter_collective_unconscious(adapter);
                break;
            case MenuActionId::OpenWarpPortal:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                portal_picker_open_ = true;
                portal_category_ = static_cast<int>(WorldCategory::MentalWorldsI);
                portal_selected_ = 0;
                portal_action_mode_ = 0; // Default to Diablo-style Drop Shared Portal Here!
                adapter.play_sound_cue("MenuPopup");
                break;
            case MenuActionId::CloseMyPortal:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.close_local_world_portal(&adapter);
                break;
            case MenuActionId::DropTeamCheckpoint:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.drop_team_checkpoint(adapter);
                break;
            case MenuActionId::WarpToTeamCheckpoint:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.warp_to_team_checkpoint(adapter);
                break;
            case MenuActionId::ReturnToHub:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                net.return_to_main_hub(adapter);
                break;
            case MenuActionId::SaveCoopProgress:
                net.save_coop_progress(&adapter, false);
                menu_open_ = false;
                break;
            case MenuActionId::OpenChat:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                chat_open_ = true;
                input_.clear();
                reset_tab_cycle();
                history_cursor_ = -1;
                adapter.play_sound_cue("MenuPopup");
                break;
            case MenuActionId::DropPing:
                net.send_ping(adapter);
                menu_open_ = false;
                break;
            case MenuActionId::QuickEmote:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                open_emote_wheel(adapter);
                break;
            case MenuActionId::WarpToTeammate:
                net.teleport_to_teammate(adapter);
                menu_open_ = false;
                break;
            case MenuActionId::ToggleSpectate:
                net.toggle_spectate(adapter, net.is_spectating() ? "off" : "");
                menu_open_ = false;
                break;
            case MenuActionId::NextSpectateTarget:
                net.toggle_spectate(adapter, "next");
                break;
            case MenuActionId::TogglePhotoMode:
                net.set_photo_mode(!net.photo_mode(), &adapter);
                menu_open_ = false;
                break;
            case MenuActionId::ToggleRadar:
                net.set_show_radar(!net.show_radar(), &adapter);
                break;
            case MenuActionId::ToggleCompactHud:
                net.set_compact_hud(!net.compact_hud(), &adapter);
                break;
            case MenuActionId::ShowLeaderboard:
                gm.handle_chat_command(net, &adapter, "/mvp");
                menu_open_ = false;
                break;
            case MenuActionId::ShowMerits:
                gm.handle_chat_command(net, &adapter, "/merits");
                menu_open_ = false;
                break;
            case MenuActionId::CycleMeritTitle:
                gm.handle_chat_command(net, &adapter, "/title next");
                break;
            case MenuActionId::StartReadyCheck: {
                auto rca = net.session().global_sync_table().get("readyCheckActive");
                const bool rc_on = rca && std::holds_alternative<bool>(*rca) && std::get<bool>(*rca);
                gm.handle_chat_command(net, &adapter, rc_on ? "/readycheck cancel" : "/readycheck");
                menu_open_ = false;
                break;
            }
            case MenuActionId::VoteYes:
                gm.handle_chat_command(net, &adapter, "/yes");
                menu_open_ = false;
                break;
            case MenuActionId::VoteNo:
                gm.handle_chat_command(net, &adapter, "/no");
                menu_open_ = false;
                break;
            case MenuActionId::AcceptDuel:
                gm.handle_chat_command(net, &adapter, "/accept");
                menu_open_ = false;
                break;
            case MenuActionId::DeclineDuel:
                gm.handle_chat_command(net, &adapter, "/decline");
                menu_open_ = false;
                break;
            case MenuActionId::Unstuck:
                net.unstuck_local_player(adapter);
                menu_open_ = false;
                break;
            case MenuActionId::ReadRules:
                open_rules(true, adapter);
                break;
            case MenuActionId::ShowRules:
                menu_open_ = false; // it's hidden while a menu is open
                net.show_rules_to_everyone();
                break;
            case MenuActionId::ToggleRulesPopup:
                net.set_rules_popup(!net.rules_popup(), &adapter);
                break;
            case MenuActionId::OpenHelp:
                menu_open_ = false;
                leave_confirm_armed_ = false;
                help_open_ = true;
                help_selected_ = 0;
                adapter.play_sound_cue("MenuPopup");
                break;
            case MenuActionId::ToggleReady:
                net.toggle_local_ready(adapter);
                break;
            case MenuActionId::OpenInvites:
                menu_page_ = kInvitePage;
                menu_selected_ = 0;
                menu_selected_action_.reset();
                adapter.play_sound_cue("MenuPopup");
                break;
            case MenuActionId::InviteDiscord:
                if (discord_ && discord_->invites_on() && discord_->link() == DiscordLink::Connected) {
                    discord_->open_invite_window();
                    adapter.show_hud_message("[multiplayer] Opening Discord's invite window...");
                    adapter.play_sound_cue("MenuPopup");
                } else {
                    adapter.play_sound_cue("AlertDefault"); // the line above the list says why
                }
                break;
            case MenuActionId::CopyInvite:
                copy_invite(net, adapter);
                break;
            case MenuActionId::ToggleInvitePassword:
                net.set_invites_include_password(!net.invites_include_password());
                adapter.play_sound_cue("MenuLetterToggle");
                break;
            case MenuActionId::CopyCode:
                copy_text(net.room_code(), "Room code copied: " + net.room_code(), net.room_code(), adapter);
                break;
            case MenuActionId::ShowInvite:
                gm.handle_chat_command(net, &adapter, "/invite");
                adapter.play_sound_cue("MenuPopup");
                menu_open_ = false;
                break;
            case MenuActionId::CycleMode:
                gm.cycle_mode(net, &adapter);
                break;
            case MenuActionId::RollRandomMode:
                gm.pick_random_party_mode(net, &adapter);
                break;
            case MenuActionId::TogglePartyPlaylist:
                gm.handle_chat_command(net, &adapter, "/playlist");
                break;
            case MenuActionId::CycleChaosMutator: {
                const int cur = gm.last_chaos_mutator();
                const int next = (cur >= GameModeManager::kChaosCount) ? 0 : (cur + 1);
                gm.apply_chaos_mutator(net, &adapter, next);
                break;
            }
            case MenuActionId::ToggleChaosVote:
                gm.set_chaos_vote(net, !gm.chaos_vote_enabled());
                adapter.play_sound_cue("MenuPopup");
                break;
            case MenuActionId::PickTeam: {
                const char* next[] = {"red", "blue", "auto"};
                gm.handle_chat_command(net, &adapter, std::string("/team ") + next[GameModeManager::picked_team(net, net.local_global_index())]);
                break;
            }
            case MenuActionId::PickChaos:
                gm.handle_chat_command(net, &adapter, "/pick " + std::to_string(action.arg));
                break;
            case MenuActionId::PlaylistShare: {
                const auto modes = gm.playlist_modes();
                if (static_cast<std::size_t>(action.arg) >= modes.size()) break;
                const std::string& id = modes[static_cast<std::size_t>(action.arg)];
                const int now = gm.playlist_share(id);
                gm.set_playlist_share(net, &adapter, id, now == 1 ? 2 : now == 2 ? 0 : 1);
                // It can't be the last two, so it goes back to normal instead of staying at twice
                if (now == 2 && gm.playlist_share(id) == 2) gm.set_playlist_share(net, &adapter, id, 1);
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::BossTimes:
                gm.handle_chat_command(net, &adapter, "/bossbest");
                menu_open_ = false;
                break;
            case MenuActionId::StartRound:
                gm.start_active_mode_round(net, &adapter);
                menu_open_ = false;
                break;
            case MenuActionId::NextBossStage:
                gm.advance_boss_rush_stage(net, &adapter, true);
                menu_open_ = false;
                break;
            case MenuActionId::StopRound:
                gm.stop_round(net, &adapter);
                menu_open_ = false;
                break;
            case MenuActionId::SummonAll:
                net.summon_all_to_local_level(adapter);
                menu_open_ = false;
                break;
            case MenuActionId::ToggleCutscenes: {
                const bool keep_cs = read_keep_cutscenes(net);
                gm.handle_chat_command(net, &adapter, keep_cs ? "/cutscenes off" : "/cutscenes on");
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::ToggleFreeRoam: {
                net.set_free_roam_override(!net.free_roam_override(), &adapter);
                break;
            }
            case MenuActionId::ToggleAllPowers: {
                net.set_unlock_all_powers(!net.unlock_all_powers(), &adapter);
                break;
            }
            case MenuActionId::ToggleAllItems: {
                net.set_unlock_all_items(!net.unlock_all_items(), &adapter);
                break;
            }
            case MenuActionId::TogglePlayerCollision: {
                net.set_player_collision(!net.player_collision(), &adapter);
                break;
            }
            case MenuActionId::ToggleFriendlyFire: {
                net.set_friendly_fire(!net.friendly_fire(), &adapter);
                break;
            }
            case MenuActionId::ToggleHostMigration: {
                net.set_host_migration(!net.host_migration(), &adapter);
                break;
            }
            case MenuActionId::ToggleCoopRevive: {
                net.set_coop_revive(!net.coop_revive(), &adapter);
                break;
            }
            case MenuActionId::ToggleSharedHealing: {
                net.set_shared_healing(!net.shared_healing(), &adapter);
                break;
            }
            case MenuActionId::CycleGravity: {
                static constexpr int kSteps[] = {50, 75, 100, 150};
                const int cur = net.gravity_pct();
                int nxt = kSteps[0];
                for (int st : kSteps) { if (st > cur) { nxt = st; break; } }
                net.set_physics_modifiers(nxt, net.player_speed_pct(), &adapter);
                break;
            }
            case MenuActionId::CyclePlayerSpeed: {
                static constexpr int kSteps[] = {75, 100, 125, 150, 200};
                const int cur = net.player_speed_pct();
                int nxt = kSteps[0];
                for (int st : kSteps) { if (st > cur) { nxt = st; break; } }
                net.set_physics_modifiers(net.gravity_pct(), nxt, &adapter);
                break;
            }
            case MenuActionId::CyclePlayerScale: {
                static constexpr int kSteps[] = {55, 75, 100, 135, 165};
                const int cur = net.player_scale_pct();
                int nxt = kSteps[0];
                for (int st : kSteps) { if (st > cur) { nxt = st; break; } }
                net.set_player_scale_pct(nxt, &adapter);
                break;
            }
            case MenuActionId::ToggleOneHitKo:
                net.set_one_hit_ko(!net.one_hit_ko(), &adapter);
                break;
            case MenuActionId::ToggleEnemiesAttack:
                net.set_enemies_attack(!net.enemies_attack(), &adapter);
                break;
            case MenuActionId::ToggleAttackPassiveAnimals:
                net.set_attack_passive_animals(!net.attack_passive_animals(), &adapter);
                break;
            case MenuActionId::TogglePeacefulAggressiveAnimals:
                net.set_peaceful_aggressive_animals(!net.peaceful_aggressive_animals(), &adapter);
                break;
            case MenuActionId::ToggleSharedOption: {
                const auto i = static_cast<std::size_t>(action.arg);
                net.set_shared_option(i, !net.shared_option(i), &adapter);
                break;
            }
            case MenuActionId::StartCountdown:
                net.start_countdown(3, &adapter);
                menu_open_ = false;
                break;
            case MenuActionId::CycleDifficultyPreset: {
                const int d = net.enemy_damage_pct();
                const int h = net.enemy_health_pct();
                const int s = net.enemy_speed_pct();
                if (d == 50 && h == 75 && s == 85) net.set_enemy_difficulty(100, 100, 100, &adapter);
                else if (d == 100 && h == 100 && s == 100) net.set_enemy_difficulty(150, 150, 125, &adapter);
                else if (d == 150 && h == 150 && s == 125) net.set_enemy_difficulty(200, 250, 150, &adapter);
                else if (d == 200 && h == 250 && s == 150) net.set_enemy_difficulty(250, 400, 150, &adapter);
                else net.set_enemy_difficulty(50, 75, 85, &adapter);
                break;
            }
            case MenuActionId::CycleEnemyDamage: {
                static constexpr int kSteps[] = {0, 50, 100, 150, 200, 300, 400};
                const int cur = net.enemy_damage_pct();
                int nxt = kSteps[0];
                for (int st : kSteps) { if (st > cur) { nxt = st; break; } }
                net.set_enemy_difficulty(nxt, net.enemy_health_pct(), net.enemy_speed_pct(), &adapter);
                break;
            }
            case MenuActionId::CycleEnemyHealth: {
                static constexpr int kSteps[] = {50, 100, 150, 200, 300, 500};
                const int cur = net.enemy_health_pct();
                int nxt = kSteps[0];
                for (int st : kSteps) { if (st > cur) { nxt = st; break; } }
                net.set_enemy_difficulty(net.enemy_damage_pct(), nxt, net.enemy_speed_pct(), &adapter);
                break;
            }
            case MenuActionId::CycleEnemySpeed: {
                static constexpr int kSteps[] = {75, 100, 125, 150, 200};
                const int cur = net.enemy_speed_pct();
                int nxt = kSteps[0];
                for (int st : kSteps) { if (st > cur) { nxt = st; break; } }
                net.set_enemy_difficulty(net.enemy_damage_pct(), net.enemy_health_pct(), nxt, &adapter);
                break;
            }
            case MenuActionId::ToggleHubPortal: {
                net.set_hub_warp_portal(!net.hub_warp_portal(), &adapter);
                break;
            }
            case MenuActionId::CycleHideTime: {
                static constexpr int kHideSteps[] = {10, 15, 20, 30, 45, 60};
                const int cur = static_cast<int>(gm.rules().hide_time_sec);
                int next_sec = kHideSteps[0];
                for (int step : kHideSteps) {
                    if (step > cur) {
                        next_sec = step;
                        break;
                    }
                }
                gm.handle_chat_command(net, &adapter, "/hidetime " + std::to_string(next_sec));
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::ToggleCaughtSeekers: {
                gm.handle_chat_command(net, &adapter,
                                       gm.rules().caught_join_seekers ? "/caughtjoin off" : "/caughtjoin on");
                adapter.play_sound_cue("MenuPopup");
                break;
            }
            case MenuActionId::ToggleLobbyLock: {
                net.set_lobby_locked(!net.lobby_locked(), &adapter);
                break;
            }
            case MenuActionId::ResetScores:
                gm.reset_scores(net);
                adapter.play_sound_cue("MenuPopup");
                menu_open_ = false;
                break;
            case MenuActionId::LeaveMultiplayer:
                if (leave_confirm_armed_) {
                    leave_confirm_armed_ = false;
                    menu_open_ = false;
                    gm.reset_session();
                    net.leave_multiplayer(adapter);
                } else {
                    leave_confirm_armed_ = true;
                    adapter.play_sound_cue("MenuPopup");
                }
                break;
        }
    }

    // `shown` goes on screen, and so into the log, when copying didn't work
    void copy_text(const std::string& text, const std::string& done, const std::string& shown, EngineAdapter& adapter) {
        const bool ok = !text.empty() && write_clipboard_(text);
        adapter.show_hud_message("[multiplayer] " + (ok ? done : "Couldn't use the clipboard. Send this instead: " + shown));
        adapter.play_sound_cue(ok ? "MenuSelect" : "AlertDefault");
    }

    void submit_chat_input(CoopNetworkManager& net,
                           GameModeManager& gm,
                           EngineAdapter& adapter,
                           LuaModHost* mods) {
        const std::string text = trim_spaces(input_);
        if (text.empty()) {
            return;
        }
        if (history_.empty() || history_.back() != text) {
            history_.push_back(text);
            if (history_.size() > kMaxHistory) {
                history_.erase(history_.begin());
            }
        }
        if (text[0] == '/') {
            const std::string low_cmd = to_lower_copy(text);
            if (low_cmd == "/rules") {
                open_rules(false, adapter);
            } else if (low_cmd == "/mods") {
                if (!mods || mods->loaded_mods().empty()) {
                    const std::string dir_note = (mods && !mods->mods_directory().empty())
                                                     ? (" (folder: " + mods->mods_directory().string() + ")")
                                                     : "";
                    adapter.show_hud_message("[multiplayer] No Lua 5.4 mods loaded" + dir_note);
                } else {
                    std::string list = "[multiplayer] Lua Mods:";
                    for (const auto& m : mods->loaded_mods()) {
                        list += " " + m.name + (m.loaded ? "" : "[ERR]");
                    }
                    adapter.show_hud_message(list);
                    if (!mods->registered_commands().empty()) {
                        std::string clist = "[multiplayer] Mod Commands:";
                        for (const auto& c : mods->registered_commands()) {
                            clist += " /" + c.command;
                        }
                        adapter.show_hud_message(clist);
                    }
                }
                adapter.play_sound_cue("MenuPopup");
            } else if (low_cmd == "/reloadmods") {
                if (mods) {
                    const std::size_t n = mods->reload_mods(&net, &adapter);
                    adapter.show_hud_message("[multiplayer] Reloaded " + std::to_string(n) + " Lua 5.4 mod(s).");
                    adapter.play_sound_cue("MenuPopup");
                } else {
                    adapter.show_hud_message("[multiplayer] Lua mod host unavailable.");
                    adapter.play_sound_cue("Negative_no_beep");
                }
            } else if (gm.handle_chat_command(net, &adapter, text) ||
                       (mods && mods->dispatch_chat_command(net, adapter, text))) {
                adapter.play_sound_cue("MenuPopup");
            } else {
                adapter.show_hud_message("[multiplayer] Unknown command. Type /help or /mods for commands.");
                adapter.play_sound_cue("Negative_no_beep");
            }
        } else {
            net.send_chat(text);
            adapter.play_sound_cue("MenuLetterToggle");
        }
    }

    static std::vector<std::string> gather_completions(const std::string& raw_input,
                                                       const LuaModHost* mods = nullptr,
                                                       const CoopNetworkManager* net = nullptr) {
        std::vector<std::string> matches;
        if (raw_input.empty() || raw_input[0] != '/') {
            return matches;
        }
        const std::string low = to_lower_copy(raw_input);

        if (net) {
            static const std::array<const char*, 7> kPlayerCmds = {
                "/tp ", "/bring ", "/kick ", "/ban ", "/w ", "/spectate ", "/duel "
            };
            for (const char* pcmd : kPlayerCmds) {
                const std::string cs(pcmd);
                if (low.rfind(cs, 0) == 0) {
                    const std::string prefix = low.substr(cs.size());
                    if (prefix.find(' ') == std::string::npos) {
                        if (cs == "/spectate ") {
                            for (const char* opt : {"next", "off"}) {
                                const std::string os(opt);
                                if (os.rfind(prefix, 0) == 0) {
                                    matches.push_back(cs + os);
                                }
                            }
                        }
                        const auto& players = net->session().network_players();
                        for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
                            if (!players[i].connected || i == net->local_global_index()) continue;
                            if (to_lower_copy(players[i].display_name).rfind(prefix, 0) == 0) {
                                std::string cand = cs + players[i].display_name;
                                if (cs == "/w ") cand += " ";
                                matches.push_back(cand);
                            }
                        }
                        return matches;
                    }
                }
            }
        }

        if (low.rfind("/char ", 0) == 0) {
            const std::string prefix = low.substr(6);
            if (std::string("random").rfind(prefix, 0) == 0) {
                matches.push_back("/char random");
            }
            for (const auto& c : CharacterRegistry::builtins()) {
                if (c.short_name.rfind(prefix, 0) == 0) {
                    matches.push_back("/char " + c.short_name);
                }
            }
            return matches;
        }

        if (low.rfind("/mode ", 0) == 0 || low.rfind("/vote ", 0) == 0) {
            const bool is_vote = (low.rfind("/vote ", 0) == 0);
            const std::string base = is_vote ? "/vote " : "/mode ";
            const std::string prefix = low.substr(base.size());
            const auto offer = [&](const std::string& id) {
                const std::string typed = id.rfind("mod_", 0) == 0 ? id.substr(4) : id;
                if (typed.rfind(prefix, 0) == 0) matches.push_back(base + typed);
            };
            for (const auto& m : GameModeManager::builtin_modes()) offer(m.id);
            if (net) {
                const auto list = net->session().global_sync_table().get("customModes");
                if (list && std::holds_alternative<std::string>(*list)) {
                    std::istringstream mods_list(std::get<std::string>(*list));
                    for (std::string item; std::getline(mods_list, item, ';');) offer(item.substr(0, item.find(':')));
                }
            }
            if (is_vote) {
                for (const auto& w : WorldRegistry::builtins()) {
                    if (w.short_alias.rfind(prefix, 0) == 0) {
                        matches.push_back(base + w.short_alias);
                    }
                }
            }
            return matches;
        }

        if (low.rfind("/warp ", 0) == 0 || low.rfind("/goto ", 0) == 0 ||
            low.rfind("/dropportal ", 0) == 0 || low.rfind("/seekermap ", 0) == 0) {
            std::string base = "/warp ";
            if (low.rfind("/goto ", 0) == 0) base = "/goto ";
            else if (low.rfind("/dropportal ", 0) == 0) base = "/dropportal ";
            else if (low.rfind("/seekermap ", 0) == 0) base = "/seekermap ";
            const std::string prefix = low.substr(base.size());
            for (const auto& w : WorldRegistry::builtins()) {
                if (w.short_alias.rfind(prefix, 0) == 0) {
                    matches.push_back(base + w.short_alias);
                } else if (to_lower_copy(w.code).rfind(prefix, 0) == 0) {
                    matches.push_back(base + w.code);
                }
            }
            return matches;
        }

        if (low.rfind("/cutscenes ", 0) == 0) {
            const std::string prefix = low.substr(11);
            for (const char* opt : {"on", "off"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/cutscenes " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/allpowers ", 0) == 0) {
            const std::string prefix = low.substr(11);
            for (const char* opt : {"on", "off"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/allpowers " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/lock ", 0) == 0) {
            const std::string prefix = low.substr(6);
            for (const char* opt : {"on", "off"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/lock " + os);
                }
            }
            return matches;
        }

        for (const auto& o : shared_options()) {
            const std::string base = std::string(o.command) + " ";
            if (low.rfind(base, 0) != 0) continue;
            for (const std::string opt : {"on", "off"}) {
                if (opt.rfind(low.substr(base.size()), 0) == 0) matches.push_back(base + opt);
            }
            return matches;
        }

        if (low.rfind("/portal ", 0) == 0 || low.rfind("/freeroam ", 0) == 0 ||
            low.rfind("/caughtjoin ", 0) == 0 || low.rfind("/allitems ", 0) == 0 ||
            low.rfind("/collision ", 0) == 0 || low.rfind("/friendlyfire ", 0) == 0 ||
            low.rfind("/ff ", 0) == 0 || low.rfind("/revive ", 0) == 0 ||
            low.rfind("/sharedheal ", 0) == 0 || low.rfind("/photo ", 0) == 0 ||
            low.rfind("/radar ", 0) == 0 || low.rfind("/compacthud ", 0) == 0 ||
            low.rfind("/onehit ", 0) == 0 || low.rfind("/peaceful ", 0) == 0 ||
            low.rfind("/enemiesattack ", 0) == 0 || low.rfind("/passiveanimals ", 0) == 0 ||
            low.rfind("/peacefulanimals ", 0) == 0) {
            std::string base = "/portal ";
            if (low.rfind("/freeroam ", 0) == 0) base = "/freeroam ";
            else if (low.rfind("/caughtjoin ", 0) == 0) base = "/caughtjoin ";
            else if (low.rfind("/allitems ", 0) == 0) base = "/allitems ";
            else if (low.rfind("/collision ", 0) == 0) base = "/collision ";
            else if (low.rfind("/friendlyfire ", 0) == 0) base = "/friendlyfire ";
            else if (low.rfind("/ff ", 0) == 0) base = "/ff ";
            else if (low.rfind("/revive ", 0) == 0) base = "/revive ";
            else if (low.rfind("/sharedheal ", 0) == 0) base = "/sharedheal ";
            else if (low.rfind("/photo ", 0) == 0) base = "/photo ";
            else if (low.rfind("/radar ", 0) == 0) base = "/radar ";
            else if (low.rfind("/compacthud ", 0) == 0) base = "/compacthud ";
            else if (low.rfind("/onehit ", 0) == 0) base = "/onehit ";
            else if (low.rfind("/peaceful ", 0) == 0) base = "/peaceful ";
            else if (low.rfind("/enemiesattack ", 0) == 0) base = "/enemiesattack ";
            else if (low.rfind("/passiveanimals ", 0) == 0) base = "/passiveanimals ";
            else if (low.rfind("/peacefulanimals ", 0) == 0) base = "/peacefulanimals ";
            const std::string prefix = low.substr(base.size());
            for (const char* opt : {"on", "off"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back(base + os);
                }
            }
            return matches;
        }

        if (low.rfind("/emote ", 0) == 0) {
            const std::string prefix = low.substr(7);
            for (const char* opt : {"wave", "cheer", "dance", "laugh", "taunt", "help", "follow", "boss", "gg"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/emote " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/difficulty ", 0) == 0) {
            const std::string prefix = low.substr(12);
            for (const char* opt : {"easy", "normal", "hard", "nightmare", "raid"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/difficulty " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/gravity ", 0) == 0) {
            const std::string prefix = low.substr(9);
            for (const char* opt : {"moon", "low", "normal", "heavy"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/gravity " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/speed ", 0) == 0) {
            const std::string prefix = low.substr(7);
            for (const char* opt : {"slow", "normal", "fast", "turbo", "hyper"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/speed " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/scale ", 0) == 0) {
            const std::string prefix = low.substr(7);
            for (const char* opt : {"tiny", "small", "normal", "big", "giant"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/scale " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/chaos ", 0) == 0) {
            const std::string prefix = low.substr(7);
            for (const char* opt : {"roll", "off", "1", "2", "3", "4", "5"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/chaos " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/modeset ", 0) == 0 || low.rfind("/firstto ", 0) == 0) {
            const bool setting = low.rfind("/modeset ", 0) == 0;
            const std::string base = setting ? "/modeset " : "/firstto ";
            const auto offer = [&](const std::string& opt) {
                if (opt.rfind(low.substr(base.size()), 0) == 0) matches.push_back(base + opt);
            };
            if (setting) {
                for (const auto& def : GameModeManager::mode_settings()) offer(std::string(def.key) + " ");
                offer("reset");
            } else {
                for (const char* opt : {"3", "5", "10", "off"}) offer(opt);
            }
            return matches;
        }

        if (low.rfind("/playlist ", 0) == 0) {
            const std::string prefix = low.substr(10);
            for (const char* opt : {"on", "chaos", "off", "skip ", "twice "}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) {
                    matches.push_back("/playlist " + os);
                }
            }
            return matches;
        }

        if (low.rfind("/title ", 0) == 0) {
            const std::string prefix = low.substr(7);
            for (const char* opt : {"next", "clear"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) matches.push_back("/title " + os);
            }
            for (const auto& m : GameModeManager::merit_catalog()) {
                const std::string os(m.slug);
                if (os.rfind(prefix, 0) == 0) matches.push_back("/title " + os);
            }
            return matches;
        }

        if (low.rfind("/readycheck ", 0) == 0) {
            const std::string prefix = low.substr(12);
            for (const char* opt : {"cancel", "15", "20", "30"}) {
                const std::string os(opt);
                if (os.rfind(prefix, 0) == 0) matches.push_back("/readycheck " + os);
            }
            return matches;
        }

        static constexpr const char* kCommands[] = {
            "/char ", "/goto ", "/hub", "/cu", "/cuportal", "/save", "/freeroam ", "/portal ", "/worlds", "/warp ", "/tp ", "/bring ", "/spectate", "/photo", "/radar ", "/compacthud ", "/unstuck",
            "/vote ", "/yes", "/no", "/duel ", "/accept", "/decline", "/checkpoint", "/cp", "/returncp", "/clearcp",
            "/w ", "/team ", "/ready", "/readycheck", "/merits", "/title ", "/players", "/emote ", "/helpme", "/followme", "/gg",
            "/mode ", "/modeset ", "/firstto ", "/autostart ", "/roundbreak ", "/lastround", "/randommode", "/playlist ", "/nextmode", "/chaos ", "/pick ", "/bossbest", "/stopround", "/hidestart",
            "/huntstart", "/kothstart", "/racestart", "/bossstart", "/nextboss", "/crownstart", "/lavastart", "/freezestart", "/potatostart", "/brainstart", "/scavengerstart", "/brstart", "/battleroyale", "/br", "/hangout", "/loadout",
            "/hidetime ", "/roundtime ", "/seekers ", "/caughtjoin ", "/seekermap ", "/markspot",
            "/townportal", "/dropportal ", "/closeportal", "/stats", "/mvp",
            "/scores", "/resetscores", "/cutscenes ", "/allpowers ", "/allitems ",
            "/collision ", "/friendlyfire ", "/ff ", "/revive ", "/sharedheal ", "/onehit ", "/peaceful ", "/enemiesattack ", "/passiveanimals ", "/peacefulanimals ", "/regen ", "/lives ", "/ammo ", "/fixbugs ",
            "/gravity ", "/moon", "/speed ", "/turbo", "/scale ", "/tiny", "/giant", "/countdown",
            "/difficulty ", "/enemydmg ", "/enemyhp ", "/enemyspeed ",
            "/lock ", "/kick ", "/ban ", "/unban",
            "/rules", "/rules show", "/rules popup ", "/invite", "/leave", "/mods", "/reloadmods", "/help"
        };
        for (const char* cmd : kCommands) {
            const std::string cs(cmd);
            if (cs.rfind(low, 0) == 0) {
                matches.push_back(cs);
            }
        }
        if (mods) {
            for (const auto& mc : mods->registered_commands()) {
                const std::string cs = "/" + mc.command;
                if (cs.rfind(low, 0) == 0 &&
                    std::find(matches.begin(), matches.end(), cs) == matches.end()) {
                    matches.push_back(cs);
                }
            }
        }
        return matches;
    }

    bool try_autocomplete(const LuaModHost* mods, const CoopNetworkManager* net = nullptr) {
        if (input_.empty() || input_[0] != '/') {
            return false;
        }
        if (tab_active_ && !tab_candidates_.empty()) {
            tab_index_ = (tab_index_ + 1) % tab_candidates_.size();
            input_ = tab_candidates_[tab_index_];
            return true;
        }
        auto matches = gather_completions(input_, mods, net);
        if (matches.empty()) {
            return false;
        }
        if (matches.size() == 1) {
            input_ = matches[0];
            reset_tab_cycle();
            return true;
        }
        tab_candidates_ = std::move(matches);
        tab_active_ = true;
        tab_index_ = 0;
        if (tab_candidates_[0] == input_ && tab_candidates_.size() > 1) {
            tab_index_ = 1;
        }
        input_ = tab_candidates_[tab_index_];
        return true;
    }

    void handle_chat_typing(const OverlayKeySnapshot& keys,
                            float dt_seconds,
                            bool tab_pressed,
                            bool up_pressed,
                            bool down_pressed,
                            EngineAdapter& adapter,
                            const LuaModHost* mods,
                            const CoopNetworkManager* net = nullptr) {
        if (tab_pressed) {
            if (try_autocomplete(mods, net)) {
                history_cursor_ = -1;
                adapter.play_sound_cue("MenuLetterToggle");
            }
            return;
        }

        if (up_pressed && !history_.empty()) {
            if (history_cursor_ < 0) {
                history_cursor_ = static_cast<int>(history_.size()) - 1;
            } else if (history_cursor_ > 0) {
                --history_cursor_;
            }
            input_ = history_[static_cast<std::size_t>(history_cursor_)];
            reset_tab_cycle();
            return;
        }
        if (down_pressed && history_cursor_ >= 0) {
            if (history_cursor_ + 1 < static_cast<int>(history_.size())) {
                ++history_cursor_;
                input_ = history_[static_cast<std::size_t>(history_cursor_)];
            } else {
                history_cursor_ = -1;
                input_.clear();
            }
            reset_tab_cycle();
            return;
        }

        // Ignore text insertion while Alt/Option hotkey modifier is held (prevents macOS Opt+3 stray '3')
        if (keys.alt) {
            return;
        }

        // Backspace with initial press + smooth key-repeat when held
        if (keys.backspace) {
            if (!prev_.backspace) {
                if (!input_.empty()) {
                    input_.pop_back();
                    reset_tab_cycle();
                }
                backspace_hold_sec_ = 0.0f;
                backspace_repeat_accum_ = 0.0f;
            } else {
                backspace_hold_sec_ += std::max(0.0f, dt_seconds);
                if (backspace_hold_sec_ >= 0.38f) {
                    backspace_repeat_accum_ += std::max(0.0f, dt_seconds);
                    while (backspace_repeat_accum_ >= 0.05f) {
                        backspace_repeat_accum_ -= 0.05f;
                        if (!input_.empty()) {
                            input_.pop_back();
                            reset_tab_cycle();
                        }
                    }
                }
            }
        } else {
            backspace_hold_sec_ = 0.0f;
            backspace_repeat_accum_ = 0.0f;
        }

        auto append_char = [&](char c) {
            if (input_.size() < kMaxInputLen) {
                input_.push_back(c);
                history_cursor_ = -1;
                reset_tab_cycle();
            }
        };

        for (char c : typed_characters(keys, prev_)) append_char(c);
    }

    ChatOverlayState build_chat_state(const CoopNetworkManager& net, const LuaModHost* mods) const {
        ChatOverlayState st{};
        if (password_prompt_open_) {
            st.open = true;
            st.mask_input = true;
            st.prompt_title = "SERVER PASSWORD REQUIRED";
            st.input_text = input_;
            const std::string reason = net.password_prompt_reason().empty()
                                           ? "This server is password protected."
                                           : net.password_prompt_reason();
            st.recent_lines.push_back(reason);
            st.hint_line = "TYPE PASSWORD | ENTER RECONNECT | ESC CANCEL";
            show_keyboard(st);
            return st;
        }
        st.open = chat_open_;
        if (!chat_open_) {
            return st;
        }
        st.input_text = input_;
        if (!input_.empty() && input_[0] == '/') {
            if (tab_active_ && !tab_candidates_.empty()) {
                st.hint_line = "TAB CYCLE (" + std::to_string(tab_index_ + 1) + "/" +
                               std::to_string(tab_candidates_.size()) + ") | ENTER RUN | ESC CLOSE";
                const std::size_t total_c = tab_candidates_.size();
                const std::size_t chip_max = std::min<std::size_t>(5, total_c);
                std::size_t win_s = 0;
                if (total_c > chip_max && tab_index_ >= 2) {
                    win_s = std::min(tab_index_ - 2, total_c - chip_max);
                }
                for (std::size_t ci = win_s; ci < win_s + chip_max; ++ci) {
                    st.autocomplete_matches.push_back(tab_candidates_[ci]);
                    if (ci == tab_index_) {
                        st.autocomplete_index = static_cast<int>(ci - win_s);
                    }
                }
            } else {
                const auto matches = gather_completions(input_, mods, &net);
                if (!matches.empty()) {
                    st.hint_line = "TAB -> " + matches[0];
                    if (matches.size() > 1) {
                        st.hint_line += " (+" + std::to_string(matches.size() - 1) + " MORE)";
                    }
                    st.hint_line += " | ENTER RUN | ESC CLOSE";
                    if (matches[0].size() > input_.size()) {
                        bool pfx_ok = true;
                        for (std::size_t k = 0; k < input_.size(); ++k) {
                            if (std::tolower(static_cast<unsigned char>(matches[0][k])) !=
                                std::tolower(static_cast<unsigned char>(input_[k]))) {
                                pfx_ok = false;
                                break;
                            }
                        }
                        if (pfx_ok) {
                            st.ghost_suffix = matches[0].substr(input_.size());
                        }
                    }
                    const std::size_t chip_max = std::min<std::size_t>(5, matches.size());
                    for (std::size_t ci = 0; ci < chip_max; ++ci) {
                        st.autocomplete_matches.push_back(matches[ci]);
                    }
                    st.autocomplete_index = 0;
                } else {
                    st.hint_line = "ENTER RUN COMMAND | /help FOR LIST | ESC CLOSE";
                }
            }
        } else {
#ifdef __APPLE__
            st.hint_line = "ENTER SEND | TYPE / FOR COMMANDS | UP/DN HISTORY | ESC OR OPT+3 CLOSE";
#else
            st.hint_line = "ENTER SEND | TYPE / FOR COMMANDS | UP/DN HISTORY | ESC OR F3 CLOSE";
#endif
        }
        const auto& log = net.chat_log();
        const std::size_t start = log.size() > kMaxRecentChat ? (log.size() - kMaxRecentChat) : 0;
        for (std::size_t i = start; i < log.size(); ++i) {
            st.recent_lines.push_back(log[i].sender_name + ": " + log[i].text);
        }
        show_keyboard(st);
        return st;
    }

    void show_keyboard(ChatOverlayState& st) const {
        if (!hints_.pad()) return;
        if (st.recent_lines.size() > 1) st.recent_lines.erase(st.recent_lines.begin(), st.recent_lines.end() - 1);
        for (auto& line : keyboard_.lines()) st.recent_lines.push_back(std::move(line));
        st.hint_line = ScreenKeyboard::kHint;
    }

    QuickMenuOverlayState build_menu_state(const CoopNetworkManager& net,
                                           const GameModeManager& gm) const {
        QuickMenuOverlayState st{};
        if (char_picker_open_) {
            st.open = true;
            st.show_row_numbers = false;
            const auto& chars = CharacterRegistry::builtins();
            const auto& cur = CharacterRegistry::find_by_id(net.local_character());
            st.title = "CHOOSE A CHARACTER";
            const int shown = std::clamp(char_picker_selected_, 0, std::max(0, static_cast<int>(chars.size()) - 1)) + 1;
            st.subtitle = "Playing " + cur.display_name + "  |  " + std::to_string(shown) + " of " + std::to_string(chars.size());
            st.footer_hint = "UP/DOWN SELECT | LEFT/RIGHT PAGE | TAB RANDOM | ENTER PICK | ESC CLOSE";
            st.selected_index = chars.empty()
                                    ? 0
                                    : std::clamp(char_picker_selected_, 0, static_cast<int>(chars.size()) - 1);
            st.items.reserve(chars.size());
            st.shortcuts.reserve(chars.size());
            for (const auto& c : chars) {
                st.items.push_back(c.display_name + (c.id == net.local_character() ? "  (ACTIVE)" : ""));
                st.shortcuts.push_back(c.short_name);
            }
            return st;
        }
        if (emote_wheel_open_) {
            st.open = false;
            st.emote_wheel.open = true;
            st.emote_wheel.selected_index = std::clamp(emote_wheel_selected_, 0, CoopNetworkManager::kEmoteWheelCount - 1);
            const auto& cdef = CharacterRegistry::find_by_id(net.local_character());
            st.emote_wheel.character_name = cdef.display_name;
            st.emote_wheel.footer_hint = "MOUSE/ARROWS PICK | CLICK/ENTER PERFORM | ESC/B CLOSE";
            st.emote_wheel.labels.reserve(CoopNetworkManager::kEmoteWheelCount);
            st.emote_wheel.subtitles.reserve(CoopNetworkManager::kEmoteWheelCount);
            for (int i = 0; i < CoopNetworkManager::kEmoteWheelCount; ++i) {
                const auto& slot = CoopNetworkManager::emote_wheel_slot(i);
                st.emote_wheel.labels.push_back(slot.label);
                std::string sub = (i == 3 && (cdef.id == CharacterId::BobbyZilch || cdef.uses_raz_rig))
                                      ? std::string("Eh, eh-eh! Eh, eh, eheh!")
                                      : std::string(slot.chat_msg);
                if (slot.coop_rally) sub += "  [+2 HP Rally]";
                if (slot.drop_ping) sub += "  [Ping Beacon]";
                st.emote_wheel.subtitles.push_back(sub);
            }
            return st;
        }
        if (portal_picker_open_) {
            st.open = true;
            const auto cat = static_cast<WorldCategory>(portal_category_);
            const auto worlds = WorldRegistry::list_by_category(cat);
            const bool is_host = (net.role() == NetworkRole::Host);
            const std::string scope_tag =
                (portal_action_mode_ == 0)
                    ? "DROP SHARED PORTAL"
                    : ((is_host && portal_action_mode_ == 2) ? "PARTY WARP" : "SOLO JUMP");
            st.title = "PSYCHIC PORTAL (" + scope_tag + ")";
            st.subtitle = "< " + std::to_string(portal_category_ + 1) + "/5: " +
                          WorldRegistry::category_label(cat) + " >";
            st.show_row_numbers = false;
            st.footer_hint = is_host
                                 ? "LEFT/RIGHT CATEGORY | UP/DOWN PICK | TAB DROP/SOLO/PARTY | ENTER GO | ESC CLOSE"
                                 : "LEFT/RIGHT CATEGORY | UP/DOWN PICK | TAB DROP PORTAL/SOLO | ENTER GO | ESC CLOSE";
            st.selected_index = worlds.empty()
                                    ? 0
                                    : std::clamp(portal_selected_, 0, static_cast<int>(worlds.size()) - 1);
            st.items.reserve(worlds.size());
            st.shortcuts.reserve(worlds.size());
            for (const auto* w : worlds) {
                st.items.push_back(w->display_name);
                st.shortcuts.push_back(w->code);
            }
            return st;
        }
        if (mode_picker_open_) {
            const auto modes = gm.list_modes(net);
            const int pick = std::clamp(mode_picker_selected_, 0, static_cast<int>(modes.size()) - 1);
            const std::string now = gm.mode_label(net);
            st.open = true;
            st.show_row_numbers = false;
            st.title = net.role() == NetworkRole::Host ? "CHOOSE A GAMEMODE" : "VOTE FOR A GAMEMODE";
            st.subtitle = modes[static_cast<std::size_t>(pick)].blurb;
            st.footer_hint = "UP/DOWN PICK | ENTER CHOOSE | ESC BACK";
            st.selected_index = pick;
            for (const auto& m : modes) {
                st.items.push_back(m.name + (m.name == now ? "  (ACTIVE)" : ""));
                st.shortcuts.push_back(m.id.rfind("mod_", 0) == 0 ? "MOD" : "");
            }
            return st;
        }
        if (help_open_) {
            const auto& pages = help_pages();
            const auto& page = pages[static_cast<std::size_t>(help_page_)];
            const std::string& about = page.lines[static_cast<std::size_t>(help_selected_)].about;
            st.open = true;
            st.show_row_numbers = false;
            st.steady = true;
            st.title = "HELP";
            st.subtitle = about.empty() ? page.title : about;
            st.footer_hint = "LEFT/RIGHT TAB | UP/DOWN SCROLL | ESC BACK";
            for (const auto& p : pages) st.tabs.push_back(p.tab);
            st.tab_index = help_page_;
            st.selected_index = help_selected_;
            for (const auto& line : page.lines) {
                st.items.push_back(line.text);
                st.shortcuts.push_back(line.badge);
            }
            return st;
        }
        if (rules_open_) {
            const auto tabs = game_rules(net, gm);
            const RuleTab& tab = tabs[static_cast<std::size_t>(rules_tab_)];
            const int pick = std::clamp(rules_selected_, 0, static_cast<int>(tab.rows.size()) - 1);
            const std::string& about = tab.rows[static_cast<std::size_t>(pick)].about;
            st.open = true;
            st.show_row_numbers = false;
            st.steady = true;
            st.title = "RULES  |  " + gm.mode_label(net);
            st.subtitle = about.empty() ? tab.about : about;
            st.footer_hint = rules_from_menu_ ? "LEFT/RIGHT TAB | UP/DOWN SCROLL | ESC BACK" : "LEFT/RIGHT TAB | UP/DOWN SCROLL | ESC CLOSE";
            for (const auto& t : tabs) st.tabs.push_back(t.tab);
            st.tab_index = rules_tab_;
            st.selected_index = pick;
            for (const auto& r : tab.rows) {
                st.items.push_back(r.text);
                st.shortcuts.push_back(r.badge);
                st.section_breaks.push_back(r.group);
            }
            return st;
        }
        st.open = menu_open_;
        if (!menu_open_) {
            return st;
        }
        int player_count = 0;
        for (const auto& p : net.session().network_players()) {
            if (p.connected) ++player_count;
        }
        const bool host = net.role() == NetworkRole::Host;
        st.title = std::string(host ? "HOSTING" : "MULTIPLAYER") + "  |  " + gm.mode_label(net) + "  |  " +
                   std::to_string(player_count) + "/16 PLAYERS";
        for (int i = 0; i < menu_page_count(net); ++i) st.tabs.push_back(menu_page_name(i));
        st.tab_index = menu_page_;
        st.steady = true;
        st.show_row_numbers = false;
        st.footer_hint = "LEFT/RIGHT TAB | UP/DOWN SELECT | ENTER PICK | ESC CLOSE";
        const auto actions = build_page_actions(net, gm);
        st.selected_index = actions.empty()
                                ? 0
                                : std::clamp(menu_selected_, 0, static_cast<int>(actions.size()) - 1);
        if (!actions.empty()) st.subtitle = menu_help(actions[static_cast<std::size_t>(st.selected_index)], net);
        st.items.reserve(actions.size());
        st.shortcuts.reserve(actions.size());
        st.section_breaks.reserve(actions.size());
        int last_place = -1;
        bool groups = false; // a page with one group doesn't need its title
        for (const auto& a : actions) groups = groups || menu_place(a.id) != menu_place(actions.front().id);
        for (const auto& a : actions) {
            st.items.push_back(a.label);
            st.shortcuts.push_back(a.shortcut);
            const int place = menu_place(a.id);
            const std::string title = menu_section_title(place);
            const bool starts = groups && place != last_place;
            st.section_breaks.push_back(!starts ? "" : (title.empty() && last_place != -1 ? "-" : title));
            last_place = place;
        }
        return st;
    }

    DiscordPresence* discord_ = nullptr;
    std::function<bool(const std::string&)> write_clipboard_ = copy_to_clipboard;
    bool chat_open_ = false;
    bool password_prompt_open_ = false;
    bool menu_open_ = false;
    bool portal_picker_open_ = false;
    bool char_picker_open_ = false;
    bool help_open_ = false;
    int help_page_ = 0;
    int help_selected_ = 0;
    bool rules_open_ = false;
    bool rules_from_menu_ = false;
    int rules_tab_ = 0;
    int rules_selected_ = 0;
    RulesPopup popup_;
    ScreenKeyboard keyboard_;
    int char_picker_selected_ = 0;
    bool emote_wheel_open_ = false;
    int emote_wheel_selected_ = 0;
    std::string emote_wheel_level_;
    WheelPointer emote_pointer_;
    static constexpr float kEmoteReleaseSec = 0.75f;
    float emote_release_sec_ = 0.0f;
    int portal_category_ = 2; // Default to Mental Worlds I
    int portal_selected_ = 0;
    int portal_action_mode_ = 0; // 0 = Drop Shared Portal, 1 = Solo Jump, 2 = Host Party Warp
    int menu_selected_ = 0;
    int menu_page_ = 0;
    int near_portal_ = -1;   // whose portal the player stood at when the menu opened
    std::optional<MenuAction> menu_selected_action_;
    bool mode_picker_open_ = false;
    int mode_picker_selected_ = 0;
    float up_held_sec_ = 0.0f;
    float down_held_sec_ = 0.0f;
    bool leave_confirm_armed_ = false;
    std::string input_;
    bool tab_active_ = false;
    std::vector<std::string> tab_candidates_;
    std::size_t tab_index_ = 0;
    std::vector<std::string> history_;
    int history_cursor_ = -1;
    std::uint32_t nav_wait_ = 0; // directions still held from before a panel opened
    bool up_was_ = false;
    bool down_was_ = false;
    bool left_was_ = false;
    bool right_was_ = false;
    bool panel_focused_ = false; // whether the last tick had keys from the game window
    HintDevice hints_;
    OverlayKeySnapshot prev_{};
    float backspace_hold_sec_ = 0.0f;
    float backspace_repeat_accum_ = 0.0f;
};

} // namespace psycoop
