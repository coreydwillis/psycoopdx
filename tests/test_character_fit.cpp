// Playable characters stand on the ground and fit on the screen: size and height of the model.

#include "adapter/lua_bridge_script.h"

extern "C" {
#include "lauxlib.h"
#include "lualib.h"
}

#include <cstdlib>
#include <iostream>
#include <string>

#define PSY_CHECK(cond)                                                                          \
    do {                                                                                         \
        if (!(cond)) {                                                                           \
            std::cerr << "CHECK FAILED (" << __FILE__ << ":" << __LINE__ << "): " #cond "\n";     \
            std::abort();                                                                        \
        }                                                                                        \
    } while (false)

using namespace psycoop;

namespace {

std::string all_helpers() {
    std::string lua;
    for (const char* chunk : kSharedLuaHelperChunks) lua += chunk;
    return lua;
}

void run(const std::string& script) {
    lua_State* L = luaL_newstate();
    luaL_requiref(L, "_G", luaopen_base, 1);
    lua_pop(L, 1);
    const bool ok = luaL_dostring(L, script.c_str()) == LUA_OK;
    if (!ok) std::cerr << lua_tostring(L, -1) << "\n";
    PSY_CHECK(ok);
    lua_close(L);
}

void test_remote_power_particles() {
    const std::string lua = kSharedLuaHelperChunk3b;
    const auto bits = lua.find("function __psycoop_has_bit");
    const auto items = lua.find("function __psycoop_install_item_hooks");
    const auto particles = lua.find("function __psycoop_fx_ready");
    PSY_CHECK(bits < items && items < particles && particles != std::string::npos);
    run(R"(
        function floor(x) return x // 1 end
        __psycoop_fx_p_cd, __psycoop_fx_slam, __psycoop_fx_djump = {}, {}, {}
        __psycoop_fx_duster, __psycoop_fx_duster_ticks = {}, {}
        local bursts = {}
        function __psycoop_burst_fx(name)
            bursts[name] = (bursts[name] or 0) + 1
        end
    )" + lua.substr(bits, items - bits) + lua.substr(particles) + R"(
        local function tick(key, flags, seq)
            __psycoop_level_age = (__psycoop_level_age or 0) + 1
            __psycoop_sync_actor_particles(key, {}, 0, 0, 0, 0, 0, 0, "", seq or "", flags)
        end
        -- A held or stale network flag must never keep spawning rings under a player.
        for _, flag in ipairs({0, 4, 16, 32, 52, 0}) do
            for i = 1, 120 do tick("p1", flag) end
        end
        assert(next(bursts) == nil, "unexpected sustained power particles")
        for i = 1, 60 do tick("p1", 512) end
        assert(bursts["Global.Effects.PsiBallRingsBounceFX"] == 1)
        tick("p2", 512)
        tick("p1", 0)
        tick("p1", 512)
        assert(bursts["Global.Effects.BallPopFX"] == 3)
        -- Consecutive double jumps with distinct action sequence suffixes fire even without an intervening zero flag.
        tick("p3", 512, "10")
        tick("p3", 512, "10")
        tick("p3", 512, "11")
        assert(bursts["Global.Effects.PsiBallRingsBounceFX"] == 5)
        assert(bursts["Global.Effects.BallPopFX"] == 5)
        assert(bursts["Global.Effects.PsiBallRingsFX"] == nil)
    )");
}

void test_scale_and_lift() {
    const std::string lua = all_helpers();
    const auto begin = lua.find("function __psycoop_scale_entity");
    const auto end = lua.find("function __psycoop_set_player_scale");
    const auto size = lua.find("function PsyCoopTweakSize");
    const auto size_end = lua.find("function PsyCoopTweakPlayer");
    PSY_CHECK(size != std::string::npos && size_end != std::string::npos && size < size_end);
    PSY_CHECK(begin != std::string::npos && end != std::string::npos && begin < end);
    run(R"(
        local bones, object = 1, 1
        function SetSkeletonScale(e, s) bones = s end
        function SetScale(e, s) object = s end
    )" + lua.substr(size, size_end - size) + lua.substr(begin, end - begin) + R"(
        -- The game multiplies the two sizes, so only one may be set
        __psycoop_scale_entity({}, 0.5)
        assert(bones * object == 0.5)
        SetSkeletonScale = nil
        bones = 1
        __psycoop_scale_entity({}, 0.5)
        assert(bones * object == 0.5)

        local lift = __psycoop_ground_lift
        local sit = "anims/jasper/breathidle.jan"
        local fly = "anims/jasper/flyidle.jan"
        assert(__psycoop_anim_lift[sit] == 166)
        assert(lift("local", "anims/lili/lili_waitcycle.jan", 1) == 0) -- stands on the ground already
        assert(lift("local", nil, nil) == 0)
        assert(lift(1, sit, 0.5) == 83)              -- raised at once when it appears, at its drawn size
        local a = lift(1, fly, 0.5)
        assert(a > 83 and a < 239)                   -- then moves there over a few frames
        for i = 1, 30 do a = lift(1, fly, 0.5) end
        assert(a == 239)
        for i = 1, 30 do a = lift(1, "", 0.5) end
        assert(a == 0)
        __psycoop_player_scale_pct = 50              -- the host's Character Scale
        assert(lift(2, sit, 0.5) == 41.5)
        __psycoop_player_scale_pct = 400
        assert(lift(3, sit, 1) == 166 * 1.75)
    )");
}

void test_both_kinds_are_raised() {
    const std::string lua = all_helpers();
    PSY_CHECK(lua.find("__psycoop_ground_lift(\"local\", __psycoop_local_avatar_anim, __psycoop_local_visual_scale)") != std::string::npos);
    PSY_CHECK(lua.find("__psycoop_ground_lift(id, __psycoop_puppet_anims[id], __psycoop_puppet_visual_scale[id])") != std::string::npos);
    PSY_CHECK(lua.find("SetPosition(puppet, x, y, z)") == std::string::npos);
    PSY_CHECK(lua.find("SetPosition(__psycoop_local_avatar, x, y, z)") == std::string::npos);
}

// The door jump on the brain is a cutscene, but the chosen character stays on screen for it. Other
// cutscenes use Raz unless the player opts in.
void test_visible_during_door_jump() {
    const std::string lua = all_helpers();
    const auto begin = lua.find("local in_cs = (");
    const auto end = lua.find("if SetVelocity then SetVelocity(__psycoop_local_avatar", begin);
    PSY_CHECK(begin != std::string::npos && end != std::string::npos);
    run(R"(
        local seen = {}
        function __psycoop_set_ent_visible(e, on) seen[e] = on end
        local p = "raz"
        __psycoop_local_avatar = "milkman"
        local function frame(level, playing)
            __psycoop_level = level
            Global = {cutsceneScript = {cutscenePlaying = playing}}
            )" + lua.substr(begin, end - begin) + R"(
        end
        frame("STMU", 0)
        assert(seen.milkman == 1 and seen.raz == 0)
        frame("STMU", 1) -- jumping through the door
        assert(seen.milkman == 1 and seen.raz == 0)
        frame("CAMA", 1)
        assert(seen.milkman == 0 and seen.raz == 1)
        __psycoop_cutscene_character = 1
        frame("CAMA", 1)
        assert(seen.milkman == 1 and seen.raz == 0)
        __psycoop_cutscene_character = 0
        frame("CAMA", 0)
        assert(seen.milkman == 1 and seen.raz == 0)
    )");
}

void test_sizes() {
    for (const auto& c : CharacterRegistry::builtins()) {
        PSY_CHECK(c.visual_scale > 0.1f && c.visual_scale <= 6.0f);
        // These only ever sit at a table in Waterloo World, which put them in the floor
        for (const auto* anim : {&c.npc_idle_anim, &c.npc_move_anim, &c.npc_jump_anim, &c.npc_action_anim, &c.npc_hurt_anim, &c.npc_emote_anim})
            PSY_CHECK(anim->find("fred_wwidle") == std::string::npos && anim->find("fred_bonaparte/talkdown") == std::string::npos);
    }
}

} // namespace

int main() {
    test_remote_power_particles();
    test_scale_and_lift();
    test_both_kinds_are_raised();
    test_visible_during_door_jump();
    test_sizes();
    std::cout << "test_character_fit: ok\n";
}
