// Runs the brain menu's game script in Lua 5.4 against a stand-in for the game's own menu level, and
// hosts and joins for real on this computer.
#include "ui/clipboard.h"
#include <fstream>
#include <string>
#include "adapter/lua_bridge_script.h"
#include "net/relay_server.h"
#include "core/session_start.h"
#include "ui/brain_menu.h"

extern "C" {
#include "lauxlib.h"
#include "lualib.h"
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>

#define PSY_CHECK(cond)                                                                          \
    do {                                                                                         \
        if (!(cond)) {                                                                           \
            std::cerr << "CHECK FAILED (" << __FILE__ << ":" << __LINE__ << "): " #cond "\n";     \
            std::abort();                                                                        \
        }                                                                                        \
    } while (false)

using namespace psycoop;

namespace {

// The parts of the brain level's script that the menu touches, from docs/in-game-menu.md
constexpr const char* kLevel = R"lua(
    PHYSICS_COLLIDEE = 1
    paused, picked, triggers, raz = 0, 0, {}, "Stand"
    function SpawnScript(class, name, code) return {name = name, code = code} end
    function SetPhysicsFlag() end
    function RegisterTriggerVolume(ls, name) triggers[name] = 1 end
    function PauseMenuControlHandler(n) paused = n end
    function MainMenuProcessSelection(n) picked = n end
    turned = {8, 90, -5} -- Raz leans with the curve of the brain
    function GetOrientation(e) return turned[1], turned[2], turned[3] end
    function SetOrientation(e, x, y, z) turned = {x, y, z} end
    -- Each slot has its own camera. As in the game, type 0 is the fly camera, and while the current
    -- camera is that, scripts can't aim it or switch away from it.
    cams = {[0] = {t = 2, pos = {10, 500, 430}, ori = {0, 0, 0}, fov = 104}}
    for i = 1, 3 do cams[i] = {t = 0, pos = {0, 0, 0}, ori = {0, 0, 0}, fov = 60} end
    cam_slot = 0
    function sqrt(x) return x ^ 0.5 end
    alpha = 1
    function SetEntityAlpha(e, a) alpha = a end
    function GetCurrentCamera() return cam_slot end
    function SetCurrentCamera(idx) if cams[cam_slot].t ~= 0 then cam_slot = idx end end
    function SetCamera(t, force) if cams[cam_slot].t ~= 0 or force == 1 then cams[cam_slot].t = t end end
    function GetPosition(e) return 10, 200, 30 end
    function GetCameraPosition() local c = cams[cam_slot].pos return c[1], c[2], c[3] end
    function SetCameraPosition(x, y, z) if cams[cam_slot].t ~= 0 then cams[cam_slot].pos = {x, y, z} end end
    function SetCameraOrientation(x, y, z) if cams[cam_slot].t ~= 0 then cams[cam_slot].ori = {x, y, z} end end
    function GetCameraFieldOfView() return cams[cam_slot].fov end
    function SetCameraFieldOfView(f) if cams[cam_slot].t ~= 0 then cams[cam_slot].fov = f end end
    function new_level(saved_game)
        triggers = {tv_door1 = 1, tv_door4 = 1}
        local ls = {Doors = {[1] = {}, [4] = {}}, DoorCrackedIdleAnim = {"a", "b", "c", "d"}, bStartPressed = 1}
        if saved_game == 1 then
            ls.Doors[2], ls.Doors[3], ls.bProfileExist = {}, {}, 1
            triggers.tv_door2, triggers.tv_door3 = 1, 1
        end
        ls.setState = function(self, state) self.state_name = state end
        ls.onItemSelected = function(self) self:setState('JumpToDoor') end
        Global.levelScript = ls
        return ls
    end
    function finish_jump()
        local ls = Global.levelScript
        if ls.state_name ~= 'JumpToDoor' then return end
        MainMenuProcessSelection(ls.currentDoor)
        PauseMenuControlHandler(0)
        ls.state_name = nil
    end
    Global = {StringTable = {Global = {GLZZ001TO = "New Game", GLZZ004TO = "Press /AButton/ for Options"}},
              player = {doNothing = function() raz = "Nothing" end, setNewAction = function(self, a) raz = a end}}
)lua";

bool new_games_have_raz = true;

// Left to right: Join, Choose a Character, Host, then the game's own Options
constexpr int kJoinDoor = 1;
constexpr int kPlayerDoor = 2;
constexpr int kHostDoor = 3;

class MenuGame final : public EngineAdapter {
public:
    MenuGame() : L(luaL_newstate()) {
        luaL_requiref(L, "_G", luaopen_base, 1);
        run(kLevel);
        run(kSharedLuaHelperChunkMenu);
    }
    ~MenuGame() override { lua_close(L); }

    void run(const std::string& code) {
        if (luaL_dostring(L, code.c_str()) != LUA_OK) {
            std::cerr << lua_tostring(L, -1) << "\n";
            std::abort();
        }
    }
    // The value of a Lua expression, as text
    std::string get(const std::string& expr) {
        run("__out = tostring(" + expr + ")");
        lua_getglobal(L, "__out");
        const std::string out = lua_tostring(L, -1);
        lua_pop(L, 1);
        return out;
    }

    bool initialize() override { return true; }
    void shutdown() override {}
    std::string get_current_level_code() const override { return level; }
    PlayerState read_local_player_state() const override { return local; }
    bool ensure_remote_puppet(std::uint8_t i, CharacterId c) override { crowd[i].character = c; return true; }
    void update_remote_puppet(std::uint8_t i, const PlayerState& s) override { crowd[i] = s; }
    void set_remote_puppet_name(std::uint8_t i, const std::string& name) override { crowd_names[i] = name; }
    void despawn_remote_puppet(std::uint8_t i) override { crowd.erase(i); crowd_names.erase(i); }
    void apply_saved_progression(const SavedProgression&) override {}
    void warp_to_level(const std::string& code) override { warped = code; }
    void show_hud_message(const std::string& message) override { hud.push_back(message); }
    bool set_local_character(CharacterId c) override {
        if (!has_player) return false;
        shown.push_back(c);
        return true;
    }
    bool execute_game_lua(const std::string& chunk) override {
        if (chunk.find("brain_menu") != std::string::npos || chunk.find("menu_door") != std::string::npos) run(chunk);
        return true;
    }
    int read_script_number(const char* name) const override {
        lua_getglobal(L, name);
        const int n = static_cast<int>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        return n;
    }

    PlayerState local;
    std::map<int, PlayerState> crowd; // the others shown on the brain
    std::map<int, std::string> crowd_names;
    std::string level = "STMU";
    std::string warped;
    std::vector<std::string> hud;
    bool has_player = new_games_have_raz;
    std::vector<CharacterId> shown;
    lua_State* L;
};

struct Player {
    MenuGame game;
    CoopNetworkManager net;
    BrainMenu menu;
    ChatOverlayState chat;
    QuickMenuOverlayState list;
    std::vector<CoopConfig> started;

    explicit Player(CoopConfig cfg, int saved_game = 1, const std::string& settings = "",
                    const std::string& directory = "", const std::string& hosting = "") {
        cfg.mode = "menu";
        game.run("new_level(" + std::to_string(saved_game) + ")");
        menu.set_clipboard_reader([] { return std::string(); });
        menu.set_settings_file(settings);
        menu.set_hosting_file(hosting);
        menu.set_default_directory(directory);
        menu.configure(cfg, [this](const CoopConfig& c) {
            started.push_back(c);
            net.configure_world_entry(c.skip_intro, c.keep_cutscenes, c.start_level);
            net.configure_lobby_options(c.server_name, c.lobby_password, c.public_listing);
            if (c.mode == "host") return net.start_host(c.port, c.player_name);
            if (uses_relay(c)) return net.start_client_via_relay(c.relay_host, c.relay_port, c.room_code, c.player_name);
            return net.start_client(c.host_ip, c.port, c.player_name);
        });
        frames(3);
    }
    void frame(const OverlayKeySnapshot& keys = {}) {
        chat = {};
        list = {};
        net.tick(game, 0.06f);
        menu.tick(keys, 0.06f, net, game, chat, list);
    }
    void frames(int n) {
        for (int i = 0; i < n; ++i) frame();
    }
    void press(bool OverlayKeySnapshot::*key) {
        OverlayKeySnapshot k;
        k.*key = true;
        frame(k);
        frame();
    }
    void type(const std::string& text) {
        for (char c : text) {
            OverlayKeySnapshot k;
            if (c >= 'a' && c <= 'z') k.letters[static_cast<std::size_t>(c - 'a')] = true;
            if (c >= '0' && c <= '9') k.digits[static_cast<std::size_t>(c - '0')] = true;
            k.period = c == '.';
            k.minus = c == '-';
            k.semicolon = k.shift = c == ':';
            frame(k);
            frame();
        }
    }
    // Host, with every setting
    void open_advanced() {
        open_door(3);
        for (int i = 0; i < 2; ++i) press(&OverlayKeySnapshot::down);
        press(&OverlayKeySnapshot::enter);
    }
    void open_door(int door) {
        game.run("Global.levelScript.currentDoor = " + std::to_string(door) + "; Global.levelScript:onItemSelected(1)");
        frames(4);
    }
};

CoopConfig base_config(std::uint16_t port) {
    CoopConfig cfg;
    cfg.port = port;
    cfg.player_name = "Raz";
    cfg.server_name = "Test Camp";
    cfg.gamemode = "coop";
    cfg.skip_intro = false; // hosting from the menu has to load the level anyway
    return cfg;
}

void test_join_text() {
    const auto at = [](const std::string& s) { return parse_join_target(s, "relay.example.com", 27779); };
    auto t = at(" camp-482 ");
    PSY_CHECK(t && t->room_code == "CAMP-482" && t->host == "relay.example.com" && t->port == 27779);
    t = at("my-room");
    PSY_CHECK(t && t->room_code == "my-room"); // someone's own code is kept as typed
    t = at("CAMP-482@other.example.com:4000#ABCD-EFGH-JKMN-PQRS");
    PSY_CHECK(t && t->room_code == "CAMP-482" && t->host == "other.example.com" && t->port == 4000 &&
              t->fingerprint == "ABCDEFGHJKMNPQRS");
    t = at("192.168.1.20");
    PSY_CHECK(t && t->room_code.empty() && t->host == "192.168.1.20" && t->port == 27777);
    t = at("play.example.com:28000");
    PSY_CHECK(t && t->room_code.empty() && t->port == 28000);
    t = at("psy-c0a8-0114-6c81");
    PSY_CHECK(t && t->host == "192.168.1.20" && t->port == 27777);
    t = at("braintumbler://play.example.com:4000/CAMP-482/");
    PSY_CHECK(t && t->room_code == "CAMP-482" && t->host == "play.example.com" && t->port == 4000);
    t = at("Join my Brain Tumbler room. Paste this in Join Game: BRAINTUMBLER://relay.example.com/my-room#ABCD-EFGH-JKMN-PQRS");
    PSY_CHECK(t && t->room_code == "my-room" && t->port == 27779 && t->fingerprint == "ABCDEFGHJKMNPQRS");
    for (const char* bad : {"", "   ", "1234", "a", "bad room", "1.2.3.4:0", "1.2.3.4:99999", "1.2.3.4:x", "PSY-12",
                            "PSY-c0a8-0114-0000", "@host", "CAMP-482@", "CAMP-482@host#short", "host/path.com", "a|b.com",
                            "braintumbler://", "braintumbler://host.com", "braintumbler://host.com/", "braintumbler://host.com/1234",
                            "braintumbler://bad host/CAMP-482"}) {
        PSY_CHECK(!at(bad));
    }
    PSY_CHECK(!parse_join_target("CAMP-482", "", 27779)); // a bare code needs a server
    const std::string code = random_room_code();
    PSY_CHECK(at(code)->room_code == code);
}

void test_invite_with_password() {
    const std::string fp = "ABCDEFGHJKMNPQRS";
    const std::string pw = "." + encode_invite_password("camp #1");
    for (const std::string& text : {"braintumbler://psynet.example.com:4000/CAMP-482#" + fp + pw, "CAMP-482@psynet.example.com:4000#" + fp + pw}) {
        const auto t = parse_join_target(text, "", 0);
        PSY_CHECK(t && t->room_code == "CAMP-482" && t->port == 4000 && t->fingerprint == fp && t->password == "camp #1");
    }
    const auto no_fp = parse_join_target("CAMP-482@psynet.example.com#" + pw, "", 0);
    PSY_CHECK(no_fp && no_fp->fingerprint.empty() && no_fp->password == "camp #1");
    PSY_CHECK(parse_join_target("CAMP-482@psynet.example.com#" + fp, "", 0)->password.empty());
    // A broken password or fingerprint isn't joined as if it were whole
    PSY_CHECK(!parse_join_target("CAMP-482@psynet.example.com#" + fp + ".!!", "", 0));
    PSY_CHECK(!parse_join_target("CAMP-482@psynet.example.com#" + fp + ".", "", 0));
    PSY_CHECK(!parse_join_target("CAMP-482@psynet.example.com#ABC" + pw, "", 0));

    // The invite's password is used to join, and the player isn't asked
    Player p(base_config(27971));
    p.menu.request_join("braintumbler://127.0.0.1:9/CAMP-482#" + fp + pw);
    p.frames(3);
    PSY_CHECK(p.started.size() == 1 && p.started[0].room_code == "CAMP-482" && p.started[0].lobby_password == "camp #1");
}

void test_doors() {
    for (int saved_game : {0, 1}) {
        Player p(base_config(27950), saved_game);
        MenuGame& g = p.game;
        PSY_CHECK(g.get("Global.StringTable.Global.GLZZ001TO") == "Press /AButton/ to Join a Game");
        PSY_CHECK(g.get("Global.StringTable.Global.GLZZ004TO") == "Press /AButton/ for Options");
        // Doors 2 and 3 are there with and without a saved game
        PSY_CHECK(g.get("Global.levelScript.Doors[2] and Global.levelScript.Doors[3] and triggers.tv_door2 and triggers.tv_door3") == "1");
        PSY_CHECK(g.get("Global.levelScript.bProfileExist") == "1");

        // Options is still the game's own
        g.run("Global.levelScript.currentDoor = 4; Global.levelScript:onItemSelected(1)");
        PSY_CHECK(g.get("Global.levelScript.state_name") == "JumpToDoor");
        g.run("finish_jump()");
        PSY_CHECK(g.get("picked") == "4");
        p.frames(4);
        PSY_CHECK(!p.menu.is_open());

        // The others open a panel, and never reach New Game, Continue or Load
        for (int door = 1; door <= 3; ++door) {
            g.run("picked = 0");
            p.open_door(door);
            PSY_CHECK(p.menu.is_open() && p.list.open && !p.list.items.empty());
            PSY_CHECK(g.get("paused") == "1" && g.get("raz") == "Nothing" && g.get("picked") == "0");
            PSY_CHECK(g.get("Global.levelScript.state_name") == "nil");
            // Raz isn't let go until the key is up, or the game would pick the door again
            OverlayKeySnapshot esc;
            esc.escape = true;
            for (int i = 0; i < 6; ++i) p.frame(esc);
            PSY_CHECK(!p.menu.is_open() && g.get("paused") == "1");
            p.frames(4);
            PSY_CHECK(g.get("paused") == "0" && g.get("raz") == "Stand");
        }
        PSY_CHECK(p.started.empty());

        // Going back to the menu level makes a new script object
        g.run("new_level(0)");
        p.frames(4);
        p.open_door(kHostDoor);
        PSY_CHECK(p.menu.is_open());
    }
}

// Whether the camera in use shows the character (at 10, 200, 30, middle at 295) straight ahead at the
// right distance, and the same way to the right each time. A camera looks along its own -z, and the
// game turns it by pitch, then yaw.
bool framed(MenuGame& game) {
    const auto num = [&](const std::string& e) { return std::stod(game.get("cams[cam_slot]." + e)); };
    const double rad = 3.14159265358979 / 180.0;
    const double pitch = num("ori[1]") * rad, yaw = num("ori[2]") * rad;
    const double dx = 10 - num("pos[1]"), dy = 295 - num("pos[2]"), dz = 30 - num("pos[3]");
    const double back = dx * std::sin(yaw) + dz * std::cos(yaw);
    const double ahead = dy * std::sin(pitch) - back * std::cos(pitch);
    const double up = dy * std::cos(pitch) + back * std::sin(pitch);
    const double right = dx * std::cos(yaw) - dz * std::sin(yaw);
    return std::abs(ahead - 360) < 3 && std::abs(right - 155) < 3 && std::abs(up) < 3;
}

void test_held_key_and_player() {
    Player p(base_config(27951));
    // The key that picked the door is still down when the panel opens. It mustn't start hosting.
    p.game.run("Global.levelScript.currentDoor = " + std::to_string(kHostDoor) + "; Global.levelScript:onItemSelected(1)");
    OverlayKeySnapshot enter;
    enter.enter = true;
    for (int i = 0; i < 8; ++i) p.frame(enter);
    PSY_CHECK(p.menu.is_open() && p.started.empty());
    // Keys are kept from the game while a panel is open, so Esc doesn't also open the game's own menu.
    // Not while another window or the game's own menu has the keys. The Host list stays centered.
    PSY_CHECK(p.menu.hides_game_keys() && !p.list.dock_left);
    OverlayKeySnapshot away;
    away.focused = false;
    p.frame(away);
    PSY_CHECK(p.menu.is_open() && !p.menu.hides_game_keys());
    p.frame();
    p.press(&OverlayKeySnapshot::escape);
    p.frames(4);
    PSY_CHECK(!p.menu.is_open() && !p.menu.hides_game_keys());

    // The game's own menu buttons work too: D-pad or stick, A to pick and B to go back. So do the
    // mouse wheel, and a right click to go back. A direction held from walking there doesn't count.
    const auto pad = [&](std::uint32_t buttons) {
        OverlayKeySnapshot k;
        k.pad = buttons;
        p.frame(k);
        p.frame();
    };
    p.game.run("Global.levelScript.currentDoor = " + std::to_string(kHostDoor) + "; Global.levelScript:onItemSelected(1)");
    OverlayKeySnapshot walking;
    walking.pad = kPadA | kPadDown;
    for (int i = 0; i < 20; ++i) p.frame(walking);
    PSY_CHECK(p.menu.is_open() && p.list.selected_index == 0 && p.started.empty());
    p.frames(2);
    pad(kPadDown);
    PSY_CHECK(p.list.selected_index == 1 && p.list.footer_hint.find("A PICK | B BACK") != std::string::npos);
    OverlayKeySnapshot wheel;
    wheel.mouse.scroll = 1;
    p.frame(wheel);
    PSY_CHECK(p.list.selected_index == 2);
    pad(kPadB);
    p.frames(4);
    PSY_CHECK(!p.menu.is_open());
    p.open_door(kHostDoor);
    OverlayKeySnapshot right_click;
    right_click.mouse.cancelled = true;
    p.frame(right_click);
    p.frames(4);
    PSY_CHECK(!p.menu.is_open());

    const auto& all = CharacterRegistry::builtins();
    p.open_door(kPlayerDoor);
    // Door 2 opens Profile (centered, brain camera untouched), with Choose a Character on its own panel
    PSY_CHECK(p.list.title == "PROFILE" && !p.list.dock_left && p.menu.hides_game_keys());
    PSY_CHECK(p.list.items[0] == "Choose a Character" && p.list.shortcuts[0] == all[0].display_name &&
              p.list.items[1] == "Your Name: Raz" && p.list.items[2] == "Options" && p.list.items[3] == "My Character in Cutscenes" &&
              p.list.items[4] == "Help" && p.list.items[5] == "Back" && p.list.selected_index == 0);
    PSY_CHECK(p.game.get("cam_slot") == "0");
    // Enter Choose a Character: docked left with only the 100 characters, character framed on the right
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "CHOOSE A CHARACTER" && p.list.dock_left && p.list.items.size() == all.size());
    PSY_CHECK(p.list.selected_index == 0 && p.list.shortcuts[0] == "PICKED");
    PSY_CHECK(!p.game.shown.empty() && p.game.shown.back() == CharacterId::Raz);
    p.press(&OverlayKeySnapshot::down);
    PSY_CHECK(p.list.selected_index == 1);
    PSY_CHECK(p.list.subtitle == CharacterRegistry::about(all[1].id));
    for (const auto& c : all) {
        const std::string about = CharacterRegistry::about(c.id);
        PSY_CHECK(!about.empty() && about.size() <= 52); // what fits beside the character on a small screen
    }
    // Scrolling past doesn't load each model. Stopping on one fades the old one out and it in, turning.
    PSY_CHECK(p.game.shown.back() == CharacterId::Raz && p.game.get("alpha") == "1.0");
    double lowest = 1.0;
    for (int i = 0; i < 20 && p.game.shown.back() == CharacterId::Raz; ++i) {
        const double before = std::stod(p.game.get("alpha"));
        lowest = std::min(lowest, before);
        p.frame();
    }
    PSY_CHECK(p.game.shown.back() == all[1].id && lowest > 0.0 && lowest < 0.7);
    PSY_CHECK(std::stod(p.game.get("alpha")) == 0.0); // the new one starts clear, not solid
    p.frames(6);
    PSY_CHECK(p.game.get("alpha") == "1.0");
    PSY_CHECK(p.game.get("turned[2]") != "90");
    // Upright while it turns, or it would swing into the brain
    PSY_CHECK(p.game.get("turned[1]") == "0" && p.game.get("turned[3]") == "0");
    // A scripted camera (type 1) on its own slot, never the fly camera (type 0). It faces the
    // character from nearer, level, with the character to the right of the list.
    PSY_CHECK(p.game.get("cam_slot") == "2" && p.game.get("cams[2].t") == "1" && p.game.get("cams[2].fov") == "104");
    PSY_CHECK(p.game.get("cams[2].ori[3]") == "0" && framed(p.game));
    PSY_CHECK(p.game.get("cams[0].t") == "2" && p.game.get("cams[0].pos[3]") == "430"); // the brain's own is untouched
    // The same from every side the brain's camera can be on
    for (int deg = 0; deg < 360; deg += 10) {
        const double a = deg * 3.14159265358979 / 180.0;
        p.game.run("__psycoop_brain_menu_camera(0) cams[0].pos = {" + std::to_string(10 + 400 * std::sin(a)) + ", 500, " +
                   std::to_string(30 + 400 * std::cos(a)) + "} __psycoop_brain_menu_camera(1)");
        PSY_CHECK(framed(p.game));
    }
    p.game.run("__psycoop_brain_menu_camera(0) cams[0].pos = {10, 500, 430} __psycoop_brain_menu_camera(1)");
    // The level script set up again with the panel open: slot 0 comes back, then slot 2 frames the character again
    p.game.run("Global.levelScript.__psycoop_brain = nil __psycoop_brain_menu_tick(-1)");
    PSY_CHECK(p.game.get("cam_slot") == "0");
    p.frames(2);
    PSY_CHECK(p.game.get("cam_slot") == "2" && framed(p.game));
    // Esc returns to Profile, restores the picked character and slot 0
    p.press(&OverlayKeySnapshot::escape);
    p.frames(8);
    PSY_CHECK(p.list.title == "PROFILE" && p.list.selected_index == 0);
    PSY_CHECK(p.game.shown.back() == CharacterId::Raz && p.game.get("turned[2]") == "90");
    PSY_CHECK(p.game.get("turned[1]") == "8" && p.game.get("turned[3]") == "-5");
    PSY_CHECK(p.game.get("cam_slot") == "0");

    // Picking a character returns to Profile with the new character badge and restores slot 0
    p.press(&OverlayKeySnapshot::enter);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "PROFILE" && p.list.shortcuts[0] == all[1].display_name && p.menu.character() == all[1].short_name);
    p.frames(2);
    PSY_CHECK(p.game.get("cam_slot") == "0"); // the brain's untouched walking camera is back
    p.frames(8);
    PSY_CHECK(p.game.shown.back() == all[1].id); // and it stays on the brain

    // Re-opening Choose a Character starts on the picked character
    p.press(&OverlayKeySnapshot::enter);
    // It's also at the top now, under Recent. Left and Right move between the groups.
    PSY_CHECK(p.list.title == "CHOOSE A CHARACTER" && p.list.selected_index == 0 && p.list.items.size() == all.size() + 1);
    PSY_CHECK(p.list.items[0] == all[1].display_name && p.list.section_breaks[0] == "RECENT" && p.list.section_breaks[1] == "CAMPERS");
    PSY_CHECK(p.game.shown.back() == all[1].id);
    p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(p.list.selected_index == 1);
    p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(p.list.section_breaks[static_cast<std::size_t>(p.list.selected_index)] == "COUNSELORS AND ASYLUM");
    for (int i = 0; i < 4; ++i) p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(p.list.section_breaks[static_cast<std::size_t>(p.list.selected_index)] == "CREATURES");
    for (int i = 0; i < 5; ++i) p.press(&OverlayKeySnapshot::left);
    PSY_CHECK(p.list.selected_index == 0);
    p.press(&OverlayKeySnapshot::escape);

    // Changing the name from Profile
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.chat.open && p.chat.prompt_title == "YOUR NAME" && p.chat.input_text == "Raz");
    for (int i = 0; i < 3; ++i) p.press(&OverlayKeySnapshot::backspace);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.chat.open && p.chat.recent_lines[0].find("empty") != std::string::npos);
    p.type("lili");
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.open && p.list.title == "PROFILE" && p.list.items[1] == "Your Name: lili" && p.menu.choices().player_name == "lili");

    // No Raz yet, such as on the title screen: it tries again until there is one
    new_games_have_raz = false;
    Player q(base_config(27957));
    new_games_have_raz = true;
    q.frames(12);
    PSY_CHECK(q.game.shown.empty());
    q.game.has_player = true;
    q.frames(12);
    PSY_CHECK(q.game.shown.size() == 1 && q.game.shown[0] == CharacterId::Raz);
}

void test_online_choices() {
    CoopConfig cfg = base_config(27952);
    cfg.relay_host = "relay.example.com";
    Player p(cfg);
    p.open_advanced();
    // Start, Mode, Save Slot, Story, Rules, Who Can Join, Room Name, Password, Help, Back. The story starts at camp, so
    // there's no world to pick. No room code: a local game.
    PSY_CHECK(p.list.items.size() == 10 && p.list.items[4] == "Rules" && p.list.items[5] == "Who Can Join: My Network Only");
    for (int i = 0; i < 5; ++i) p.press(&OverlayKeySnapshot::down);
    PSY_CHECK(p.list.subtitle.find("Local only") == 0); // the top line explains the highlighted row
    p.press(&OverlayKeySnapshot::left);
    PSY_CHECK(p.list.items[5] == "Who Can Join: Friends I Invite");
    p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(p.list.items[5] == "Who Can Join: My Network Only");
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.items.size() == 11 && p.list.items[8] == "Room Code: New Each Time" && p.list.items[5] == "Who Can Join: Anyone Online");
    for (int i = 0; i < 5; ++i) p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.size() == 1 && p.started[0].mode == "host" && p.started[0].room_code.size() >= 7);

    // The starter passes the old launcher's Online choice: Play Online starts on
    CoopConfig online = base_config(27953);
    online.relay_host = "relay.example.com";
    online.play_online = true;
    Player q(online);
    q.open_advanced();
    PSY_CHECK(q.list.items[5] == "Who Can Join: Anyone Online");

    // Up to 2.0.0-rc.2, the old launcher's LAN choice was saved as the player's. Online wins once.
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_online.ini").string();
    std::ofstream(file) << "name = Raz\nplay_online = 0\npublic_listing = 1\n";
    {
        Player old(online, 1, file);
        old.open_advanced();
        PSY_CHECK(old.list.items[5] == "Who Can Join: Anyone Online");
        for (int i = 0; i < 5; ++i) old.press(&OverlayKeySnapshot::down);
        PSY_CHECK(old.list.subtitle.find("password") != std::string::npos);
        old.press(&OverlayKeySnapshot::left);
        PSY_CHECK(old.list.items[5] == "Who Can Join: My Network Only");
    }
    {
        Player chosen(online, 1, file);   // picked in this menu, so it's kept
        chosen.open_advanced();
        PSY_CHECK(chosen.list.items[5] == "Who Can Join: My Network Only");
    }
    std::remove(file.c_str());
}

void test_host_settings() {
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_menu.ini").string();
    std::remove(file.c_str());
    CoopConfig cfg = base_config(27958);
    cfg.relay_host = "relay.example.com";
    cfg.server_name.clear();
    {
        Player p(cfg, 1, file);
        p.open_advanced();
        PSY_CHECK(p.list.items[1] == "Game Mode: Co-op Campaign" && p.list.items[2] == "Save Slot: Latest (Slot 1, Empty)" &&
                  p.list.items[3] == "Story Cutscenes");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.list.items[1] == "Game Mode: Hide & Seek");
        PSY_CHECK(p.list.items[3] == "Rules"); // Story Cutscenes is only for the story
        p.press(&OverlayKeySnapshot::left);
        p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.list.items[1] == "Game Mode: Free-Roam Hangout");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.list.items[2] == "Start In: " + WorldRegistry::builtins().back().display_name);
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::left); // online, not in the public list
        PSY_CHECK(p.list.items[4] == "Who Can Join: Friends I Invite");
        p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.items[5] == "Room Name: Raz's Lobby");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.chat.prompt_title == "ROOM NAME");
        p.type("camp");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items[5] == "Room Name: camp");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.chat.prompt_title == "ROOM PASSWORD" && p.chat.mask_input);
        p.type("pw");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.shortcuts[6] == "SET");
        // With a password on an online room, invites can carry it. Off unless the host turns it on.
        p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.items[7] == "Invites Include Password" && p.list.shortcuts[7] == "OFF");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.shortcuts[7] == "ON" && p.menu.choices().invite_password);
        p.press(&OverlayKeySnapshot::up);

        // Rules follow the mode: Free-Roam has no round length
        for (int i = 0; i < 3; ++i) p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "HOST A GAME / RULES" && p.list.items[0] == "Friendly Fire" && p.list.shortcuts[0] == "OFF");
        PSY_CHECK(std::find(p.list.items.begin(), p.list.items.end(), "Round Length") == p.list.items.end());
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.shortcuts[0] == "ON");
        const auto gravity = std::find(p.list.items.begin(), p.list.items.end(), "Gravity") - p.list.items.begin();
        for (int i = 0; i < gravity; ++i) p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.shortcuts[static_cast<std::size_t>(gravity)] == "Normal");
        p.press(&OverlayKeySnapshot::left);
        p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.list.shortcuts[static_cast<std::size_t>(gravity)] == "Moon");
        p.press(&OverlayKeySnapshot::escape);
        PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED" && p.list.items[static_cast<std::size_t>(p.list.selected_index)] == "Rules");

        // Hide & Seek shows its own rules
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::right);
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.list.items[1] == "Game Mode: Hide & Seek");
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items[0] == "Round Length" && p.list.shortcuts[0] == "3:00" && p.list.items[1] == "Start a Round" &&
                  p.list.shortcuts[1] == "Host Starts" && p.list.items[2] == "Break Between Rounds" && p.list.shortcuts[2] == "30 s" &&
                  p.list.items[3] == "Hiding Countdown");
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.list.shortcuts[0] == "4:00");
        p.press(&OverlayKeySnapshot::escape);
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::left);
        p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.list.items[1] == "Game Mode: Free-Roam Hangout");
    }
    {
        // A new launch remembers everything but the password
        Player p(cfg, 1, file);
        p.open_advanced();
        PSY_CHECK(p.list.items[1] == "Game Mode: Free-Roam Hangout" &&
                  p.list.items[4] == "Who Can Join: Friends I Invite" && p.list.items[5] == "Room Name: camp" && p.list.shortcuts[6] == "NONE" &&
                  p.list.items[7] == "Room Code: New Each Time" && p.menu.choices().invite_password);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1 && p.started[0].gamemode == "freeroam" &&
                  p.started[0].start_level == WorldRegistry::builtins().back().code && p.started[0].server_name == "camp" &&
                  !p.started[0].public_listing && !p.started[0].room_code.empty());
        PSY_CHECK(p.started[0].friendly_fire && p.started[0].gravity_pct == 50 && p.started[0].round_time_sec == 240);
    }
    // Unknown names from another version are ignored
    {
        FILE* f = std::fopen(file.c_str(), "w");
        std::fputs("name = Sasha\ncharacter = nobody\ngamemode = nothing\nstart_level = XXXX\ngravity_pct = 3\n"
                   "friendly_fire = yes\nmode = host\n", f);
        std::fclose(f);
        Player p(cfg, 1, file);
        PSY_CHECK(p.menu.choices().player_name == "Sasha" && p.menu.choices().character == "raz" &&
                  p.menu.choices().gamemode == "coop" && p.menu.choices().start_level == "CAMA" &&
                  p.menu.choices().gravity_pct == 100 && !p.menu.choices().friendly_fire && p.menu.choices().mode == "menu");
    }
    std::remove(file.c_str());
}

void test_mode_and_world_pickers() {
    CoopConfig cfg = base_config(27959);
    Player p(cfg);
    p.open_advanced();
    PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED");
    // Host menu groups Match, Room, and Back with section breaks
    PSY_CHECK(p.list.section_breaks.size() == p.list.items.size());
    PSY_CHECK(p.list.section_breaks[1] == "MATCH");
    PSY_CHECK(p.list.section_breaks[p.list.section_breaks.size() - 2] == "-"); // before Help and Back

    // Enter on Game Mode opens the full mode picker list instead of cycling one by one
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "CHOOSE A GAME MODE");
    const auto& modes = GameModeManager::builtin_modes();
    PSY_CHECK(p.list.items.size() == modes.size());
    PSY_CHECK(p.list.items[0] == "Free-Roam Hangout" && p.list.items[1] == "Co-op Campaign" && p.list.items[2] == "Hide & Seek");
    PSY_CHECK(p.list.selected_index == 1 && p.list.shortcuts[1] == "PICKED");
    PSY_CHECK(p.list.subtitle == modes[0].blurb);

    // Esc cancels back to Host without changing the mode
    p.press(&OverlayKeySnapshot::down);
    PSY_CHECK(p.list.subtitle == modes[1].blurb);
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED" && p.list.items[1] == "Game Mode: Co-op Campaign");

    // Open again and pick Free-Roam Hangout -> friendly peaceful defaults apply automatically
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "CHOOSE A GAME MODE");
    p.press(&OverlayKeySnapshot::up);
    PSY_CHECK(p.list.selected_index == 0);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED" && p.list.items[1] == "Game Mode: Free-Roam Hangout");
    PSY_CHECK(!p.menu.choices().enemies_attack && !p.menu.choices().attack_passive_animals &&
              p.menu.choices().peaceful_aggressive_animals);

    // Enter on Start In opens the categorized world picker with Left/Right paging
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "CHOOSE A WORLD");
    const auto& worlds = WorldRegistry::builtins();
    PSY_CHECK(p.list.items.size() == worlds.size());
    PSY_CHECK(p.list.section_breaks.size() == worlds.size());
    PSY_CHECK(p.list.section_breaks[0] == WorldRegistry::category_label(worlds[0].category));
    p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(p.list.selected_index == 10);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED" && p.list.items[2] == "Start In: " + worlds[10].display_name);
    PSY_CHECK(p.list.selected_index == 2);

    // Esc from world picker keeps the current world
    p.press(&OverlayKeySnapshot::enter);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED" && p.list.items[2] == "Start In: " + worlds[10].display_name);

    // Switching back to Co-op Campaign restores normal combat/wildlife defaults
    p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::enter);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.items[1] == "Game Mode: Co-op Campaign");
    PSY_CHECK(p.menu.choices().enemies_attack && p.menu.choices().attack_passive_animals &&
              !p.menu.choices().peaceful_aggressive_animals);

    // Config loader defaults Free-Roam Hangout to peaceful & animal-friendly unless overridden
    const std::string ini = (std::filesystem::temp_directory_path() / "psycoop_test_hangout_defaults.ini").string();
    {
        FILE* f = std::fopen(ini.c_str(), "w");
        std::fputs("gamemode = freeroam\n", f);
        std::fclose(f);
        const CoopConfig loaded = load_coop_config(ini);
        PSY_CHECK(!loaded.enemies_attack && !loaded.attack_passive_animals && loaded.peaceful_aggressive_animals);

        f = std::fopen(ini.c_str(), "w");
        std::fputs("gamemode = freeroam\nattack_passive_animals = true\npeaceful_aggressive_animals = false\n", f);
        std::fclose(f);
        const CoopConfig overridden = load_coop_config(ini);
        PSY_CHECK(!overridden.enemies_attack && overridden.attack_passive_animals && !overridden.peaceful_aggressive_animals);
    }
    std::remove(ini.c_str());
}

// The Hangout is what a new player hosts. A mode saved before still wins, with its own rules.
void test_hangout_is_the_default() {
    PSY_CHECK(CoopConfig{}.gamemode == "freeroam");
    const std::string ini = (std::filesystem::temp_directory_path() / "psycoop_test_default_mode.ini").string();
    const std::string saved = (std::filesystem::temp_directory_path() / "psycoop_test_default_menu.ini").string();
    const auto write = [](const std::string& path, const char* text) {
        FILE* f = std::fopen(path.c_str(), "w");
        std::fputs(text, f);
        std::fclose(f);
    };
    std::remove(saved.c_str());
    write(ini, "mode = menu\nport = 27968\n");
    {
        Player p(load_coop_config(ini), 1, saved);
        p.open_advanced();
        PSY_CHECK(p.list.items[1] == "Game Mode: Free-Roam Hangout" && !p.menu.choices().enemies_attack);
    }
    write(saved, "gamemode = coop\n");
    {
        Player p(load_coop_config(ini), 1, saved);
        p.open_advanced();
        PSY_CHECK(p.list.items[1] == "Game Mode: Co-op Campaign");
        PSY_CHECK(p.menu.choices().enemies_attack && p.menu.choices().attack_passive_animals &&
                  !p.menu.choices().peaceful_aggressive_animals);
    }
    std::remove(ini.c_str());
    std::remove(saved.c_str());
}

// What the host picked for enemies and animals survives starting in Free-Roam, and going into or out
// of Free-Roam during a session still changes them
void test_hangout_rules_at_start() {
    struct Session {
        CoopNetworkManager net;
        GameModeManager gamemode;
        MenuGame adapter;
    };
    const auto start = [](Session& s, const CoopConfig& cfg) {
        s.net.configure_enemies_attack(cfg.enemies_attack);
        s.net.configure_wildlife_rules(cfg.attack_passive_animals, cfg.peaceful_aggressive_animals);
        PSY_CHECK(start_session(s, cfg, [](const std::string&) {}, [](const std::string&) {}));
    };
    CoopConfig cfg = base_config(27967);
    cfg.mode = "host";
    cfg.gamemode = "freeroam"; // with the normal rules, picked by the host
    cfg.mode_settings["koth_move"] = 9999.0f;
    {
        Session s;
        start(s, cfg);
        PSY_CHECK(s.gamemode.current_mode(s.net) == GameMode::FreeRoam);
        // A mode setting is used and kept in range. The rest stay normal.
        PSY_CHECK(s.gamemode.setting(GameModeManager::KothMove) == 90.0f && s.gamemode.setting(GameModeManager::PotatoFuse) == 15.0f);
        PSY_CHECK(s.net.enemies_attack() && s.net.attack_passive_animals() && !s.net.peaceful_aggressive_animals());
        s.gamemode.set_mode(s.net, GameMode::Coop);
        s.gamemode.set_mode(s.net, GameMode::FreeRoam);
        PSY_CHECK(!s.net.enemies_attack() && !s.net.attack_passive_animals() && s.net.peaceful_aggressive_animals());
    }
    {
        cfg.enemies_attack = cfg.attack_passive_animals = false;
        cfg.peaceful_aggressive_animals = true;
        Session s;
        start(s, cfg);
        PSY_CHECK(!s.net.enemies_attack() && !s.net.attack_passive_animals() && s.net.peaceful_aggressive_animals());
    }

    // Stepping past Free-Roam keeps the host's own rules, and rules set in brain-tumbler.ini stay set in it
    for (const bool from_ini : {false, true}) {
        CoopConfig own = base_config(27967);
        own.gamemode = "coop";
        own.attack_passive_animals = false;
        own.enemies_attack_set = from_ini;
        Player p(own);
        p.open_advanced();
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::right);
        for (int i = 0; i < 20 && p.menu.choices().gamemode != "freeroam"; ++i) p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.menu.choices().gamemode == "freeroam");
        PSY_CHECK(p.menu.choices().enemies_attack == from_ini && !p.menu.choices().attack_passive_animals &&
                  p.menu.choices().peaceful_aggressive_animals);
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.menu.choices().gamemode != "freeroam");
        PSY_CHECK(p.menu.choices().enemies_attack && !p.menu.choices().attack_passive_animals &&
                  !p.menu.choices().peaceful_aggressive_animals);
    }

    // Saved in Free-Roam by a version without the peaceful defaults: they apply. After that, the
    // player's own rules are kept.
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_hangout_saved.ini").string();
    const auto write = [&](const char* text) {
        FILE* f = std::fopen(file.c_str(), "w");
        std::fputs(text, f);
        std::fclose(f);
    };
    write("gamemode = freeroam\nenemies_attack = 1\nattack_passive_animals = 1\npeaceful_aggressive_animals = 0\n");
    {
        Player p(base_config(27967), 1, file);
        PSY_CHECK(!p.menu.choices().enemies_attack && !p.menu.choices().attack_passive_animals &&
                  p.menu.choices().peaceful_aggressive_animals);
        p.open_advanced();
        const auto rules = std::find(p.list.items.begin(), p.list.items.end(), "Rules") - p.list.items.begin();
        for (int i = 0; i < rules; ++i) p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        const auto enemies = std::find(p.list.items.begin(), p.list.items.end(), "Enemies Attack") - p.list.items.begin();
        PSY_CHECK(enemies < static_cast<std::ptrdiff_t>(p.list.items.size()));
        for (int i = 0; i < enemies; ++i) p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.menu.choices().enemies_attack);
    }
    {
        Player p(base_config(27967), 1, file);
        PSY_CHECK(p.menu.choices().enemies_attack && !p.menu.choices().attack_passive_animals);
    }
    std::remove(file.c_str());
}

// The character the player picked goes through the door, not Raz
void test_character_during_jump() {
    CoopConfig cfg = base_config(27968);
    cfg.character = "milkman";
    const CharacterId milkman = CharacterRegistry::find_by_short_name("milkman")->id;
    Player p(cfg);
    p.frames(3);
    PSY_CHECK(!p.game.shown.empty() && p.game.shown.back() == milkman);
    p.open_advanced();
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.game.get("Global.levelScript.state_name") == "JumpToDoor");
    p.frames(20); // jumping
    p.game.run("finish_jump()");
    p.frames(3); // going into the level
    PSY_CHECK(p.game.warped == "CAKC");
    PSY_CHECK(std::all_of(p.game.shown.begin(), p.game.shown.end(), [&](CharacterId c) { return c == milkman; }));
}

// Host opens on the simple choices. They use the normal rules, and leave the ones in Advanced alone.
void test_simple_hosting() {
    CoopConfig cfg = base_config(27972);
    cfg.gamemode = "hide_and_seek";
    cfg.gravity_pct = 50;
    cfg.friendly_fire = true;
    cfg.free_roam_override = true;
    cfg.start_level = "CASA";
    cfg.coop_save_slot = "slot2";
    cfg.lobby_password = "pw";
    cfg.play_online = true; // as every starter says
    cfg.relay_host = "relay.example.com";
    {
        Player p(cfg);
        p.open_door(kHostDoor);
        PSY_CHECK(p.list.title == "HOST A GAME" && p.list.items.size() == 7 && p.list.items[0] == "Play Co-op" &&
                  p.list.items[1] == "Other Game Modes" && p.list.items[2] == "Advanced" &&
                  p.list.items[3] == "Who Can Join: Anyone Online" && p.list.items[4] == "Password" && p.list.shortcuts[4] == "SET");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.empty() && p.list.title == "CHOOSE A SAVE SLOT");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1);
        const CoopConfig& c = p.started[0];
        PSY_CHECK(c.gamemode == "coop" && c.start_level == "CAKC" && c.show_story_intro && c.keep_cutscenes && !c.unlock_all_powers && !c.unlock_all_items && c.gravity_pct == 100 && !c.friendly_fire && c.enemies_attack);
        PSY_CHECK(c.coop_save_slot == "slot2" && c.lobby_password == "pw" && c.server_name == "Test Camp");
        PSY_CHECK(p.menu.choices().gamemode == "hide_and_seek" && p.menu.choices().gravity_pct == 50);
    }
    Player p(cfg);
    p.open_door(kHostDoor);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "CHOOSE A GAME MODE" && p.list.items.size() == GameModeManager::builtin_modes().size() - 1);
    PSY_CHECK(std::find(p.list.items.begin(), p.list.items.end(), "Co-op Campaign") == p.list.items.end());
    PSY_CHECK(p.list.items[static_cast<std::size_t>(p.list.selected_index)] == "Hide & Seek");
    PSY_CHECK(p.list.subtitle.find("Hide, then") == 0);
    const auto pick = [&](const std::string& name) {
        for (int i = 0; i < 30 && p.list.items[static_cast<std::size_t>(p.list.selected_index)] != name; ++i) {
            p.press(&OverlayKeySnapshot::down);
        }
        p.press(&OverlayKeySnapshot::enter);
    };
    pick("Psychic Freeze Tag");
    PSY_CHECK(p.list.title == "HOST A GAME / PSYCHIC FREEZE TAG" && p.list.selected_index == 0 && p.list.items[0] == "Start Hosting" &&
              p.list.items[1] == "Start In: Sasha's Underground Lab" && p.list.items[2] == "Round Length");
    // A world and Rules go back to where they were opened from
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "CHOOSE A WORLD");
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "HOST A GAME / PSYCHIC FREEZE TAG" && p.list.selected_index == 1);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(p.list.shortcuts[2] == "4:00");
    // Back to the list, back to the first panel, and into every setting
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "CHOOSE A GAME MODE");
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "HOST A GAME" && p.list.selected_index == 1);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED" && p.list.items[1] == "Game Mode: Psychic Freeze Tag");
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "HOST A GAME" && p.list.selected_index == 2);
    p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::enter);
    pick("Free-Roam Hangout");
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.size() == 1 && p.started[0].gamemode == "freeroam" && !p.started[0].enemies_attack &&
              p.started[0].round_time_sec == 240 && p.started[0].gravity_pct == 100 && p.started[0].start_level == "CASA");
}

// Play Co-op and Advanced show what's in each save slot
void test_save_slots() {
    const auto dir = CoopSaveStore::default_saves_dir();
    std::filesystem::remove_all(dir);
    const std::int64_t now = CoopSaveStore::now_epoch();
    const auto save = [&](const char* slot, const char* level, int rank, std::int64_t at) {
        CoopSaveData data;
        data.slot_id = slot;
        data.last_level = level;
        data.progression.psi_rank = static_cast<std::uint16_t>(rank);
        data.saved_at_epoch = at;
        PSY_CHECK(CoopSaveStore::save(dir, data));
    };
    const auto has_story = [&](const char* slot) { return CoopSaveStore::exists(dir, slot); };
    const auto press_x = [](Player& p) {
        OverlayKeySnapshot k;
        k.letters['x' - 'a'] = true;
        p.frame(k);
        p.frame();
    };
    const auto open_slots = [](Player& p) {
        p.open_door(kHostDoor);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "CHOOSE A SAVE SLOT" && p.list.items.size() == 5);
    };
    CoopConfig cfg = base_config(27974);
    { // nothing saved yet: a new story goes in the first slot, and saves
        Player p(cfg);
        open_slots(p);
        PSY_CHECK(p.list.items[0] == "Slot 1: Empty" && p.list.shortcuts[0] == "NEW STORY" && p.list.selected_index == 0);
        press_x(p); // nothing to erase
        PSY_CHECK(p.list.subtitle.find("Starts a new story") == 0);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1 && p.started[0].coop_save_slot == "slot1");
    }
    save("slot1", "CAKC", 3, now - 3 * 86400);
    save("slot2", "MMI1", 18, now - 5 * 60);
    std::ofstream(CoopSaveStore::slot_path(dir, "slot3")) << CoopSaveStore::kHeader << "\nslot=slot3\n"; // cut short
    { // the one played last is picked first
        Player p(cfg);
        open_slots(p);
        PSY_CHECK(p.list.items[0] == "Slot 1: Kids' Cabins, Rank 3" && p.list.shortcuts[0] == "3 DAYS AGO");
        PSY_CHECK(p.list.items[1].find("Slot 2: ") == 0 && p.list.items[1].find(", Rank 18") != std::string::npos &&
                  p.list.shortcuts[1] == "5 MIN AGO" && p.list.selected_index == 1);
        PSY_CHECK(p.list.items[2] == "Slot 3: Can't Be Read" && p.list.items[3] == "Play Without Saving");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.empty() && p.list.subtitle.find("can't read") != std::string::npos);
        // Erasing asks first, and moving away takes the question back
        p.press(&OverlayKeySnapshot::up);
        press_x(p);
        PSY_CHECK(p.list.subtitle.find("Erase the story in Slot 2?") == 0 && has_story("slot2"));
        p.press(&OverlayKeySnapshot::up);
        press_x(p);
        PSY_CHECK(has_story("slot1") && has_story("slot2"));
        press_x(p);
        PSY_CHECK(!has_story("slot1") && has_story("slot2") && p.list.items[0] == "Slot 1: Empty" &&
                  std::filesystem::exists(dir / "slot1-erased.save"));
        p.press(&OverlayKeySnapshot::escape);
        PSY_CHECK(p.list.title == "HOST A GAME" && p.list.selected_index == 0);
        p.press(&OverlayKeySnapshot::enter);
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1 && p.started[0].coop_save_slot == "none");
    }
    // Advanced sets the slot without starting, and doesn't repeat it in Rules
    Player p(cfg);
    p.open_advanced();
    for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::down);
    const auto row = [&] { return p.list.items[static_cast<std::size_t>(p.list.selected_index)]; };
    PSY_CHECK(row().find("Save Slot: Latest (Slot 2, ") == 0);
    p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(row() == "Save Slot: Slot 1, Empty" && p.menu.choices().coop_save_slot == "slot1");
    for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::left);
    PSY_CHECK(row() == "Save Slot: Don't Save");
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "CHOOSE A SAVE SLOT" && p.list.selected_index == 3);
    for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.empty() && p.list.title == "HOST A GAME / ADVANCED" && row().find("Save Slot: Slot 2, ") == 0);
    std::filesystem::remove_all(dir);
}

// The launcher's Hosting tab and --host start the game with a setup: it hosts with no stop at the menu
void test_hosting_setup() {
    const auto dir = std::filesystem::temp_directory_path() / "psycoop_hosting_menu_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string saved = (dir / "hosting.json").string();
    const std::string given = (dir / "given.json").string();
    const auto write = [](const std::string& path, const std::string& text) { std::ofstream(path) << text; };
    const std::string head = "{\"format\": \"brain-tumbler-hosting\", \"version\": 1, ";

    CoopConfig cfg = base_config(27973);
    cfg.relay_host = "127.0.0.1";
    cfg.hosting_file = given;
    write(given, head + "\"game_mode\": \"hot_potato\", \"start_level\": \"CASA\", \"who_can_join\": \"network\", "
                        "\"password\": \"pw\", \"rules\": {\"gravity_pct\": 60, \"nonsense\": 1}}");
    {
        Player p(cfg, 1, "", "", saved);
        p.frames(3);
        PSY_CHECK(p.started.size() == 1 && p.net.role() == NetworkRole::Host);
        PSY_CHECK(p.started[0].mode == "host" && p.started[0].gamemode == "hot_potato" && p.started[0].start_level == "CASA" &&
                  p.started[0].gravity_pct == 60 && p.started[0].lobby_password == "pw" && p.started[0].room_code.empty());
        PSY_CHECK(std::any_of(p.game.hud.begin(), p.game.hud.end(),
                              [](const std::string& m) { return m.find("nonsense") != std::string::npos; }));
    }
    // One that can't be read hosts nothing and says so
    write(given, "{\"game_mode\": \"hot_potato\"}");
    {
        Player p(cfg, 1, "", "", saved);
        p.frames(3);
        PSY_CHECK(p.started.empty() && !p.menu.is_open() && !p.game.hud.empty());
    }
    // The menu's own choices are kept in the same file, without the password, and win over the older one
    cfg.hosting_file.clear();
    {
        Player p(cfg, 1, "", "", saved);
        p.open_advanced();
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::right);
    }
    {
        std::ifstream in(saved);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        PSY_CHECK(text.find("\"game_mode\": \"hide_and_seek\"") != std::string::npos && text.find("\"password\"") == std::string::npos);
        Player p(cfg, 1, "", "", saved);
        PSY_CHECK(p.menu.choices().gamemode == "hide_and_seek" && p.started.empty());
    }
    // The launcher's password is used to host, and changing settings afterwards doesn't save it
#ifndef _WIN32
    write(given, head + "\"who_can_join\": \"network\"}");
    const std::string settings = (dir / "menu.ini").string();
    cfg.hosting_file = given;
    setenv("BRAIN_TUMBLER_HOST_PASSWORD", "CANARY-7731", 1);
    {
        Player p(cfg, 1, settings, "", saved);
        p.frames(3);
        PSY_CHECK(p.started.size() == 1 && p.started[0].lobby_password == "CANARY-7731");
        p.net.stop();
        p.game.run("new_level(1)");
        p.frames(5);
        p.open_advanced();
        PSY_CHECK(p.list.title == "HOST A GAME / ADVANCED");
        for (int i = 0; i < 10; ++i) {
            p.press(&OverlayKeySnapshot::right);
            p.press(&OverlayKeySnapshot::down);
        }
    }
    unsetenv("BRAIN_TUMBLER_HOST_PASSWORD");
    for (const std::string& path : {saved, settings}) {
        std::ifstream in(path);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        PSY_CHECK(!text.empty() && text.find("CANARY") == std::string::npos);
    }
#endif
    std::filesystem::remove_all(dir);
}

void test_boss_rush_start() {
    CoopConfig cfg = base_config(27961);
    cfg.gamemode = "boss_rush";
    cfg.start_level = "CAMA";
    Player p(cfg);
    p.open_advanced();
    PSY_CHECK(std::none_of(p.list.items.begin(), p.list.items.end(),
                           [](const std::string& s) { return s.rfind("Start In", 0) == 0; })); // it picks its own
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.size() == 1 && p.started[0].start_level == "LLLL");
}

void test_no_dedicated_from_menu() {
    CoopConfig cfg = base_config(27963);
    cfg.dedicated_server = true; // the launcher's saved choice, passed by a starter
    cfg.dedicated_host = true;
    Player p(cfg);
    p.open_advanced();
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.size() == 1 && !p.started[0].dedicated_server && !p.started[0].dedicated_host);
}

void test_join_from_invite() {
    CoopConfig cfg = base_config(27966);
    cfg.relay_host = "127.0.0.1";
    cfg.relay_port = 27779;
    cfg.join_invite = "braintumbler://127.0.0.1:27966/CAMP-482";
    Player p(cfg);
    p.frames(5);
    PSY_CHECK(p.started.size() == 1 && p.started[0].mode == "client" && p.started[0].room_code == "CAMP-482" &&
              p.started[0].relay_port == 27966);
    PSY_CHECK(p.list.title == "JOINING");
    PSY_CHECK(p.menu.choices().join_invite.empty()); // joined once, not again after leaving
    p.press(&OverlayKeySnapshot::escape);
    p.frames(5);
    PSY_CHECK(p.started.size() == 1);

    cfg.join_invite = "not an invite!";
    Player q(cfg);
    q.frames(5);
    PSY_CHECK(q.started.empty());
    PSY_CHECK(std::find(q.game.hud.begin(), q.game.hud.end(),
                        "[multiplayer] Couldn't read the invite Brain Tumbler was opened with.") != q.game.hud.end());
}

void test_join_while_running() {
    const auto said = [](const Player& p, const std::string& text) {
        return std::any_of(p.game.hud.begin(), p.game.hud.end(),
                           [&](const std::string& s) { return s.find(text) != std::string::npos; });
    };
    const std::string invite = "braintumbler://127.0.0.1:27967/CAMP-482";

    // On the brain, with a panel open: it closes and the join starts
    Player p(base_config(27968));
    p.open_advanced();
    PSY_CHECK(p.menu.is_open());
    p.menu.request_join(invite);
    p.frames(2);
    PSY_CHECK(p.started.size() == 1 && p.started[0].room_code == "CAMP-482" && p.list.title == "JOINING");
    // The same invite again changes nothing. Another one replaces it.
    p.menu.request_join(invite);
    p.frames(2);
    PSY_CHECK(p.started.size() == 1 && said(p, "already in that room"));
    p.menu.request_join("braintumbler://127.0.0.1:27967/CAMP-483");
    p.frames(2);
    PSY_CHECK(p.started.size() == 2 && p.started[1].room_code == "CAMP-483");
    p.menu.request_join("nonsense!");
    p.frames(2);
    PSY_CHECK(p.started.size() == 2 && said(p, "Couldn't read that invite"));

    // In a level: back to the main menu, then the join. Nothing happens while a level loads.
    Player q(base_config(27969));
    q.open_advanced();
    q.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(q.net.role() == NetworkRole::Host);
    q.game.level.clear();
    q.menu.request_join(invite);
    q.frames(3);
    PSY_CHECK(q.net.role() == NetworkRole::Host && q.started.size() == 1);
    q.game.level = "CASA";
    q.game.warped.clear();
    q.frames(2);
    PSY_CHECK(q.net.role() == NetworkRole::Disconnected && q.game.warped == "STMU" && q.started.size() == 1);
    q.game.level = "STMU";
    q.game.run("new_level(1)");
    q.frames(4);
    PSY_CHECK(q.started.size() == 2 && q.started[1].mode == "client" && q.started[1].room_code == "CAMP-482");

    // A host with someone in the game has to ask twice
    Player host(base_config(27970));
    host.open_advanced();
    host.press(&OverlayKeySnapshot::enter);
    host.game.level = "CASA";
    host.frames(3);
    MenuGame friend_game;
    friend_game.level = "CASA";
    CoopNetworkManager friend_net;
    PSY_CHECK(friend_net.start_client("127.0.0.1", 27970, "Lili"));
    for (int i = 0; i < 300 && !friend_net.is_connected(); ++i) {
        host.frame();
        friend_net.tick(friend_game, 0.06f);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    PSY_CHECK(friend_net.is_connected());
    host.menu.request_join(invite);
    host.frames(2);
    PSY_CHECK(host.net.role() == NetworkRole::Host && said(host, "Press Join again"));
    // The same click arriving through a starter too isn't a second press, in either order
    host.menu.request_join(invite, true);
    host.frames(2);
    PSY_CHECK(host.net.role() == NetworkRole::Host);
    const std::string other = "braintumbler://127.0.0.1:27967/CAMP-484";
    host.menu.request_join(other, true);
    for (int i = 0; i < 200; ++i) { // Discord's own message can be 12 seconds behind
        host.frame();
        friend_net.tick(friend_game, 0.06f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    PSY_CHECK(friend_net.is_connected());
    host.menu.request_join(other);
    host.frames(2);
    PSY_CHECK(host.net.role() == NetworkRole::Host);
    host.menu.request_join(invite);
    host.frames(2);
    host.menu.request_join(invite, true);
    host.frames(2);
    PSY_CHECK(host.net.role() == NetworkRole::Host);
    host.menu.request_join(invite);
    host.frames(2);
    PSY_CHECK(host.net.role() == NetworkRole::Disconnected);
    friend_net.stop();

    // An invite a second start left: taken once, and an old one is dropped
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_join_request.txt").string();
    const auto leave = [&](const std::string& text) {
        FILE* f = std::fopen(file.c_str(), "wb");
        std::fputs(text.c_str(), f);
        std::fclose(f);
    };
    leave(invite + "\n");
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() - std::chrono::minutes(5));
    PSY_CHECK(take_join_request(file).empty() && !std::filesystem::exists(file));
    // One left while the game was still starting is joined
    leave(invite + "\n");
    CoopConfig menu_cfg = base_config(27971);
    menu_cfg.mode = "menu";
    Player late(base_config(27971));
    late.menu.set_join_request_file(file);
    late.menu.configure(menu_cfg, [&](const CoopConfig& c) { late.started.push_back(c); return false; });
    PSY_CHECK(!std::filesystem::exists(file));
    late.frames(3);
    PSY_CHECK(late.started.size() == 1 && late.started[0].room_code == "CAMP-482");
    // A starter asking whether a game is running gets its answer, and nothing else happens
    leave("braintumbler://menu\n");
    late.frames(20);
    PSY_CHECK(!std::filesystem::exists(file) && late.started.size() == 1 && !said(late, "Couldn't read"));
    Player r(base_config(27972));
    r.menu.set_join_request_file(file);
    leave(invite + "\n");
    r.frames(20);
    PSY_CHECK(!std::filesystem::exists(file) && r.started.size() == 1 && r.started[0].room_code == "CAMP-482");
}

void test_seeker_start_map() {
    CoopConfig cfg = base_config(27965);
    cfg.gamemode = "hide_and_seek";
    Player p(cfg);
    p.open_advanced();
    const auto rules = std::find(p.list.items.begin(), p.list.items.end(), "Rules") - p.list.items.begin();
    for (int i = 0; i < rules; ++i) p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    const auto row = std::find(p.list.items.begin(), p.list.items.end(), "Seeker Start Map") - p.list.items.begin();
    PSY_CHECK(row < static_cast<std::ptrdiff_t>(p.list.items.size()) && p.list.shortcuts[row] == "Campgrounds");
    for (int i = 0; i < row; ++i) p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::right);
    PSY_CHECK(p.list.shortcuts[row] == "GPC & Wilderness");
    p.press(&OverlayKeySnapshot::escape);
    p.press(&OverlayKeySnapshot::up);
    while (p.list.selected_index != 0) p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::enter); // Start Hosting
    PSY_CHECK(p.started.size() == 1 && p.started[0].seeker_start_map == "CAGP");
}

void test_mode_settings() {
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_modeset.ini").string();
    std::remove(file.c_str());
    CoopConfig cfg = base_config(27966);
    cfg.gamemode = "hot_potato";
    const auto open_rules = [](Player& p) {
        p.open_advanced();
        while (p.list.items[static_cast<std::size_t>(p.list.selected_index)] != "Rules") p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
    };
    {
        Player p(cfg, 1, file);
        open_rules(p);
        // Hot Potato's own two, and no other mode's
        PSY_CHECK(p.list.items[0] == "Start a Round" && p.list.items[1] == "Break Between Rounds");
        PSY_CHECK(p.list.items[2] == "First Fuse" && p.list.shortcuts[2] == "15s");
        PSY_CHECK(p.list.items[3] == "Fuse Shrinks Each Wave By" && p.list.shortcuts[3] == "2.5s");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(std::find(p.list.items.begin(), p.list.items.end(), "Beacon Moves Every") == p.list.items.end());
        p.press(&OverlayKeySnapshot::right);
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.list.shortcuts[2] == "16s" && p.list.shortcuts[3] == "3s");
    }
    {
        // Kept for the next launch, and used when hosting
        Player p(cfg, 1, file);
        open_rules(p);
        PSY_CHECK(p.list.shortcuts[2] == "16s" && p.list.shortcuts[3] == "3s");
        p.press(&OverlayKeySnapshot::escape);
        while (p.list.selected_index != 0) p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1 && p.started[0].mode_settings.at("potato_fuse") == 16.0f &&
                  p.started[0].mode_settings.at("potato_shrink") == 3.0f);
    }
    std::remove(file.c_str());
}

void test_private_ip_from_launcher() {
    set_relay_only(true); // the launcher passed BRAIN_TUMBLER_RELAY_ONLY=1
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_private.ini").string();
    {
        FILE* f = std::fopen(file.c_str(), "w");
        std::fputs("name = Raz\n", f); // saved by a version without the option
        std::fclose(f);
    }
    Player p(base_config(27962), 1, file);
    p.open_door(kPlayerDoor);
    for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.items[5] == "Keep My IP Private" && p.list.shortcuts[5] == "ON");
    PSY_CHECK(std::string(std::getenv("BRAIN_TUMBLER_RELAY_ONLY")) == "1");
    set_relay_only(false);
    std::remove(file.c_str());
}

void test_story_world() {
    Player p(base_config(27959));
    p.open_advanced();
    PSY_CHECK(std::find(p.list.items.begin(), p.list.items.end(), "Start In: Campgrounds") == p.list.items.end());
    const auto rules = std::find(p.list.items.begin(), p.list.items.end(), "Rules") - p.list.items.begin();
    for (int i = 0; i < rules; ++i) p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    const auto areas = std::find(p.list.items.begin(), p.list.items.end(), "Unlock All 48 Areas") - p.list.items.begin();
    for (int i = 0; i < areas; ++i) p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.items[2] == "Start In: Campgrounds"); // with every area open, any world can be the start
}

void test_options_and_help() {
    const auto tmp = std::filesystem::temp_directory_path();
    const std::string file = (tmp / "psycoop_test_options.ini").string();
    std::remove(file.c_str());
    CoopConfig cfg = base_config(27960);
    {
        // No PsyNet server from the launcher: the built-in one is used
        Player p(cfg, 1, file, "127.0.0.1:9");
        PSY_CHECK(p.menu.choices().relay_host == "127.0.0.1" && p.menu.choices().relay_port == 9);
        p.open_door(kPlayerDoor);
        PSY_CHECK(p.list.shortcuts[2].empty());
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "OPTIONS" && p.list.subtitle.rfind("Brain Tumbler v", 0) == 0);
        PSY_CHECK(p.list.items[0] == "Psychic Compass Radar" && p.list.shortcuts[0] == "ON");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.shortcuts[0] == "OFF" && !p.menu.choices().show_radar);
        PSY_CHECK(p.list.section_breaks[0] == "SCREEN" && p.list.section_breaks[3] == "DISCORD" && p.list.section_breaks[5] == "NETWORK");

        // UI Scale: 100% is the automatic size, Left and Right step it, Enter goes up
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.items[2] == "UI Scale" && p.list.shortcuts[2] == "100% (Auto)" && p.menu.ui_scale() == 100);
        PSY_CHECK(p.list.footer_hint.find("LEFT/RIGHT CHANGE") != std::string::npos);
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.list.shortcuts[2] == "110%" && p.menu.ui_scale() == 110);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.menu.ui_scale() == 125);
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.menu.ui_scale() == 100);
        for (int i = 0; i < 4; ++i) p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.list.shortcuts[2] == "200%"); // wraps from the smallest to the biggest
        p.press(&OverlayKeySnapshot::left);
        p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.menu.ui_scale() == 150 && p.list.selected_index == 2);

        for (int i = 0; i < 3; ++i) p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.items[5] == "Keep My IP Private");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(std::string(std::getenv("BRAIN_TUMBLER_RELAY_ONLY")) == "1");

        p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.items[6] == "Other Players in This Menu" && p.list.shortcuts[6] == "ON");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.chat.prompt_title == "GAME PORT" && p.chat.input_text == "27960");
        for (int i = 0; i < 5; ++i) p.press(&OverlayKeySnapshot::backspace);
        p.type("80");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.chat.open && p.chat.recent_lines[0].find("1024") != std::string::npos);
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::backspace);
        p.type("28000");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items[7] == "Game Port: 28000" && p.menu.choices().port == 28000);

        p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.items[8] == "PsyNet Server: 127.0.0.1:9 (default)");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "OPTIONS / PSYNET SERVER" && p.list.items.size() == 3 && p.list.selected_index == 1 &&
                  p.list.items[1] == "Usual Server: 127.0.0.1:9  (in use)");
        p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::enter);
        p.type("a:b");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.chat.open && p.chat.recent_lines[0].find("psynet.example.com") != std::string::npos);
        for (int i = 0; i < 3; ++i) p.press(&OverlayKeySnapshot::backspace);
        p.type("psynet.example.com:4000");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.menu.choices().relay_host == "psynet.example.com" && p.menu.choices().relay_port == 4000);
        // It stays in the list, so going back to the usual one and to it again needs no typing
        PSY_CHECK(p.list.items.size() == 4 && p.list.selected_index == 2 && p.list.items[2] == "psynet.example.com:4000  (in use)");
        p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "OPTIONS" && p.list.selected_index == 8 && p.menu.choices().relay_host == "127.0.0.1");
        p.press(&OverlayKeySnapshot::enter);
        // Typing the usual one doesn't list it twice
        p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::enter);
        p.type("127.0.0.1:9");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items.size() == 4 && p.list.selected_index == 1 && p.list.items[1] == "Usual Server: 127.0.0.1:9  (in use)");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "OPTIONS" && p.menu.choices().relay_host == "psynet.example.com");

        PSY_CHECK(p.list.items.size() == 10);

        // Back to Profile, enable the personal cutscene choice, then Help
        p.press(&OverlayKeySnapshot::escape);
        PSY_CHECK(p.list.title == "PROFILE" && p.list.selected_index == 2);
        p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.shortcuts[3] == "OFF");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.shortcuts[3] == "ON" && p.menu.choices().cutscene_character);
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "HELP" && p.list.items.size() == 6 && p.list.items[2] == "Hotkeys");
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "HELP / Hotkeys" && p.list.items[2] == "Chat and commands");
        p.press(&OverlayKeySnapshot::escape);
        PSY_CHECK(p.list.title == "HELP" && p.list.selected_index == 2);
        p.press(&OverlayKeySnapshot::escape);
        PSY_CHECK(p.list.title == "PROFILE" && p.list.selected_index == 4);
    }
    {
        // All of it is there next time
        Player p(cfg, 1, file, "127.0.0.1:9");
        const CoopConfig& c = p.menu.choices();
        PSY_CHECK(c.cutscene_character && !c.show_radar && c.port == 28000 && c.relay_host == "psynet.example.com" && c.relay_port == 4000);
        PSY_CHECK(c.ui_scale == 150 && p.menu.ui_scale() == 150);
        MenuChoices saved;
        PSY_CHECK(load_menu_choices(file, saved) && saved.relay_only);
        // Hosting and joining use the player's server and port
        p.open_advanced();
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1 && p.started[0].port == 28000 && p.started[0].cutscene_character && !p.started[0].show_radar);
    }
    set_relay_only(false);
    std::remove(file.c_str());
}

void test_menu_state() {
    PlayerState at;
    at.position = {-120.4f, 33.6f, 9000.0f};
    at.rotation_deg = {-10.0f, 271.0f, 4.0f};
    at.anim_name = "anims\\dartnew/run.jan#12";
    const std::string text = write_menu_state("lili", at);
    PSY_CHECK(text == "lili,-120,34,9000,-10,271,4,anims:dartnew:run.jan");
    MenuPerson p;
    PSY_CHECK(read_menu_state(text, p) && p.character == "lili" && p.state.anim_name == "anims/dartnew/run.jan");
    PSY_CHECK(p.state.position.x == -120.0f && p.state.rotation_deg.y == 271.0f);
    at.anim_name = "x') quit('";
    PSY_CHECK(write_menu_state("lili", at) == "lili,-120,34,9000,-10,271,4,");
    at.position.x = std::nanf("");
    PSY_CHECK(write_menu_state("lili", at).empty());
    for (const char* bad : {"", "lili", "lili,1,2,3,4,5,6", ",1,2,3,4,5,6,", "lili,1,2,3,4,5,6,a,b", "lili,1,2,3,4,5,nan,",
                            "lili,1,2,3,4,5,999999,", "lili,1,2,3,4,5,6,a'b", "lili,1.5,2,3,4,5,6,"}) {
        PSY_CHECK(!read_menu_state(bad, p));
    }
}

void test_players_in_the_menu() {
    RelayServer relay;
    relay.set_control_rate_limit(100000);
    PSY_CHECK(relay.start(0));
    CoopConfig cfg = base_config(27957);
    cfg.relay_host = "127.0.0.1";
    cfg.relay_port = relay.local_port();
    cfg.player_name = "Raz";
    CoopConfig other = cfg;
    other.player_name = "Lili Z";
    other.character = "lili";
    const std::string file = "test_menu_players.ini";
    std::remove(file.c_str());
    Player a(cfg, 1, file), b(other);
    a.game.local.position = {100.0f, 0.0f, 50.0f};
    b.game.local.position = {400.0f, 10.0f, -20.0f};
    const auto wait_for = [&](auto&& done) {
        for (int i = 0; i < 600 && !done(); ++i) {
            relay.poll_once();
            a.frame();
            b.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        PSY_CHECK(done());
    };
    wait_for([&] { return a.game.crowd.size() == 1 && b.game.crowd.size() == 1; });
    PSY_CHECK(a.game.crowd.begin()->first == 1 && a.game.crowd_names[1] == "Lili Z" && b.game.crowd_names[1] == "Raz");
    PSY_CHECK(a.game.crowd[1].character == CharacterRegistry::find_by_short_name("lili")->id);
    PSY_CHECK(a.game.crowd[1].position.x == 400.0f);
    b.game.local.position.x = 700.0f; // they walk, and glide there
    wait_for([&] { return a.game.crowd[1].position.x > 450.0f; });
    wait_for([&] { return std::fabs(a.game.crowd[1].position.x - 700.0f) < 2.0f; });

    // HIDE ME: Raz still sees Lili, but not the other way around
    a.open_door(kPlayerDoor);
    const auto pick = [&](const std::string& label) {
        for (int i = 0; i < 40 && a.list.items[static_cast<std::size_t>(a.list.selected_index)] != label; ++i) a.press(&OverlayKeySnapshot::down);
        PSY_CHECK(a.list.items[static_cast<std::size_t>(a.list.selected_index)] == label);
    };
    pick("Options");
    a.press(&OverlayKeySnapshot::enter);
    pick("Other Players in This Menu");
    const auto shown = [&] { return a.list.shortcuts[static_cast<std::size_t>(a.list.selected_index)]; };
    PSY_CHECK(shown() == "ON");
    a.press(&OverlayKeySnapshot::left);
    PSY_CHECK(shown() == "HIDE ME");
    wait_for([&] { return b.game.crowd.empty() && a.game.crowd.size() == 1; });
    a.press(&OverlayKeySnapshot::left);
    PSY_CHECK(shown() == "OFF");
    a.frame();
    PSY_CHECK(a.game.crowd.empty());
    {
        Player again(cfg, 1, file);
        again.open_door(kPlayerDoor);
        MenuChoices saved;
        PSY_CHECK(load_menu_choices(file, saved) && saved.menu_players == 0);
    }
    a.press(&OverlayKeySnapshot::right);
    a.press(&OverlayKeySnapshot::right);
    wait_for([&] { return a.game.crowd.size() == 1 && b.game.crowd.size() == 1; });

    // Away and back before the server's address is looked up
    b.game.level = "CAMA";
    b.frame();
    b.game.level = "STMU";
    b.frame();
    b.game.level = "CAMA";
    b.frame();
    b.game.level = "STMU";
    wait_for([&] { return a.game.crowd.size() == 1 && b.game.crowd.size() == 1; });

    // Someone who changes to a character this version doesn't have goes away
    MenuCrowd crowd;
    MenuPerson person;
    person.id = "7";
    person.name = "Lili";
    person.character = "lili";
    a.game.crowd.clear();
    crowd.show({person}, 0.1f, a.game);
    PSY_CHECK(a.game.crowd.size() == 1);
    person.character = "someone_new";
    crowd.show({person}, 0.1f, a.game);
    PSY_CHECK(a.game.crowd.empty());

    // Playing a level takes them out of the menu at once
    b.game.level = "CAMA";
    b.frame();
    wait_for([&] { return a.game.crowd.empty(); });
    std::remove(file.c_str());
}

void test_join_browser() {
    RelayServer relay;
    relay.set_control_rate_limit(100000);
    PSY_CHECK(relay.start(0));
    CoopConfig cfg = base_config(27956);
    cfg.relay_host = "127.0.0.1";
    cfg.relay_port = relay.local_port();
    Player p(cfg);
    const auto wait_for_list = [&](const std::string& subtitle) {
        for (int i = 0; i < 400 && p.list.subtitle.rfind(subtitle, 0) != 0; ++i) {
            relay.poll_once();
            p.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        PSY_CHECK(p.list.subtitle.rfind(subtitle, 0) == 0);
    };

    p.open_door(kJoinDoor);
    PSY_CHECK(p.list.title == "JOIN A GAME / ONLINE");
    PSY_CHECK(p.list.items == (std::vector<std::string>{"Switch to Local Games", "Join by Code", "Search: Everything",
                                                        "Show: All Games", "Sort: Most Players", "Help", "Back"}));
    wait_for_list("No public games right now.");

    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "JOIN A GAME / LOCAL" && p.list.items.front() == "Switch to Online Games");
    LanDiscovery broadcaster;
    PSY_CHECK(broadcaster.open_broadcaster());
    DiscoveredLobby local;
    local.server_name = "Local Camp";
    // A datagram can take a moment to arrive, so send it the way a host does, until it's seen
    for (int i = 0; i < 40 && !(p.list.items.size() == 5 && p.list.items[1] == "Local Camp"); ++i) {
        PSY_CHECK(broadcaster.broadcast_lobby(local, kDefaultDiscoveryPort, "127.0.0.1"));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        p.frames(2);
    }
    PSY_CHECK(p.list.items.size() == 5 && p.list.items[1] == "Local Camp" && p.list.shortcuts[1] == "1/16 PLAYERS");
    // One on another version is marked, and says who has to update
    local.version = 1;
    for (int i = 0; i < 40 && p.list.shortcuts[1] != "OTHER VERSION"; ++i) {
        PSY_CHECK(broadcaster.broadcast_lobby(local, kDefaultDiscoveryPort, "127.0.0.1"));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        p.frames(2);
    }
    PSY_CHECK(p.list.shortcuts[1] == "OTHER VERSION");
    PSY_CHECK(p.list.items[2] == "Join by Code");
    // The cursor stays on a row below the games as they come and go
    for (const char* row : {"Join by Code", "Help", "Back"}) {
        const auto selected = [&] { return p.list.items[static_cast<std::size_t>(p.list.selected_index)]; };
        while (selected() != row) p.press(&OverlayKeySnapshot::down);
        for (int i = 0; i < 400 && p.list.items.size() == 5; ++i) p.frames(1); // the game stops being announced
        PSY_CHECK(p.list.items.size() == 4 && selected() == row);
        for (int i = 0; i < 40 && p.list.items.size() == 4; ++i) {
            PSY_CHECK(broadcaster.broadcast_lobby(local, kDefaultDiscoveryPort, "127.0.0.1"));
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            p.frames(2);
        }
        PSY_CHECK(p.list.items.size() == 5 && selected() == row);
    }
    while (p.list.selected_index != 0) p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.empty() && p.list.subtitle.find("older version") != std::string::npos);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.chat.open && p.chat.prompt_title == "JOIN BY CODE");
    PSY_CHECK(p.chat.input_text.empty());
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "JOIN A GAME / LOCAL" && p.list.items[p.list.selected_index] == "Join by Code");
    for (const char* other : {"my secret note", "someone@example.com", "CAMP"}) {
        p.menu.set_clipboard_reader([other] { return std::string(other); });
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.chat.input_text.empty());
        p.press(&OverlayKeySnapshot::escape);
    }
    p.menu.set_clipboard_reader([] { return std::string("CAMP-9@psynet.example.com:27779#ABCDEFGHJKMNPQRS\r\n"); });
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.chat.input_text == "CAMP-9@psynet.example.com:27779#ABCDEFGHJKMNPQRS");
    p.press(&OverlayKeySnapshot::escape);

    while (p.list.selected_index != 0) p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::enter);
    wait_for_list("No public games right now.");
    p.press(&OverlayKeySnapshot::up); // Select Back while waiting for the next refresh.

    UdpTransport host;
    PSY_CHECK(host.bind(0));
    const auto register_room = [&](const std::string& code, const std::string& public_flag, const std::string& name,
                                   unsigned version = kProtocolVersion) {
        const std::string msg = "PSYRELAY1|REGISTER3|" + code + "|2|8|coop|CAMA|Raz|" + public_flag +
                                "|0|" + name + "|psychonauts|" + std::to_string(version);
        PSY_CHECK(host.send_to({"127.0.0.1", cfg.relay_port}, {msg.begin(), msg.end()}));
        relay.poll_once();
    };
    register_room("CAMP-482", "1", "Online Camp");
    register_room("CAMP-483", "0", "Private Camp");
    const std::string host_ping = "PSYRELAY1|HOST_PING|CAMP-482|300";
    PSY_CHECK(host.send_to({"127.0.0.1", cfg.relay_port}, {host_ping.begin(), host_ping.end()}));
    relay.poll_once();

    wait_for_list("Public games on PsyNet");
    PSY_CHECK(p.list.items.size() == 8 && p.list.items[1].rfind("Online Camp - Co-op Campaign, Campgrounds, 3", 0) == 0 &&
              p.list.items[1].ends_with(" ms") &&
              p.list.shortcuts[1] == "2/8 PLAYERS");
    // Right after the switch, with lines around the games and before Help
    PSY_CHECK(p.list.items[0] == "Switch to Local Games" && p.list.items[2] == "Join by Code");
    PSY_CHECK(p.list.section_breaks == (std::vector<std::string>{"", "GAMES", "-", "", "", "", "-", ""}));
    PSY_CHECK(p.list.items[p.list.selected_index] == "Back");
    p.press(&OverlayKeySnapshot::up);
    // Help comes back to this list
    PSY_CHECK(p.list.items[p.list.selected_index] == "Help");
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.list.title == "HELP" && p.list.items[4] == "What Each Mode Is");
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.list.title == "JOIN A GAME / ONLINE" && p.list.items[p.list.selected_index] == "Help");
    while (p.list.selected_index != 0) p.press(&OverlayKeySnapshot::up);
    p.press(&OverlayKeySnapshot::down); // the first game is one press away
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.size() == 1 && p.started[0].room_code == "CAMP-482" &&
              p.started[0].relay_host == cfg.relay_host && p.started[0].relay_port == cfg.relay_port);
    PSY_CHECK(p.net.role() == NetworkRole::Client && p.list.title == "JOINING");
    p.press(&OverlayKeySnapshot::escape);
    p.frames(4);
    p.open_door(kJoinDoor);
    PSY_CHECK(p.list.title == "JOIN A GAME / ONLINE");

    // A room on a newer version can't be joined, and says so
    register_room("CAMP-484", "1", "Newer Camp", kProtocolVersion + 1);
    const auto newer = [&] {
        for (std::size_t i = 0; i < p.list.items.size(); ++i) {
            if (p.list.items[i].rfind("Newer Camp", 0) == 0) return static_cast<int>(i);
        }
        return -1;
    };
    for (int i = 0; i < 600 && newer() < 0; ++i) {
        relay.poll_once();
        p.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PSY_CHECK(newer() > 0 && p.list.shortcuts[static_cast<std::size_t>(newer())] == "OTHER VERSION");
    for (int i = 0; i < 20 && p.list.selected_index != newer(); ++i) p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.started.size() == 1 && p.list.subtitle.find("needs a newer version") != std::string::npos);
}

// Favorite rooms come first, are marked, and stay after a restart with the rooms played in before
// A mod's mode is picked in Host like the built-in ones, and one that's gone is forgotten
void test_mod_modes() {
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_mod_modes.ini").string();
    std::remove(file.c_str());
    const CoopConfig cfg = base_config(27967);
    {
        Player p(cfg, 1, file);
        p.menu.set_mod_modes({{"mod_coin_rush", "Coin Rush", "First to 100 points wins."}});
        p.open_advanced();
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items.size() == GameModeManager::builtin_modes().size() + 1);
        PSY_CHECK(p.list.items.back() == "Coin Rush" && p.list.shortcuts.back() == "MOD");
        for (int i = 0; i < 20 && p.list.items[static_cast<std::size_t>(p.list.selected_index)] != "Coin Rush"; ++i) {
            p.press(&OverlayKeySnapshot::down);
        }
        PSY_CHECK(p.list.subtitle == "First to 100 points wins.");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items[1] == "Game Mode: Coin Rush" && p.list.items[2].rfind("Start In", 0) == 0);
        p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1 && p.started[0].gamemode == "mod_coin_rush");
    }
    MenuChoices saved;
    PSY_CHECK(load_menu_choices(file, saved) && saved.gamemode == "mod_coin_rush");
    Player p(cfg, 1, file);   // without the mod
    PSY_CHECK(p.menu.choices().gamemode == cfg.gamemode);
    std::remove(file.c_str());
}

void test_saved_rooms() {
    RelayServer relay;
    PSY_CHECK(relay.start(0));
    CoopConfig cfg = base_config(27966);
    cfg.relay_host = "127.0.0.1";
    cfg.relay_port = relay.local_port();
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_saved_rooms.ini").string();
    std::remove(file.c_str());
    MenuChoices before;
    before.recent_rooms = {"OLD-CAMP@127.0.0.1:" + std::to_string(cfg.relay_port) + " Old Camp", "FAR-1@psynet.example.com:4000 Far",
                           "not a room", "CAMP-5 Nowhere"};
    PSY_CHECK(save_menu_choices(file, before));
    UdpTransport host;
    PSY_CHECK(host.bind(0));
    const auto room = [&](const std::string& code, int players, const std::string& name) {
        const std::string msg = "PSYRELAY1|REGISTER3|" + code + "|" + std::to_string(players) +
                                "|8|coop|CAMA|Raz|1|0|" + name + "|psychonauts|" + std::to_string(kProtocolVersion);
        PSY_CHECK(host.send_to({"127.0.0.1", cfg.relay_port}, {msg.begin(), msg.end()}));
        relay.poll_once();
    };
    room("BIG-1", 6, "Big Room");
    room("SMALL-1", 1, "Small Room");
    {
        Player p(cfg, 1, file);
        p.open_door(kJoinDoor);
        for (int i = 0; i < 400 && p.list.items.size() < 10; ++i) {
            relay.poll_once();
            p.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        PSY_CHECK(p.list.items.size() == 10 && p.list.items[5] == "Favorite and Recent Rooms");
        PSY_CHECK(p.list.items[1].rfind("Big Room", 0) == 0 && p.list.items[2].rfind("Small Room", 0) == 0);
        PSY_CHECK(p.list.subtitle.find("Server ping ") != std::string::npos);
        // F on a room moves it to the top, and the cursor goes with it
        PSY_CHECK(p.list.footer_hint.find("F FAVORITE") == std::string::npos);
        for (int i = 0; i < 2; ++i) p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.footer_hint.find("F FAVORITE") != std::string::npos);
        p.type("f");
        PSY_CHECK(p.list.items[1].rfind("* Small Room", 0) == 0 && p.list.selected_index == 1);
        // Left and Right stay on the games
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(p.list.selected_index == 2);
        p.press(&OverlayKeySnapshot::left);
        PSY_CHECK(p.list.selected_index == 1);

        for (int i = 0; i < 4; ++i) p.press(&OverlayKeySnapshot::down);
        PSY_CHECK(p.list.footer_hint.find("F FAVORITE") == std::string::npos);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.title == "JOIN A GAME / FAVORITE AND RECENT" && p.list.items.size() == 4);
        PSY_CHECK(p.list.items[0] == "* Small Room  (SMALL-1)" && p.list.shortcuts[0] == "1/8 PLAYERS");
        PSY_CHECK(p.list.items[1] == "Old Camp  (OLD-CAMP)" && p.list.shortcuts[1] == "NOT LISTED");
        PSY_CHECK(p.list.items[2] == "Far  (FAR-1)" && p.list.shortcuts[2] == "OTHER SERVER");
    }
    {
        Player p(cfg, 1, file);
        p.open_door(kJoinDoor);
        while (p.list.items[p.list.selected_index] != "Favorite and Recent Rooms") p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items[0] == "* Small Room  (SMALL-1)" && p.list.items.size() == 4);
        // A room on another server joins through that server
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::down);
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.started.size() == 1 && p.started[0].room_code == "FAR-1" && p.started[0].relay_port == 4000);
    }
    std::remove(file.c_str());
}

void test_room_codes() {
    PSY_CHECK(clean_room_code(" camp-raz ") == "CAMP-RAZ" && clean_room_code("TEAM_1") == "TEAM_1");
    for (const char* bad : {"", "abc", "1234", "PSY-0102-0304-0506", "a.b.c", "camp raz", "camp@home", "localhost"}) {
        PSY_CHECK(!clean_room_code(bad));
    }
}

// A controller types with the keyboard on screen. A real keyboard still works beside it.
void test_screen_keyboard() {
    ScreenKeyboard k;
    PSY_CHECK(k.lines().size() == 6 && k.lines()[1].rfind("[q]", 0) == 0);
    std::string typed;
    const auto push = [&](std::uint32_t button) {
        const auto out = k.tick(button, 0, 0.05f);
        k.tick(0, button, 0.05f);
        if (out.typed) typed.push_back(out.typed);
        return out;
    };
    push(kPadA);
    push(kPadRight);
    push(kPadA);
    push(kPadY);
    PSY_CHECK(typed == "qw " && push(kPadX).erase);
    push(kPadUp);
    push(kPadUp); // wraps to the bottom, on Shift
    PSY_CHECK(k.lines()[5].rfind("[SHIFT]", 0) == 0);
    push(kPadA);
    push(kPadLeft);
    PSY_CHECK(k.lines()[5].find("[DONE]") != std::string::npos && push(kPadA).done);
    push(kPadUp);
    PSY_CHECK(k.lines()[4].find('[') != std::string::npos && k.lines()[1].find('Q') != std::string::npos);
    k.reset();
    // Held, a direction repeats after a moment
    k.tick(kPadRight, 0, 0.05f);
    for (int i = 0; i < 12; ++i) k.tick(kPadRight, kPadRight, 0.05f);
    PSY_CHECK(k.lines()[1].find("[r]") == std::string::npos && k.lines()[1].find("[w]") == std::string::npos);

    Player p(base_config(27967));
    const auto pad = [&](std::uint32_t buttons) {
        OverlayKeySnapshot keys;
        keys.pad = buttons;
        p.frame(keys);
        p.frame();
    };
    p.open_door(kPlayerDoor);
    pad(kPadDown);
    pad(kPadA);
    PSY_CHECK(p.chat.open && p.chat.prompt_title == "YOUR NAME" && p.chat.recent_lines.size() == 7 &&
              p.chat.hint_line == ScreenKeyboard::kHint);
    pad(kPadX);
    pad(kPadA);
    PSY_CHECK(p.chat.open && p.chat.input_text == "Raq");
    pad(kPadUp);
    pad(kPadUp);
    pad(kPadLeft);
    pad(kPadA);
    PSY_CHECK(!p.chat.open && p.menu.choices().player_name == "Raq");
}

// A mode or world this version doesn't know still shows, by the room's own word for it
void test_room_label() {
    OnlineLobby room;
    room.name = "Future Fun";
    room.mode = "zero_gravity";
    room.level = "ZZZZ";
    PSY_CHECK(BrainMenu::room_label(room) == "Future Fun - zero_gravity, ZZZZ");
    room.mode = "hot_potato";
    room.level = "CAMA";
    room.has_password = true;
    PSY_CHECK(BrainMenu::room_label(room) == "Future Fun - Psychic Hot Potato, Campgrounds  (password)");
    room.mode.clear();
    room.level.clear();
    room.has_password = false;
    PSY_CHECK(BrainMenu::room_label(room) == "Future Fun");
}

void test_online_filter() {
    RelayServer relay;
    PSY_CHECK(relay.start(0));
    CoopConfig cfg = base_config(27964);
    cfg.relay_host = "127.0.0.1";
    cfg.relay_port = relay.local_port();
    const std::string file = (std::filesystem::temp_directory_path() / "psycoop_test_online_filter.ini").string();
    std::remove(file.c_str());
    UdpTransport host;
    PSY_CHECK(host.bind(0));
    const auto room = [&](const std::string& code, int players, const std::string& mode, const std::string& level,
                          const std::string& password, const std::string& name) {
        const std::string msg = "PSYRELAY1|REGISTER3|" + code + "|" + std::to_string(players) + "|8|" + mode + "|" + level +
                                "|Raz|1|" + password + "|" + name + "|psychonauts|" + std::to_string(kProtocolVersion);
        PSY_CHECK(host.send_to({"127.0.0.1", cfg.relay_port}, {msg.begin(), msg.end()}));
        relay.poll_once();
    };
    room("CAMP-101", 2, "coop", "CAMA", "0", "Camp Friends");
    room("MILK-202", 8, "hide_and_seek", "MMI1", "0", "Full Milkman");
    room("LOCK-303", 5, "hot_potato", "CAMA", "1", "Locked Room");
    {
        // Changing the server while its rooms are loading doesn't show them as the new server's.
        Player p(cfg);
        p.open_door(kJoinDoor);   // asks, and gets no answer yet
        PSY_CHECK(p.list.items.size() == 7);
        p.press(&OverlayKeySnapshot::escape);
        p.frames(4);
        p.open_door(kPlayerDoor);
        const auto go_to = [&](const std::string& item) {
            PSY_CHECK(!p.list.items.empty());
            for (int i = 0; i < 20 && p.list.items[static_cast<std::size_t>(p.list.selected_index)].rfind(item, 0) != 0; ++i) {
                p.press(&OverlayKeySnapshot::down);
            }
            PSY_CHECK(p.list.items[static_cast<std::size_t>(p.list.selected_index)].rfind(item, 0) == 0);
            p.press(&OverlayKeySnapshot::enter);
        };
        go_to("Options");
        go_to("PsyNet Server");
        p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::enter);
        p.type("127.0.0.1:9");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.menu.choices().relay_port == 9);
        for (int i = 0; i < 40; ++i) {   // the old server answers now
            relay.poll_once();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        for (int i = 0; i < 3; ++i) p.press(&OverlayKeySnapshot::escape);
        p.frames(4);
        p.open_door(kJoinDoor);
        for (int i = 0; i < 40; ++i) {
            p.frame();
            PSY_CHECK(p.list.title == "JOIN A GAME / ONLINE" && p.list.items.size() == 7);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    {
        Player p(cfg, 1, file);
        p.open_door(kJoinDoor);
        for (int i = 0; i < 400 && p.list.items.size() < 10; ++i) {
            relay.poll_once();
            p.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        PSY_CHECK(p.list.items.size() == 10);
        // Most players first
        PSY_CHECK(p.list.items[1].rfind("Full Milkman - Hide & Seek, Milkman Conspiracy", 0) == 0);
        PSY_CHECK(p.list.shortcuts[1] == "FULL");
        PSY_CHECK(p.list.items[2] == "Locked Room - Psychic Hot Potato, Campgrounds  (password)");
        PSY_CHECK(p.list.items[3].rfind("Camp Friends", 0) == 0);

        const auto selected = [&] { return p.list.items[static_cast<std::size_t>(p.list.selected_index)]; };
        for (int i = 0; i < 6; ++i) p.press(&OverlayKeySnapshot::down); // Show
        p.press(&OverlayKeySnapshot::right); // the cursor stays on Show as games above it go
        PSY_CHECK(selected() == "Show: Has Room" && p.list.items.size() == 9);
        PSY_CHECK(p.list.subtitle.rfind("Showing 2 of 3 public games", 0) == 0);
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(selected() == "Show: Has Room, No Password" && p.list.items.size() == 8);
        PSY_CHECK(p.list.items[1].rfind("Camp Friends", 0) == 0);
        p.press(&OverlayKeySnapshot::right);
        PSY_CHECK(selected() == "Show: All Games" && p.list.items.size() == 10);

        p.press(&OverlayKeySnapshot::down); // Sort
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(selected() == "Sort: Name" && p.list.items[1].rfind("Camp Friends", 0) == 0);

        p.press(&OverlayKeySnapshot::up);
        p.press(&OverlayKeySnapshot::up); // Search
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.chat.open && p.chat.prompt_title == "SEARCH GAMES");
        p.type("milkman");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(selected() == "Search: milkman" && p.list.items.size() == 8);
        PSY_CHECK(p.list.items[1].rfind("Full Milkman", 0) == 0);
        p.press(&OverlayKeySnapshot::enter); // every room's host is Raz, so a host search finds all three
        for (int i = 0; i < 7; ++i) p.press(&OverlayKeySnapshot::backspace);
        p.type("raz");
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(selected() == "Search: raz" && p.list.items.size() == 10);
        p.press(&OverlayKeySnapshot::enter);
        p.type("zzz"); // "razzzz" matches nothing
        p.press(&OverlayKeySnapshot::enter);
        PSY_CHECK(p.list.items.size() == 7 && p.list.subtitle.rfind("No games match. Change Search or Show to see all 3.", 0) == 0);
    }
    {
        Player p(cfg, 1, file); // Show and Sort are saved, Search isn't
        p.open_door(kJoinDoor);
        PSY_CHECK(p.list.items[2] == "Search: Everything" && p.list.items[4] == "Sort: Name");
    }
    std::remove(file.c_str());
}

// Joining while the host is still in the menu, or in the opening movie: wait on the brain, where Esc works
void test_join_before_host_plays() {
    Player host(base_config(27957));
    host.net.configure_story_wait(true);
    host.open_advanced();
    host.press(&OverlayKeySnapshot::enter);
    CoopConfig cfg = base_config(27957);
    const auto both = [&](Player& guest, int n) {
        for (int i = 0; i < n; ++i) {
            host.frame();
            guest.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    const auto join = [&](Player& guest) {
        guest.open_door(kJoinDoor);
        guest.press(&OverlayKeySnapshot::down);
        guest.press(&OverlayKeySnapshot::enter);
        guest.type("127.0.0.1:27957");
        guest.press(&OverlayKeySnapshot::enter);
        host.game.level = "STMU";
        both(guest, 100);
        PSY_CHECK(guest.net.is_connected() && guest.list.subtitle == "Waiting for the host to start playing");
        PSY_CHECK(guest.game.warped.empty() && guest.game.get("Global.levelScript.state_name") != "JumpToDoor");
    };
    {
        Player guest(cfg);
        join(guest);
        guest.press(&OverlayKeySnapshot::escape);
        PSY_CHECK(guest.net.role() == NetworkRole::Disconnected);
    }
    Player guest(cfg);
    join(guest);
    host.game.level = "CAMA";
    both(guest, 30);
    PSY_CHECK(guest.game.get("Global.levelScript.state_name") == "JumpToDoor" && guest.game.warped.empty());
    guest.game.run("finish_jump()");
    both(guest, 30);
    PSY_CHECK(guest.game.warped == "CAMA");
}

void test_host_and_join() {
    Player host(base_config(27953));
    host.open_advanced();
    host.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(host.net.role() == NetworkRole::Host && !host.menu.is_open());
    PSY_CHECK(host.game.get("Global.levelScript.state_name") == "JumpToDoor");
    host.frames(20);
    PSY_CHECK(host.game.warped.empty()); // not until he's through the door
    host.game.run("finish_jump()");
    host.frames(3);
    PSY_CHECK(host.game.warped == "CAKC" && host.game.get("picked") == "0");
    host.game.level = "CAMA";
    host.frames(3);

    // A second copy can't use the same port. The panel says so and stays open.
    Player second(base_config(27953));
    second.open_advanced();
    second.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(second.menu.is_open() && second.net.role() == NetworkRole::Disconnected);
    PSY_CHECK(second.list.subtitle.find("27953") != std::string::npos);
    second.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(second.menu.is_open() && second.list.title == "HOST A GAME"); // Esc goes back one panel
    second.press(&OverlayKeySnapshot::escape);
    second.frames(4);

    second.open_door(kJoinDoor);
    second.press(&OverlayKeySnapshot::down);
    second.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(second.chat.open && !second.list.open);
    second.type("nope");
    second.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(second.menu.is_open() && second.chat.recent_lines[0].find("isn't") != std::string::npos);
    for (int i = 0; i < 4; ++i) second.press(&OverlayKeySnapshot::backspace);
    second.type("127.0.0.1:27953");
    PSY_CHECK(second.chat.input_text == "127.0.0.1:27953");
    second.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(second.started.back().mode == "client" && second.started.back().player_name == "Raz");
    for (int i = 0; i < 100 && !second.net.is_connected(); ++i) {
        host.frame();
        second.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PSY_CHECK(second.net.is_connected());
    for (int i = 0; i < 10; ++i) {
        host.frame();
        second.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PSY_CHECK(second.game.get("Global.levelScript.state_name") == "JumpToDoor" && second.game.warped.empty());
    second.game.run("finish_jump()");
    for (int i = 0; i < 60 && second.game.warped.empty(); ++i) {
        host.frame();
        second.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PSY_CHECK(!second.game.warped.empty());

    // The joiner quits to the game's main menu: they leave the session there instead of loading back
    // into it, and the host's game goes on
    second.game.level = second.game.warped;
    for (int i = 0; i < 5; ++i) second.frame();
    PSY_CHECK(second.net.is_connected());
    int game_modes_reset = 0;
    second.menu.set_on_leave_session([&] { ++game_modes_reset; });
    second.game.level = "STMU";
    second.game.warped.clear();
    second.game.run("new_level(1)");
    for (int i = 0; i < 10; ++i) {
        host.frame();
        second.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PSY_CHECK(second.net.role() == NetworkRole::Disconnected && second.game.warped.empty());
    PSY_CHECK(game_modes_reset == 1); // the game modes drop that session's rounds and votes
    PSY_CHECK(std::find(second.game.hud.begin(), second.game.hud.end(),
                        "[multiplayer] Left the multiplayer game at the Main Menu") != second.game.hud.end());
    PSY_CHECK(host.net.role() == NetworkRole::Host);
    second.frames(200); // nothing loads the session again
    PSY_CHECK(second.game.warped.empty() && second.net.role() == NetworkRole::Disconnected);
    second.open_door(kJoinDoor);
    PSY_CHECK(second.list.title == "JOIN A GAME / ONLINE" || second.list.title == "JOIN A GAME / LOCAL");
    second.press(&OverlayKeySnapshot::escape);
    second.frames(4);

    // Leaving goes back to the brain, and the same menu can host again
    host.net.leave_multiplayer(host.game);
    PSY_CHECK(host.game.warped == "STMU");
    host.game.level = "STMU";
    host.game.warped.clear();
    host.game.run("new_level(1)");
    host.frames(4);
    host.open_advanced();
    host.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(host.net.role() == NetworkRole::Host && host.started.size() == 2);
    // If the jump never reports back, the game still loads
    host.frames(180);
    PSY_CHECK(host.game.warped == "CAKC");

    // The host quits to the main menu: their game closes there, and they can host again
    host.game.level = "CAMA";
    host.frames(3);
    host.game.level = "STMU";
    host.game.warped.clear();
    host.game.run("new_level(1)");
    host.frames(4);
    PSY_CHECK(host.net.role() == NetworkRole::Disconnected);
    PSY_CHECK(std::find(host.game.hud.begin(), host.game.hud.end(),
                        "[multiplayer] Closed your multiplayer game at the Main Menu") != host.game.hud.end());
    host.frames(200);
    PSY_CHECK(host.game.warped.empty());
    host.open_advanced();
    PSY_CHECK(host.list.title == "HOST A GAME / ADVANCED");
    host.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(host.net.role() == NetworkRole::Host && host.started.size() == 3);
}

void test_cancel_join() {
    Player p(base_config(27954));
    p.open_door(kJoinDoor);
    p.press(&OverlayKeySnapshot::down);
    p.press(&OverlayKeySnapshot::enter);
    p.type("127.0.0.1:27999"); // nobody there
    p.press(&OverlayKeySnapshot::enter);
    PSY_CHECK(p.net.role() == NetworkRole::Client && p.list.title == "JOINING");
    p.press(&OverlayKeySnapshot::escape);
    PSY_CHECK(p.net.role() == NetworkRole::Disconnected);
    p.frames(4);
    PSY_CHECK(!p.menu.is_open() && !p.list.open && p.game.get("paused") == "0" && p.game.warped.empty());
}

void test_other_modes() {
    CoopNetworkManager net;
    MenuGame game;
    game.run("new_level(1)");
    BrainMenu menu;
    menu.configure(base_config(27955), nullptr); // standby, host and client leave the menu alone
    ChatOverlayState chat;
    QuickMenuOverlayState list;
    for (int i = 0; i < 5; ++i) menu.tick({}, 0.06f, net, game, chat, list);
    PSY_CHECK(!menu.enabled() && !net.world_entry_held());
    PSY_CHECK(game.get("Global.StringTable.Global.GLZZ001TO") == "New Game");
}

} // namespace

// The HUD's size: automatic for the screen, times UI Scale, and never too big to fit
void test_ui_scale() {
    auto near = [](float a, float b) { return std::fabs(a - b) < 0.001f; };
    PSY_CHECK(near(ui_scale_factor(1280, 720, 100), 1.0f));
    PSY_CHECK(near(ui_scale_factor(1920, 1080, 100), 1.5f));
    PSY_CHECK(near(ui_scale_factor(2560, 1440, 100), 2.0f));
    PSY_CHECK(near(ui_scale_factor(3840, 2160, 100), 3.0f));
    PSY_CHECK(near(ui_scale_factor(3840, 2160, 50), 1.5f));
    // Lower resolutions shrink, but not past readable
    PSY_CHECK(near(ui_scale_factor(1024, 576, 100), 0.8f));
    PSY_CHECK(near(ui_scale_factor(640, 480, 100), 0.75f));
    // Big settings stop where the menu would no longer fit
    PSY_CHECK(near(ui_scale_factor(1280, 720, 200), 720.0f / 420.0f));
    PSY_CHECK(near(ui_scale_factor(1920, 1080, 200), 1080.0f / 420.0f));
    PSY_CHECK(ui_scale_factor(3440, 1440, 200) <= 1440.0f / 420.0f + 0.001f); // x87 floats round differently
    PSY_CHECK(near(ui_scale_factor(1280, 1440, 100), 2.0f)); // a tall, narrow window is held by its width
    PSY_CHECK(ui_scale_factor(320, 200, 100) <= 200.0f / 420.0f + 0.001f); // a tiny window still fits the menu
    // Anything that isn't a choice is the automatic size
    PSY_CHECK(valid_ui_scale(0) == 100 && valid_ui_scale(1000) == 100 && valid_ui_scale(75) == 75);
    PSY_CHECK(near(ui_scale_factor(1920, 1080, 37), 1.5f) && near(ui_scale_factor(0, 0, 100), 1.0f));
    PSY_CHECK(ui_scale_text(100) == "100% (Auto)" && ui_scale_text(125) == "125%");

    // The ini file and the environment can set it too; a value that isn't a choice is ignored
    const std::string ini = (std::filesystem::temp_directory_path() / "psycoop_test_ui_scale.ini").string();
    {
        FILE* f = std::fopen(ini.c_str(), "w");
        std::fputs("ui_scale = 175\n", f);
        std::fclose(f);
        PSY_CHECK(load_coop_config(ini).ui_scale == 175);
        f = std::fopen(ini.c_str(), "w");
        std::fputs("ui_scale = 33\n", f);
        std::fclose(f);
        PSY_CHECK(load_coop_config(ini).ui_scale == 100);
    }
    std::remove(ini.c_str());
}

#ifdef __linux__
// Copying runs on the game's thread, so a clipboard tool that hangs must not stop the game
void test_copy_time_limit() {
    const auto dir = std::filesystem::temp_directory_path() / "brain-tumbler-multiplayer-clipboard-test";
    std::filesystem::create_directories(dir);
    const auto tool = dir / "wl-copy";
    const auto write_tool = [&](const std::string& body) {
        std::ofstream(tool) << "#!/bin/sh\n" << body << "\n";
        std::filesystem::permissions(tool, std::filesystem::perms::owner_all);
    };
    const std::string old_path = std::getenv("PATH") ? std::getenv("PATH") : "";
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    const std::string old_wayland = wayland ? wayland : "";
    setenv("PATH", (dir.string() + ":" + old_path).c_str(), 1);
    setenv("WAYLAND_DISPLAY", "psycoop-test", 1);
    const auto seconds = [](bool expect) {
        const auto start = std::chrono::steady_clock::now();
        PSY_CHECK(copy_to_clipboard("CAMP-482@psynet.example.com:4000") == expect);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };

    // Keeps a copy of itself running to own the clipboard, as the real one does
    write_tool("cat > '" + (dir / "got").string() + "'; (sleep 5) & exit 0");
    PSY_CHECK(seconds(true) < 3.0);
    std::string got;
    std::ifstream in(dir / "got");
    std::getline(in, got);
    PSY_CHECK(got == "CAMP-482@psynet.example.com:4000");
    write_tool("cat > /dev/null; exec sleep 20");
    PSY_CHECK(seconds(false) < 8.0);

    setenv("PATH", old_path.c_str(), 1);
    if (wayland) setenv("WAYLAND_DISPLAY", old_wayland.c_str(), 1);
    else unsetenv("WAYLAND_DISPLAY");
}
#endif

int main() {
    // Never the saves of whoever runs this
    const std::string saves = (std::filesystem::temp_directory_path() / "psycoop_brain_menu_saves").string();
    std::filesystem::remove_all(saves);
#ifdef _WIN32
    _putenv_s("BRAIN_TUMBLER_SAVES_DIR", saves.c_str());
#else
    setenv("BRAIN_TUMBLER_SAVES_DIR", saves.c_str(), 1);
#endif
#ifdef __linux__
    test_copy_time_limit();
#endif
    test_join_text();
    test_invite_with_password();
    test_doors();
    test_held_key_and_player();
    test_online_choices();
    test_host_settings();
    test_mode_and_world_pickers();
    test_story_world();
    test_simple_hosting();
    test_save_slots();
    test_hosting_setup();
    test_boss_rush_start();
    test_hangout_is_the_default();
    test_hangout_rules_at_start();
    test_character_during_jump();
    test_private_ip_from_launcher();
    test_join_from_invite();
    test_join_while_running();
    test_seeker_start_map();
    test_mode_settings();
    test_no_dedicated_from_menu();
    test_options_and_help();
    test_ui_scale();
    test_menu_state();
    test_players_in_the_menu();
    test_join_browser();
    test_room_label();
    test_online_filter();
    test_mod_modes();
    test_saved_rooms();
    test_room_codes();
    test_screen_keyboard();
    test_join_before_host_plays();
    test_host_and_join();
    test_cancel_join();
    test_other_modes();
    std::cout << "test_brain_menu: all passed\n";
    return 0;
}
