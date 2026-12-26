#include "adapter/engine_adapter.h"
#include "adapter/lua_bridge_script.h"
#include "adapter/video_skip_filter.h"
#include "core/coop_save_store.h"
#include "mods/character_asset_cache.h"
#include "mods/character_registry.h"
#include "mods/gamemode_manager.h"
#include "mods/world_registry.h"
#include "net/content_filter.h"
#include "net/lan_discovery.h"
#include "net/network_manager.h"
#include "net/psynet.h"
#include "net/relay_server.h"
#include "net/security_utils.h"
#include "net/serializer.h"
#include "net/udp_transport.h"
#include "ui/ingame_overlay_controller.h"

#include <array>
#include <chrono>
#include "net/packet.h"
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <istream>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#define PSY_CHECK(cond)                                                                      \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "SECURITY CHECK FAILED (" << __FILE__ << ":" << __LINE__ << "): " #cond "\n"; \
            std::exit(1);                                                                    \
        }                                                                                    \
    } while (0)

namespace {

using namespace psycoop;

class SecAdapter final : public EngineAdapter {
public:
    std::string level = "CAMA";
    PlayerState state{};
    int warp_count = 0;
    Vec3 last_puppet_pos{};
    int puppet_updates = 0;
    int lua_calls = 0;
    std::vector<std::string> hud_messages;

    bool initialize() override { return true; }
    void shutdown() override {}
    std::string get_current_level_code() const override { return level; }
    PlayerState read_local_player_state() const override { return state; }
    bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
    void update_remote_puppet(std::uint8_t, const PlayerState& s) override {
        last_puppet_pos = s.position;
        ++puppet_updates;
    }
    void despawn_remote_puppet(std::uint8_t) override {}
    void apply_saved_progression(const SavedProgression&) override {}
    void warp_to_level(const std::string& l) override {
        level = l;
        ++warp_count;
    }
    void show_hud_message(const std::string& msg) override { hud_messages.push_back(msg); }
    bool execute_game_lua(const std::string&) override { ++lua_calls; return true; }
};

void send_str(UdpTransport& tx, const Endpoint& to, const std::string& s) {
    tx.send_to(to, std::vector<std::uint8_t>(s.begin(), s.end()));
}

std::string recv_str(UdpTransport& rx, RelayServer& srv) {
    ReceivedDatagram d;
    for (int i = 0; i < 20; ++i) {
        srv.poll_once();
        if (rx.poll_receive(d)) {
            return std::string(reinterpret_cast<const char*>(d.payload.data()), d.payload.size());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return {};
}

// A room as the game registers it
std::string register_msg(const std::string& code, const std::string& fields) {
    return "PSYRELAY1|REGISTER3|" + code + "|" + fields + "|psychonauts|" + std::to_string(kProtocolVersion);
}

// Asks for the rooms, answers the challenge and returns the first reply
std::string list_rooms(UdpTransport& tx, const Endpoint& to, RelayServer& srv) {
    const std::string request = "PSYRELAY1|LIST3|psychonauts";
    const std::string prefix = "PSYRELAY1|LIST_CHALLENGE|";
    send_str(tx, to, request);
    const std::string challenge = recv_str(tx, srv);
    if (challenge.rfind(prefix, 0) != 0) return challenge;
    send_str(tx, to, request + "|" + challenge.substr(prefix.size()));
    return recv_str(tx, srv);
}


} // namespace

int main() {
    using namespace psycoop;

    // 1. Lua string escaping, level code validation, and anim path traversal checks
    {
        const std::string payload = std::string("a'\\b\n\r\t\x01\x7F") + std::string(1, '\0') + "c";
        const std::string escaped = escape_lua_single_quoted_str(payload, 32);
        PSY_CHECK(escaped.find('\'') != std::string::npos);
        PSY_CHECK(escaped.find("\\'") != std::string::npos);
        PSY_CHECK(escaped.find("\\\\") != std::string::npos);
        PSY_CHECK(escaped.find('\0') == std::string::npos);
        PSY_CHECK(escaped.find('\x01') == std::string::npos);
        PSY_CHECK(escaped.find('\n') == std::string::npos);

        PSY_CHECK(is_valid_level_code("CAMA"));
        PSY_CHECK(is_valid_level_code("MMI1"));
        PSY_CHECK(!is_valid_level_code(""));
        PSY_CHECK(!is_valid_level_code("CAMA'); os.execute('id') --"));
        PSY_CHECK(!is_valid_level_code("CAMA/../evil"));
        PSY_CHECK(!is_valid_level_code("TOO_LONG_LEVEL_CODE_12345"));

        PSY_CHECK(normalize_raz_anim_path("listen.jan") == "anims/dartnew/listen.jan");
        PSY_CHECK(normalize_raz_anim_path("../../etc/passwd").empty());
        PSY_CHECK(normalize_raz_anim_path("listen.jan'); bad() --").empty());
        PSY_CHECK(normalize_raz_anim_path(std::string(200, 'a')).empty());
    }

    // 2. PacketReader rejects truncated/oversized payload_size & >1024 strings
    {
        PacketWriter w;
        w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::ChatMessage, 0, 500});
        w.write_u8(1);
        PacketReader r(w.bytes().data(), w.bytes().size());
        (void)r.read_header();
        PSY_CHECK(!r.ok());
    }

    // 3. UDP endpoint spoofing, Host-only WarpCommand, self-only PeerDisconnect & SyncTableDelta, NaN rejection
    {
        SecAdapter host_ad;
        SecAdapter c1_ad;
        SecAdapter c2_ad;
        CoopNetworkManager host;
        CoopNetworkManager c1;
        CoopNetworkManager c2;

        PSY_CHECK(host.start_host(0, "HostRaz"));
        const std::uint16_t host_port = host.local_port();
        PSY_CHECK(c1.start_client("127.0.0.1", host_port, "ClientOne"));
        PSY_CHECK(c2.start_client("127.0.0.1", host_port, "ClientTwo"));

        for (int i = 0; i < 15; ++i) {
            host.tick(host_ad, 0.04f);
            c1.tick(c1_ad, 0.04f);
            c2.tick(c2_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        PSY_CHECK(c1.is_connected() && c2.is_connected());

        // Rogue third-party socket tries to warp Client 1 by impersonating Host (index 0)
        UdpTransport rogue;
        PSY_CHECK(rogue.bind(0));
        const Endpoint c1_ep{"127.0.0.1", c1.local_port()};
        const Endpoint host_ep{"127.0.0.1", host_port};

        {
            PacketWriter w;
            w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::WarpCommand, 0, 0});
            w.write_string("MMI1");
            w.finalize_header();
            rogue.send_to(c1_ep, w.bytes());
            // Also try warping Host directly!
            rogue.send_to(host_ep, w.bytes());
        }

        // Rogue socket spoofs sender_global_index = 1 to try disconnecting Client 2 on Host
        {
            PacketWriter w;
            w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PeerDisconnect, c1.local_global_index(), 0});
            w.write_u8(c2.local_global_index());
            w.finalize_header();
            rogue.send_to(host_ep, w.bytes());
        }

        // Rogue socket tries to mutate GlobalSyncTable on Host
        {
            PacketWriter w;
            w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::SyncTableDelta, c1.local_global_index(), 0});
            w.write_u8(0xFF); // kGlobalSyncTableId
            SyncChange ch;
            ch.key = "gamemode";
            ch.revision = 999;
            ch.value = std::string("hijacked");
            w.write_sync_change(ch);
            w.finalize_header();
            rogue.send_to(host_ep, w.bytes());
        }

        // Client 1 itself tries to send NaN coordinates via its own state (should be rejected on Host)
        const int before_updates = host_ad.puppet_updates;
        c1_ad.state.position = Vec3{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f};

        for (int i = 0; i < 8; ++i) {
            host.tick(host_ad, 0.04f);
            c1.tick(c1_ad, 0.04f);
            c2.tick(c2_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }

        // Neither Client 1 nor Host should have been warped by rogue packet
        PSY_CHECK(c1_ad.level == "CAMA");
        PSY_CHECK(host_ad.level == "CAMA");
        // Client 2 must still be connected on Host
        PSY_CHECK(host.session().network_players()[c2.local_global_index()].connected);
        // GlobalSyncTable must not be hijacked
        auto gm_val = host.session().global_sync_table().get("gamemode");
        PSY_CHECK(!gm_val.has_value() || std::get<std::string>(*gm_val) != "hijacked");
        // Host puppet position must remain finite (not NaN)
        if (host_ad.puppet_updates > before_updates) {
            PSY_CHECK(std::isfinite(host_ad.last_puppet_pos.x));
        }
    }

    // 4. Relay server: room hijack protection & room code validation
    {
        RelayServer relay;
        PSY_CHECK(relay.start(0));
        const Endpoint relay_ep{"127.0.0.1", relay.local_port()};

        UdpTransport owner;
        UdpTransport attacker;
        PSY_CHECK(owner.bind(0));
        PSY_CHECK(attacker.bind(0));

        send_str(owner, relay_ep, register_msg("SAFE-ROOM", "1|16|coop|CAMA|RealHost|1|0|Camp"));
        PSY_CHECK(recv_str(owner, relay).rfind("PSYRELAY1|REGISTERED|SAFE-ROOM|", 0) == 0);

        // Attacker attempts to overwrite SAFE-ROOM from a different UDP endpoint
        send_str(attacker, relay_ep, register_msg("SAFE-ROOM", "1|16|coop|CAMA|EvilHost|1|0|Camp"));
        PSY_CHECK(recv_str(attacker, relay) == "PSYRELAY1|TAKEN|SAFE-ROOM");

        // Invalid room code (path traversal / spaces) is silently ignored
        send_str(attacker, relay_ep, register_msg("../bad room", "1|16|coop|CAMA|Evil|1|0|Camp"));
        relay.poll_once();
        PSY_CHECK(relay.active_room_count() == 1);
    }

    // 5. CharacterRegistry NPC locomotion retargeting metadata sanity
    {
        const auto& lili = CharacterRegistry::find_by_id(CharacterId::Lili);
        PSY_CHECK(lili.npc_move_anim == "anims/lili/psycoop_walk.jan");
        PSY_CHECK(lili.npc_jump_anim == "anims/lili/psycoop_jump.jan");
        const auto& sasha = CharacterRegistry::find_by_id(CharacterId::SashaNein);
        PSY_CHECK(sasha.npc_move_anim == "anims/sasha/psycoop_walk.jan");
        const auto& milla = CharacterRegistry::find_by_id(CharacterId::MillaVodello);
        PSY_CHECK(milla.npc_move_anim == "anims/milla/psycoop_walk.jan");
        const auto& coach = CharacterRegistry::find_by_id(CharacterId::CoachOleander);
        PSY_CHECK(coach.npc_move_anim == "anims/coach/psycoop_walk.jan");
        const auto& bobby = CharacterRegistry::find_by_id(CharacterId::BobbyZilch);
        PSY_CHECK(!bobby.uses_raz_rig);
        PSY_CHECK(bobby.npc_move_anim == "anims/bobby/run.jan");
        const auto& ford = CharacterRegistry::find_by_id(CharacterId::FordCruller);
        PSY_CHECK(ford.npc_move_anim == "anims/janitor/walk_janitor.jan");
        PSY_CHECK(ford.fallback_mesh_path == "characters/janitorhintsystem.plb");
        PSY_CHECK(ford.fallback_idle_anim == "anims/janitor/hint_loop.jan");
        auto has_dialogue_cue = [](const std::string& pipe_list) {
            std::size_t pos = 0;
            while (pos < pipe_list.size()) {
                const std::size_t bar = pipe_list.find('|', pos);
                const std::string tok = (bar == std::string::npos)
                    ? pipe_list.substr(pos)
                    : pipe_list.substr(pos, bar - pos);
                if (tok.size() >= 7 && tok.size() <= 12) {
                    const std::string suf = tok.substr(tok.size() - 2);
                    const bool is_char_suf = (suf == "RA" || suf == "LI" || suf == "DO" || suf == "SA" ||
                                              suf == "MI" || suf == "FO" || suf == "CO" || suf == "BO" || suf == "BZ");
                    const bool has_digit = tok.find_first_of("0123456789") != std::string::npos;
                    if (is_char_suf && has_digit) return true;
                }
                if (bar == std::string::npos) break;
                pos = bar + 1;
            }
            return false;
        };
        for (const auto& c : CharacterRegistry::builtins()) {
            if (!c.npc_idle_anim.empty()) PSY_CHECK(!normalize_raz_anim_path(c.npc_idle_anim).empty());
            if (!c.npc_move_anim.empty()) {
                PSY_CHECK(!normalize_raz_anim_path(c.npc_move_anim).empty());
                // Movement animations must be real walk/run cycles, never floating telekinesis/psi glide
                PSY_CHECK(c.npc_move_anim.find("tk.jan") == std::string::npos);
                PSY_CHECK(c.npc_move_anim.find("psi_move") == std::string::npos);
            }
            if (!c.fallback_idle_anim.empty()) PSY_CHECK(!normalize_raz_anim_path(c.fallback_idle_anim).empty());
            PSY_CHECK(!c.sfx_select.empty() && !c.sfx_jump.empty() && !c.sfx_attack.empty() && !c.sfx_ping.empty());
            // Action cues must stay short non-dialogue SFX so characters never spam overlapping voice lines
            PSY_CHECK(!has_dialogue_cue(c.sfx_jump));
            PSY_CHECK(!has_dialogue_cue(c.sfx_djump));
            PSY_CHECK(!has_dialogue_cue(c.sfx_attack));
            PSY_CHECK(!has_dialogue_cue(c.sfx_land));
            PSY_CHECK(!has_dialogue_cue(c.sfx_hurt));
        }
    }

    // 6. Lua 4.0 cutscene bridge safety invariants (Story Co-op fail-open & Lua 4.0 syntax)
    {
        std::string lua_src;
        for (const char* chunk : kSharedLuaHelperChunks) {
            const std::string part(chunk);
            PSY_CHECK(!part.empty() && part.size() < 32768);
            PSY_CHECK(part.find("if not __psycoop_helpers_loaded then") == std::string::npos);
            lua_src += part;
        }
        PSY_CHECK(lua_src.find("if __psycoop_keep_cutscenes == nil then __psycoop_keep_cutscenes = 1 end") != std::string::npos);
        PSY_CHECK(lua_src.find("function PlayVideo(...)") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_call_exact(__psycoop_orig_playvideo, arg)") != std::string::npos);
        PSY_CHECK(lua_src.find("local function ") == std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_is_gameplay_transition_cs") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_install_cutscene_hooks") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_install_world_event_hooks") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_apply_world_event") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_sync_actor_fx") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_poll_npcs") != std::string::npos);
        // Main Menu return must call ReturnToStartMenu() so Raz never falls through the brain
        PSY_CHECK(lua_src.find("ReturnToStartMenu()") != std::string::npos);
        // Single-channel voice gating & anti-echo deduplication must be present
        PSY_CHECK(lua_src.find("__psycoop_active_voice_snd") != std::string::npos);
        PSY_CHECK(lua_src.find("StopSoundInstance(__psycoop_priority_voice_inst)") != std::string::npos);
        // PlaySoundWithBabble signature is (lineCode, speakerEntity, soundHandle) -- passing snd as arg 2 segfaults!
        PSY_CHECK(lua_src.find("PlaySoundWithBabble(cue, speaker, snd)") != std::string::npos);
        PSY_CHECK(lua_src.find("PlaySoundWithBabble(speaker, snd, cue)") == std::string::npos);
        // Slope/hill vertical delta must not falsely trigger jump animations or jump SFX
        PSY_CHECK(lua_src.find("(dy > 4.5)") == std::string::npos);
        PSY_CHECK(lua_src.find("(dy > 3.5)") == std::string::npos);

        const auto parsed = parse_world_events_wire("S|CA|bDoorOpen|1|1\nGA||BoydsMind||0\nSM|CAMA|Gate01|Open|0\nBAD|line");
        PSY_CHECK(parsed.size() == 3);
        PSY_CHECK(parsed[0].kind == WorldEventKind::SavedVar && parsed[0].scope == "CA" && parsed[0].key == "bDoorOpen" && parsed[0].is_number);
        PSY_CHECK(parsed[1].kind == WorldEventKind::GoalActivate && parsed[1].key == "BoydsMind");
        PSY_CHECK(parsed[2].kind == WorldEventKind::EntityMessage && parsed[2].scope == "CAMA" && parsed[2].key == "Gate01" && parsed[2].value == "Open");
        const std::string lua_cmd = format_apply_world_event_lua(parsed[2]);
        PSY_CHECK(lua_cmd.find("__psycoop_apply_world_event('SM', 'CAMA', 'Gate01', 'Open', 0)") != std::string::npos);
    }

    // 7. Native opening logo & .bik video skip filter invariants
    {
        // Standby mode (not host/client) must NEVER block any video
        PSY_CHECK(!should_skip_bink_video("WorkResource/cutscenes/prerendered/DFLogo.bik", false, true, false));
        // Non-.bik assets must NEVER be blocked
        PSY_CHECK(!should_skip_bink_video("WorkResource/Textures/UI/DFStartupLogo.tga", true, true, false));
        PSY_CHECK(!should_skip_bink_video("WorkResource/Levels/CAMA.ppf", true, true, false));
        PSY_CHECK(!should_skip_bink_video("brain-tumbler.ini", true, true, false));
        // Opening logos MUST be skipped when skip_intro=true in BOTH Open-World AND Story Co-op
        PSY_CHECK(should_skip_bink_video("WorkResource/cutscenes/prerendered/DFLogo.bik", true, true, false));
        PSY_CHECK(should_skip_bink_video("WorkResource/cutscenes/prerendered/DFLogo.bik", true, true, true));
        PSY_CHECK(should_skip_bink_video("workresource\\cutScenes\\prerendered\\dflogo.bik", true, true, true));
        PSY_CHECK(should_skip_bink_video("WorkResource\\cutscenes\\prerendered\\Majesco.bik", true, true, true));
        PSY_CHECK(should_skip_bink_video("Bink.bik", true, true, true));
        // Story .bik cutscenes: skipped in Open-World (keep_cutscenes=false), preserved in Story Co-op (keep_cutscenes=true)
        PSY_CHECK(should_skip_bink_video("WorkResource/cutscenes/prerendered/INTRO.bik", true, true, false));
        PSY_CHECK(should_skip_bink_video("WorkResource/cutscenes/prerendered/CAIO.bik", true, true, false));
        PSY_CHECK(!should_skip_bink_video("WorkResource/cutscenes/prerendered/INTRO.bik", true, true, true));
        PSY_CHECK(!should_skip_bink_video("WorkResource/cutscenes/prerendered/CAIO.bik", true, true, true));
    }

    // 8. SHA-256, salted password hashing, constant-time compare, password-protected lobby & brute-force limit
    {
        PSY_CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        const std::string pw_hash = hash_lobby_password("WhisperingRock!99");
        PSY_CHECK(pw_hash.size() == 64);
        PSY_CHECK(pw_hash != "WhisperingRock!99");
        PSY_CHECK(constant_time_equals(pw_hash, hash_lobby_password("WhisperingRock!99")));
        PSY_CHECK(!constant_time_equals(pw_hash, hash_lobby_password("WrongPassword")));

        SecAdapter host_ad;
        SecAdapter bad_ad;
        SecAdapter good_ad;
        CoopNetworkManager host;
        CoopNetworkManager bad_cli;
        CoopNetworkManager good_cli;
        host.set_lan_broadcast_enabled(false);
        host.configure_lobby_options("Secret Camp", "WhisperingRock!99", true);
        host.configure_host_migration(false);   // so the room ends when the host quits
        PSY_CHECK(host.start_host(0, "HostRaz"));
        const std::uint16_t hport = host.local_port();

        // Client with WRONG password must be rejected cleanly via HandshakeReject and returned to STMU
        bad_cli.configure_lobby_options("", "WrongPassword", true);
        PSY_CHECK(bad_cli.start_client("127.0.0.1", hport, "Intruder"));
        for (int i = 0; i < 12; ++i) {
            host.tick(host_ad, 0.04f);
            bad_cli.tick(bad_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(!bad_cli.is_connected());
        PSY_CHECK(bad_cli.last_disconnect_reason().find("password") != std::string::npos);
        PSY_CHECK(bad_ad.level == "STMU");

        // A modified launcher cannot bypass the host's name check.
        bad_cli.configure_lobby_options("", "WhisperingRock!99", true);
        PSY_CHECK(bad_cli.start_client("127.0.0.1", hport, "Steam_Supp0rt"));
        for (int i = 0; i < 12; ++i) {
            host.tick(host_ad, 0.04f);
            bad_cli.tick(bad_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(!bad_cli.is_connected());
        PSY_CHECK(bad_cli.last_disconnect_reason().find("blocked language") != std::string::npos);

        // Client with CORRECT password connects cleanly
        good_cli.configure_lobby_options("", "WhisperingRock!99", true);
        PSY_CHECK(good_cli.start_client("127.0.0.1", hport, "LiliFriend"));
        for (int i = 0; i < 15; ++i) {
            host.tick(host_ad, 0.04f);
            good_cli.tick(good_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(good_cli.is_connected());

        // Rogue third-party socket spoofing PeerDisconnect(0) must NOT kick good_cli!
        UdpTransport rogue;
        PSY_CHECK(rogue.bind(0));
        {
            PacketWriter w;
            w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::PeerDisconnect, 0, 0});
            w.write_u8(0);
            w.finalize_header();
            rogue.send_to(Endpoint{"127.0.0.1", good_cli.local_port()}, w.bytes());
        }
        for (int i = 0; i < 5; ++i) {
            host.tick(host_ad, 0.04f);
            good_cli.tick(good_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(good_cli.is_connected()); // Spoofed host disconnect ignored!

        // Real Host clean quit -> broadcasts PeerDisconnect(0) -> Client exits gracefully to STMU!
        host.stop();
        for (int i = 0; i < 10; ++i) {
            good_cli.tick(good_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(!good_cli.is_connected());
        PSY_CHECK(good_ad.level == "STMU");
        PSY_CHECK(good_cli.last_disconnect_reason().find("Host ended") != std::string::npos);
    }

    // 9. Relay Server Browser: public vs unlisted privacy, non-leak of passwords, per-IP rate limit, external word filter
    {
        RelayServer relay;
        PSY_CHECK(relay.blocklist_size() > 0);
        relay.load_blocklist_text("# synthetic test blocklist\ngriefword\nspam phrase\n");
        PSY_CHECK(relay.blocklist_size() == 2);
        PSY_CHECK(relay.start(0));
        const Endpoint relay_ep{"127.0.0.1", relay.local_port()};

        UdpTransport h1;
        UdpTransport h2;
        UdpTransport browser;
        PSY_CHECK(h1.bind(0));
        PSY_CHECK(h2.bind(0));
        PSY_CHECK(browser.bind(0));

        // Blocked server/player names (including leetspeak & phrase obfuscation) rejected with BLOCKED_NAME
        send_str(h1, relay_ep, register_msg("BAD1", "1|16|coop|CAMA|Host|1|0|gr1efw0rd camp"));
        PSY_CHECK(recv_str(h1, relay) == "PSYRELAY1|BLOCKED_NAME|BAD1");
        send_str(h1, relay_ep, register_msg("BAD2", "1|16|coop|CAMA|Host|1|0|Total Spam Phrase Lobby"));
        PSY_CHECK(recv_str(h1, relay) == "PSYRELAY1|BLOCKED_NAME|BAD2");

        // Benign word containing partial letters must NOT false-positive
        send_str(h1, relay_ep, register_msg("PUB-1", "2|16|coop|CAMA|Raz|1|1|Campground Chill"));
        PSY_CHECK(recv_str(h1, relay).rfind("PSYRELAY1|REGISTERED|PUB-1|", 0) == 0);

        // Private (unlisted: public=0) room registers cleanly but MUST NOT appear in LIST
        send_str(h2, relay_ep, register_msg("PRIV-1", "1|16|coop|MMI1|Lili|0|1|Friends Only"));
        PSY_CHECK(recv_str(h2, relay).rfind("PSYRELAY1|REGISTERED|PRIV-1|", 0) == 0);

        const std::string listed = list_rooms(browser, relay_ep, relay);
        PSY_CHECK(listed.find("|PUB-1|") != std::string::npos);
        PSY_CHECK(listed.find("|1|Campground Chill") != std::string::npos); // has_password=1, server_name shown
        PSY_CHECK(listed.find("PRIV-1") == std::string::npos);             // Private room hidden!

        // Per-IP room exhaustion limit (kMaxRoomsPerIp = 8)
        for (int i = 0; i < 6; ++i) {
            send_str(h1, relay_ep, register_msg("RM-" + std::to_string(i), "1|16|coop|CAMA|Raz|1|0|Room"));
            (void)recv_str(h1, relay);
        }
        send_str(h1, relay_ep, register_msg("RM-OVERFLOW", "1|16|coop|CAMA|Raz|1|0|Room"));
        PSY_CHECK(recv_str(h1, relay) == "PSYRELAY1|RATE_LIMIT");
    }

    // 10. Fresh v0.9.43 hardening: cue injection guard, Host chat flood & world coord bounds, Relay frame flood & control size
    {
        // EngineAdapter sound cue injection guard
        SecAdapter cue_ad;
        cue_ad.play_sound_cue("MenuPopup'); os.execute('id') --");
        cue_ad.play_random_sound_cue("GoodCue|Bad'Cue");
        PSY_CHECK(cue_ad.lua_calls == 0);
        cue_ad.play_sound_cue("MenuPopup");
        PSY_CHECK(cue_ad.lua_calls == 1);

        // Host chat flood rate-limiting (>8 chats in 3s dropped) & extreme coordinate rejection
        SecAdapter host_ad;
        SecAdapter cli_ad;
        CoopNetworkManager host;
        CoopNetworkManager cli;
        host.set_lan_broadcast_enabled(false);
        PSY_CHECK(host.start_host(0, "HostRaz"));
        PSY_CHECK(cli.start_client("127.0.0.1", host.local_port(), "Spammer"));
        for (int i = 0; i < 15; ++i) {
            host.tick(host_ad, 0.04f);
            cli.tick(cli_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cli.is_connected());

        for (int i = 0; i < 14; ++i) {
            cli.send_chat("burst_" + std::to_string(i));
        }
        cli_ad.state.position = Vec3{1e30f, 0.0f, 0.0f};
        for (int i = 0; i < 10; ++i) {
            host.tick(host_ad, 0.04f);
            cli.tick(cli_ad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(host.chat_rate_limited_drop_count() >= 4);
        PSY_CHECK(std::fabs(host_ad.last_puppet_pos.x) <= 500000.0f);

        // Relay oversized control drop and frame flood rate limit
        RelayServer relay;
        relay.set_relay_rate_limit(5);
        PSY_CHECK(relay.start(0));
        const Endpoint relay_ep{"127.0.0.1", relay.local_port()};
        UdpTransport host_sock;
        UdpTransport flood_sock;
        PSY_CHECK(host_sock.bind(0));
        PSY_CHECK(flood_sock.bind(0));

        send_str(host_sock, relay_ep, register_msg("RLY-SEC", "1|16|coop|CAMA|Host|1|0|Camp"));
        PSY_CHECK(recv_str(host_sock, relay).rfind("PSYRELAY1|REGISTERED|RLY-SEC|", 0) == 0);

        // Oversized control packets (>512) must be dropped
        send_str(flood_sock, relay_ep, "PSYRELAY1|PING|" + std::string(600, 'X'));
        for (int i = 0; i < 5; ++i) {
            relay.poll_once();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(relay.oversized_drop_count() >= 1);

        // Frames beyond 5 pkt/s must trigger relay_rate_limited_drop_count
        std::vector<std::uint8_t> frame = {'P', 'S', 'Y', '2', 'D', 7, 'R', 'L', 'Y', '-', 'S', 'E', 'C'};
        frame.resize(13 + 16 + 4, 1); // connection id, then payload
        for (int i = 0; i < 12; ++i) {
            flood_sock.send_to(relay_ep, frame);
        }
        for (int i = 0; i < 5; ++i) {
            relay.poll_once();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(relay.relay_rate_limited_drop_count() >= 5);

        // LanDiscovery::parse_beacon must reject negative, overflowing, and non-digit ports/counts
        DiscoveredLobby parsed_beacon{};
        PSY_CHECK(LanDiscovery::parse_beacon("BRAINTUMBLER1|27777|2|16|coop|CAMA|Host", "192.168.1.5", parsed_beacon));
        PSY_CHECK(parsed_beacon.game_port == 27777);
        PSY_CHECK(!LanDiscovery::parse_beacon("BRAINTUMBLER1|-1|2|16|coop|CAMA|Host", "192.168.1.5", parsed_beacon));
        PSY_CHECK(!LanDiscovery::parse_beacon("BRAINTUMBLER1|65537|2|16|coop|CAMA|Host", "192.168.1.5", parsed_beacon));
        PSY_CHECK(!LanDiscovery::parse_beacon("BRAINTUMBLER1|27777abc|2|16|coop|CAMA|Host", "192.168.1.5", parsed_beacon));

        // WorldRegistry::resolve_level_code must reject ambiguous prefixes & typos while accepting valid aliases/codes
        PSY_CHECK(WorldRegistry::resolve_level_code("milkman") == std::optional<std::string>("MMI1"));
        PSY_CHECK(WorldRegistry::resolve_level_code("CALE") == std::optional<std::string>("CALE"));
        PSY_CHECK(!WorldRegistry::resolve_level_code("mil").has_value());
        PSY_CHECK(!WorldRegistry::resolve_level_code("milkmn").has_value());

        // 11. v0.9.46 regression tests: 48 worlds, Lili/NPC voice & retargeted anims, XAJP retargeter, Hub Portal & Return to Hub
        PSY_CHECK(WorldRegistry::builtins().size() == 48);
        PSY_CHECK(WorldRegistry::resolve_level_code("sasha") == std::optional<std::string>("SACU"));
        PSY_CHECK(WorldRegistry::resolve_level_code("tumbler") == std::optional<std::string>("NIMP"));
        PSY_CHECK(WorldRegistry::resolve_level_code("campnight") == std::optional<std::string>("CAMA_NIGHT"));
        PSY_CHECK(WorldRegistry::resolve_level_code("lodge") == std::optional<std::string>("CALI"));
        PSY_CHECK(WorldRegistry::resolve_level_code("beach") == std::optional<std::string>("CABH"));
        PSY_CHECK(WorldRegistry::resolve_level_code("bunkhouse") == std::optional<std::string>("CABU"));
        {
            const auto& lili = CharacterRegistry::find_by_id(CharacterId::Lili);
            PSY_CHECK(lili.npc_move_anim == "anims/lili/psycoop_walk.jan");
            PSY_CHECK(lili.npc_jump_anim == "anims/lili/psycoop_jump.jan");
            PSY_CHECK(lili.sfx_select == "GLGO032LI");
            PSY_CHECK(lili.voice_banks.find("camavoice") != std::string::npos);
            const auto& sasha = CharacterRegistry::find_by_id(CharacterId::SashaNein);
            const auto& milla = CharacterRegistry::find_by_id(CharacterId::MillaVodello);
            const auto& coach = CharacterRegistry::find_by_id(CharacterId::CoachOleander);
            const auto& bobby = CharacterRegistry::find_by_id(CharacterId::BobbyZilch);
            PSY_CHECK(sasha.npc_move_anim == "anims/sasha/psycoop_walk.jan");
            PSY_CHECK(milla.npc_move_anim == "anims/milla/psycoop_walk.jan");
            PSY_CHECK(coach.npc_move_anim == "anims/coach/psycoop_walk.jan");
            PSY_CHECK(coach.voice_banks.find("cavoice") != std::string::npos);
            PSY_CHECK(bobby.voice_banks.find("cavoice") != std::string::npos);
        }

        // Synthetic XAJP v201 retargeter verification (preserves exact target joint count & root name)
        {
            auto make_synth_jan = [](const std::string& root_name,
                                     const std::vector<std::string>& child_names,
                                     std::uint16_t num_frames,
                                     float rot_x_deg) {
                detail::XajpJointNode root{};
                root.raw_name = root_name;
                root.norm_name = detail::normalize_joint_name(root_name);
                root.has_pos = true;
                root.has_rot = true;
                root.pos_keys.push_back(detail::XajpPosKey{0, detail::XajpVec3{0.0f, 0.0f, 0.0f}});
                root.rot_keys.push_back(detail::XajpRotKey{0, detail::XajpQuat{0.0f, 0.0f, 0.0f, 1.0f}});
                for (std::size_t i = 0; i < child_names.size(); ++i) {
                    detail::XajpJointNode ch{};
                    ch.raw_name = child_names[i];
                    ch.norm_name = detail::normalize_joint_name(child_names[i]);
                    ch.has_rot = true;
                    const float rad = (i == 0 ? rot_x_deg : 0.0f) * 3.14159265f / 180.0f;
                    const float half = rad * 0.5f;
                    for (std::uint16_t f = 0; f <= num_frames; ++f) {
                        const float k = (f % 2 == 0) ? half : -half;
                        ch.rot_keys.push_back(detail::XajpRotKey{f, detail::XajpQuat{std::sin(k), 0.0f, 0.0f, std::cos(k)}});
                    }
                    root.children.push_back(std::move(ch));
                }
                int nj = 0, c0 = 0, c1 = 0, c2 = 0;
                detail::count_xajp_channels(root, nj, c0, c1, c2);
                std::vector<std::uint8_t> buf;
                buf.insert(buf.end(), {'X', 'A', 'J', 'P'});
                detail::append_le32(buf, 201u);
                detail::write_le16(buf, 0u);
                detail::write_le16(buf, num_frames);
                buf.push_back(0);
                buf.push_back(static_cast<std::uint8_t>(nj));
                buf.push_back(static_cast<std::uint8_t>(c0));
                buf.push_back(static_cast<std::uint8_t>(c1));
                buf.push_back(static_cast<std::uint8_t>(c2));
                buf.push_back(0);
                detail::serialize_xajp_node(root, buf);
                return buf;
            };
            const auto tgt_idle = make_synth_jan("ROOTJ_1", {"PELVISJ_1", "PONYTAILJ_1"}, 2, 0.0f);
            const auto src_idle = make_synth_jan("ROOTJ",   {"PELVISJ"},                  2, 0.0f);
            const auto src_walk = make_synth_jan("ROOTJ",   {"PELVISJ"},                  4, 25.0f);
            std::vector<std::uint8_t> retargeted;
            PSY_CHECK(detail::retarget_xajp_anim(tgt_idle, src_idle, src_walk, retargeted));
            detail::XajpAnim parsed_out{};
            PSY_CHECK(detail::parse_xajp_anim(retargeted, parsed_out));
            PSY_CHECK(parsed_out.root.raw_name == "ROOTJ_1");
            PSY_CHECK(parsed_out.num_joints == 3);
            PSY_CHECK(parsed_out.num_frames == 4);
            PSY_CHECK(!parsed_out.root.children.empty());
            PSY_CHECK(std::fabs(parsed_out.root.children[0].rot_keys[0].q.x) > 0.15f);

            // A nod that only covers the head is completed with the idle animation's other joints
            const auto full_idle = make_synth_jan("ROOTJ_1", {"SPINEJ_1", "NECKJ_1"}, 9, 10.0f);
            const auto nod = make_synth_jan("NECKJ_1", {}, 3, 0.0f);
            std::vector<std::uint8_t> merged;
            detail::XajpAnim whole{};
            PSY_CHECK(detail::merge_partial_xajp_anim(full_idle, nod, merged));
            PSY_CHECK(detail::parse_xajp_anim(merged, whole));
            PSY_CHECK(whole.num_joints == 3 && whole.num_frames == 3 && whole.root.raw_name == "ROOTJ_1");
            PSY_CHECK(whole.root.children[0].rot_keys.back().frame == 3);
            PSY_CHECK(whole.root.children[1].has_pos); // taken from the nod
            PSY_CHECK(!detail::merge_partial_xajp_anim(full_idle, make_synth_jan("TAILJ", {}, 3, 0.0f), merged));
            PSY_CHECK(!detail::merge_partial_xajp_anim(full_idle, make_synth_jan("NECKJ", {"EARJ"}, 3, 0.0f), merged));

            // The older version 200: wide frame numbers, and tracks without keys hold one value
            std::vector<std::uint8_t> old_jan(0x50, 0);
            std::memcpy(old_jan.data(), "XAJP", 4);
            old_jan[4] = 200;
            old_jan[0x24] = 1;
            const auto le32 = [&old_jan](std::uint32_t v) { detail::append_le32(old_jan, v); };
            const auto le16 = [&old_jan](std::uint16_t v) { detail::write_le16(old_jan, v); };
            const auto lef = [&old_jan](float v) { detail::append_le_f32(old_jan, v); };
            le32(6);
            for (char c : std::string("ROOTJ")) old_jan.push_back(static_cast<std::uint8_t>(c));
            old_jan.push_back(0);
            le16(4);
            le16(3); le16(0); le32(1); le32(2);   // the unknown type is skipped
            le16(3); le16(2);
            for (int i = 0; i < 6; ++i) le32(9999);
            le16(0); le16(0); lef(1.0f); lef(2.0f); lef(3.0f);
            le16(1); le16(2);
            for (std::uint32_t frame : {0u, 7u}) { le32(frame); lef(0.0f); lef(0.0f); lef(0.0f); lef(1.0f); }
            le16(0);
            detail::XajpAnim old_anim{};
            PSY_CHECK(detail::parse_xajp_anim(old_jan, old_anim));
            PSY_CHECK(old_anim.num_joints == 1 && old_anim.num_frames == 7);
            PSY_CHECK(old_anim.root.pos_keys.size() == 1 && old_anim.root.pos_keys[0].v.y == 2.0f);
            PSY_CHECK(old_anim.root.rot_keys.size() == 2);
            for (std::size_t cut = 0; cut < old_jan.size(); ++cut) { // damaged files are refused, never read past the end
                detail::XajpAnim damaged{};
                PSY_CHECK(!detail::parse_xajp_anim({old_jan.begin(), old_jan.begin() + static_cast<std::ptrdiff_t>(cut)}, damaged));
            }

            // Files that no level lists are found through the package's own folder tree: a -> b -> "x.jan"
            std::vector<std::uint8_t> pkg(512, 0);
            const auto put32 = [&pkg](std::size_t at, std::uint32_t v) {
                for (int i = 0; i < 4; ++i) pkg[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
            };
            pkg.insert(pkg.end(), {0, 0, 0, 0});                          // file 0: extension at 0
            detail::append_le32(pkg, 0);                                  // name at 0
            detail::append_le32(pkg, 4096);
            detail::append_le32(pkg, 12);
            for (const auto& n : {std::array<std::uint16_t, 6>{'a', 0, 0, 1, 0, 0}, std::array<std::uint16_t, 6>{'b', 0, 0, 0, 0, 1}}) {
                for (std::uint16_t v : n) detail::write_le16(pkg, v);
            }
            const std::size_t names_at = pkg.size();
            pkg.insert(pkg.end(), {'x', 0, 'j', 'a', 'n', 0});
            std::memcpy(pkg.data(), "ZPKG", 4);
            put32(8, static_cast<std::uint32_t>(pkg.size()));
            put32(12, 1);
            put32(20, 2);
            put32(24, static_cast<std::uint32_t>(names_at));
            put32(28, static_cast<std::uint32_t>(names_at + 2));
            std::istringstream pkg_file(std::string(pkg.begin(), pkg.end()));
            const auto found = detail::find_pkg_files(pkg_file, {"ab/x.jan"});
            PSY_CHECK(found.size() == 1 && found.at("ab/x.jan").pkg_offset == 4096 && found.at("ab/x.jan").pkg_size == 12);
            put32(12, 0xFFFFFFFFu);
            std::istringstream bad_pkg(std::string(pkg.begin(), pkg.end()));
            PSY_CHECK(detail::find_pkg_files(bad_pkg, {"ab/x.jan"}).empty());
        }

        // Hub Warp Portal ('E' trigger -> 5-category 48-level picker) and always-available Return to Main Hub
        {
            class PortalAdapter final : public EngineAdapter {
            public:
                bool in_portal = false;
                std::string level = "CAMA";
                std::string last_warped;
                bool initialize() override { return true; }
                void shutdown() override {}
                std::string get_current_level_code() const override { return level; }
                PlayerState read_local_player_state() const override { return {}; }
                bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
                void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
                void despawn_remote_puppet(std::uint8_t) override {}
                void apply_saved_progression(const SavedProgression&) override {}
                bool execute_game_lua(const std::string&) override { return true; }
                bool is_in_hub_portal() const override { return in_portal; }
                void warp_to_level(const std::string& code) override { last_warped = code; level = code; }
            };
            PortalAdapter pad;
            CoopNetworkManager hnet;
            GameModeManager hgm;
            hgm.set_random_roles(false);
            InGameOverlayController overlay;
            hnet.set_lan_broadcast_enabled(false);
            hnet.configure_coop_options(false, true, "");
            hnet.configure_hub_portal(true);
            PSY_CHECK(hnet.start_host(0, "PortalHost"));
            hnet.tick(pad, 0.05f);

            ChatOverlayState chat_st{};
            QuickMenuOverlayState menu_st{};
            pad.in_portal = true;
            OverlayKeySnapshot k{};
            k.letters['e' - 'a'] = true;
            overlay.tick(k, 0.016f, hnet, hgm, pad, chat_st, menu_st);
            PSY_CHECK(overlay.is_portal_picker_open());
            PSY_CHECK(menu_st.open);
            PSY_CHECK(!menu_st.items.empty());
            // Pick item 1 (BBA1 in Mental Worlds I) via Enter
            OverlayKeySnapshot k2{};
            k2.enter = true;
            overlay.tick(k2, 0.016f, hnet, hgm, pad, chat_st, menu_st);
            PSY_CHECK(!overlay.is_portal_picker_open());
            PSY_CHECK(pad.last_warped == "BBA1");

            // Now inside BBA1, return_to_main_hub warps back to CAMA when no round is on
            hnet.tick(pad, 0.05f);
            PSY_CHECK(hnet.return_to_main_hub(pad));
            PSY_CHECK(pad.last_warped == "CAMA");
            hnet.stop();
        }
    }

    // 12. v0.9.47 regression tests: Co-op saves, story intro filter, gated vs unlocked modes, map join/leave alerts, gamemode rules
    {
        // Story intro filter allows INTRO.bik when show_story_intro=true, while still blocking DFLogo.bik and CAIO.bik
        PSY_CHECK(is_story_intro_bik("WorkResource/cutscenes/prerendered/INTRO.bik"));
        PSY_CHECK(!is_story_intro_bik("WorkResource/cutscenes/prerendered/DFLogo.bik"));
        PSY_CHECK(!should_skip_bink_video("WorkResource/cutscenes/prerendered/INTRO.bik", true, true, false, true));
        PSY_CHECK(should_skip_bink_video("WorkResource/cutscenes/prerendered/DFLogo.bik", true, true, false, true));
        PSY_CHECK(should_skip_bink_video("WorkResource/cutscenes/prerendered/CAIO.bik", true, true, false, true));

        // Co-op Save Store round-trip + Host resume & save_coop_progress()
        const std::filesystem::path save_tmp = std::filesystem::temp_directory_path() / "brain_tumbler_test_saves_v0947";
        std::error_code ec;
        std::filesystem::remove_all(save_tmp, ec);
        {
            CoopSaveData out{};
            out.slot_id = "slot1";
            out.saved_at_epoch = 1766000000;
            out.last_level = "MMI1";
            out.progression.psi_rank = 24;
            out.progression.arrowheads = 420;
            out.progression.unlocked_powers = kPsiMarksmanship | kPsiLevitation;
            out.collected_entities.push_back({"CAMA", "Figment_01"});
            out.world_events.push_back(WorldEvent{WorldEventKind::SavedVar, "CA", "bSavedFlag", "1", true});
            PSY_CHECK(CoopSaveStore::save(save_tmp.string(), out));

            CoopSaveData in{};
            PSY_CHECK(CoopSaveStore::load(save_tmp.string(), "slot1", in));
            PSY_CHECK(in.last_level == "MMI1");
            PSY_CHECK(in.progression.psi_rank == 24);
            PSY_CHECK(in.progression.arrowheads == 420);
            PSY_CHECK(in.progression.unlocked_powers == (kPsiMarksmanship | kPsiLevitation));
            PSY_CHECK(in.collected_entities.size() == 1 && in.collected_entities[0].second == "Figment_01");
            PSY_CHECK(in.world_events.size() == 1 && in.world_events[0].key == "bSavedFlag");

            // One that was cut short isn't a story
            {
                std::ifstream whole(CoopSaveStore::slot_path(save_tmp, "slot1"), std::ios::binary);
                std::string text((std::istreambuf_iterator<char>(whole)), {});
                std::string odd = text;
                odd.replace(odd.find("event_count=1"), 13, "event_count=x");
                std::string uncounted = text;
                uncounted.erase(uncounted.find("collected_count=1\n"), 18);
                std::string swapped = text; // two events, and the collected thing is missing
                swapped.replace(swapped.find("C|"), swapped.find('\n', swapped.find("C|")) - swapped.find("C|"), "E|0|CA|bOther|0|1");
                text.resize(text.rfind("E|"));
                for (const std::string& damaged : {odd, uncounted, swapped, text + "E|0|CA|\n", text}) {
                    std::ofstream(CoopSaveStore::slot_path(save_tmp, "slot2"), std::ios::binary) << damaged;
                    PSY_CHECK(!CoopSaveStore::load(save_tmp, "slot2", in));
                }
                PSY_CHECK(CoopSaveStore::stories(save_tmp)[1].state == CoopStory::State::Unreadable);
            }

            // Host loading slot1 resumes last_level MMI1 and saved progression!
            SecAdapter sad;
            sad.level = "STMU";
            CoopNetworkManager snet;
            snet.set_lan_broadcast_enabled(false);
            snet.configure_world_entry(true, false, "CAMA");
            snet.configure_coop_options(false, false, "slot1", save_tmp.string());
            PSY_CHECK(snet.start_host(0, "SaveHost"));
            snet.tick(sad, 0.05f);
            PSY_CHECK(sad.level == "MMI1");
            PSY_CHECK(snet.saved_progression().psi_rank == 24);
            PSY_CHECK(snet.world_event_count() == 1);
            PSY_CHECK(snet.save_coop_progress(&sad, true));
            snet.stop();
            PSY_CHECK(CoopSaveStore::remove(save_tmp.string(), "slot1"));
        }
        std::filesystem::remove_all(save_tmp, ec);

        // Co-op Gated Mode vs Free-Roam Override & Party Mode Auto-Unlock + Map Join/Leave Alerts
        {
            SecAdapter had;
            SecAdapter cad;
            had.level = "CAMA";
            cad.level = "CAMA";
            CoopNetworkManager hnet;
            CoopNetworkManager cnet;
            GameModeManager gm;
            gm.set_random_roles(false);
            hnet.set_lan_broadcast_enabled(false);
            hnet.configure_world_entry(true, false, "MMI1"); // Gated Co-op ignores this
            hnet.configure_coop_options(false, false, "");
            PSY_CHECK(hnet.start_host(0, "GateHost"));
            PSY_CHECK(hnet.is_coop_gated());
            PSY_CHECK(!hnet.hub_warp_portal());
            // Blocked in gated Co-op: /goto milkman fails, /hub succeeds
            PSY_CHECK(!hnet.goto_world("milkman", had));
            PSY_CHECK(had.level == "CAMA");
            PSY_CHECK(hnet.return_to_main_hub(had));

            // Enable Free-Roam Override -> unlocks Hub Warp Portal and /goto milkman
            PSY_CHECK(gm.handle_chat_command(hnet, &had, "/freeroam on"));
            PSY_CHECK(!hnet.is_coop_gated());
            PSY_CHECK(hnet.hub_warp_portal());
            PSY_CHECK(hnet.goto_world("milkman", had));
            PSY_CHECK(had.level == "MMI1");

            // Connect client in MMI1 to verify Map Join / Leave notifications
            cad.level = "MMI1";
            PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "MapFriend"));
            for (int i = 0; i < 15; ++i) {
                hnet.tick(had, 0.04f);
                cnet.tick(cad, 0.04f);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            PSY_CHECK(cnet.is_connected());
            had.hud_messages.clear();

            // Client switches from MMI1 -> BVES -> triggers "left your map" on Host
            cad.level = "BVES";
            for (int i = 0; i < 8; ++i) {
                hnet.tick(had, 0.04f);
                cnet.tick(cad, 0.04f);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            bool saw_left_map = false;
            for (const auto& m : had.hud_messages) {
                if (m.find("MapFriend left your map") != std::string::npos) saw_left_map = true;
            }
            PSY_CHECK(saw_left_map);

            // Client returns to MMI1 -> triggers "joined your map" on Host
            had.hud_messages.clear();
            cad.level = "MMI1";
            for (int i = 0; i < 8; ++i) {
                hnet.tick(had, 0.04f);
                cnet.tick(cad, 0.04f);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            bool saw_joined_map = false;
            for (const auto& m : had.hud_messages) {
                if (m.find("MapFriend joined your map") != std::string::npos) saw_joined_map = true;
            }
            PSY_CHECK(saw_joined_map);

            // Switching to Hide & Seek automatically unlocks all 8 PSI powers + Hub Warp Portal
            gm.set_mode(hnet, GameMode::Coop, &had);
            hnet.set_free_roam_override(false, &had);
            PSY_CHECK(!hnet.hub_warp_portal());
            gm.set_mode(hnet, GameMode::HideAndSeek, &had);
            PSY_CHECK(hnet.unlock_all_powers());
            PSY_CHECK((hnet.saved_progression().unlocked_powers & kPsiAll) == kPsiAll);
            PSY_CHECK(hnet.hub_warp_portal());

            // Customizable GameModeRules: Seeker Start Map = CAMA, Arena = MMI1, caught_join_seekers = false, 2 seekers
            SecAdapter c2ad;
            c2ad.level = "MMI1";
            CoopNetworkManager c2net;
            PSY_CHECK(c2net.start_client("127.0.0.1", hnet.local_port(), "HiderTwo"));
            for (int i = 0; i < 15; ++i) {
                hnet.tick(had, 0.04f);
                cnet.tick(cad, 0.04f);
                c2net.tick(c2ad, 0.04f);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            PSY_CHECK(c2net.is_connected());

            GameModeRules rules{};
            rules.hide_time_sec = 5.0f;
            rules.round_time_sec = 90.0f;
            rules.caught_join_seekers = false;
            rules.initial_seekers = 2;
            rules.seeker_start_map = "CAMA";
            gm.configure_rules(rules);
            gm.set_tag_radius(60.0f);
            gm.start_hide_and_seek(hnet, &had, "MMI1", 0.2f, 90.0f);
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            c2net.tick(c2ad, 0.04f);
            // During Hiding: Seekers (Host + MapFriend) hold in CAMA while Hider (HiderTwo) is in MMI1!
            PSY_CHECK(had.level == "CAMA");
            PSY_CHECK(c2ad.level == "MMI1");
            had.state.position = Vec3{10.0f, 0.0f, 0.0f};
            c2ad.state.position = Vec3{15.0f, 0.0f, 0.0f};

            // Advance past 0.2s hide timer -> Seekers auto-warp to MMI1 and tag HiderTwo!
            for (int i = 0; i < 14; ++i) {
                hnet.tick(had, 0.04f);
                gm.tick(hnet, 0.04f, &had);
                cnet.tick(cad, 0.04f);
                c2net.tick(c2ad, 0.04f);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            PSY_CHECK(had.level == "MMI1");
            PSY_CHECK(gm.round_state(hnet) == RoundState::Ended);
            // Classic mode (caught_join_seekers = false): HiderTwo is marked isCaught, NOT converted to isSeeker!
            const auto c2_idx = c2net.local_global_index();
            const auto caught_v = hnet.session().player_sync_table(c2_idx).get("isCaught");
            const auto seeker_v = hnet.session().player_sync_table(c2_idx).get("isSeeker");
            PSY_CHECK(caught_v.has_value() && std::holds_alternative<bool>(*caught_v) && std::get<bool>(*caught_v));
            PSY_CHECK(seeker_v.has_value() && std::holds_alternative<bool>(*seeker_v) && !std::get<bool>(*seeker_v));

            c2net.stop();
            cnet.stop();
            hnet.stop();
        }
    }

    // 13. Levitation ball walk animation invariants & Diablo-style droppable synced 3D World Portals + /stats
    {
        std::string lua_src;
        for (const char* ch : kSharedLuaHelperChunks) lua_src += ch;
        PSY_CHECK(lua_src.find("__psycoop_is_levitate_ball_anim") != std::string::npos);
        PSY_CHECK(lua_src.find("elseif lev_ball and not jump_anim then") != std::string::npos);
        PSY_CHECK(lua_src.find("elseif lev_ball and not is_jump_anim then") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_set_world_portal") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_tick_world_portals") != std::string::npos);

        class DropPortalAdapter final : public EngineAdapter {
        public:
            std::string level = "MMI1";
            PlayerState state{};
            int near_slot = -1;
            int synced_portals = 0;
            int cleared_portals = 0;
            std::vector<std::string> hud_messages;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void warp_to_level(const std::string& code) override { level = code; }
            void show_hud_message(const std::string& msg) override { hud_messages.push_back(msg); }
            int nearby_world_portal_slot() const override { return near_slot; }
            void sync_world_portal(std::uint8_t, const std::string&, const std::string&,
                                   const std::string&, const std::string&, const Vec3&) override {
                ++synced_portals;
            }
            void clear_world_portal(std::uint8_t) override { ++cleared_portals; }
        };

        DropPortalAdapter had;
        DropPortalAdapter cad;
        CoopNetworkManager hnet;
        CoopNetworkManager cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{};
        GameModeFxState cfx{};
        InGameOverlayController overlay;

        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(true, false, "MMI1");
        hnet.configure_coop_options(false, false, ""); // Gated Co-op
        PSY_CHECK(hnet.start_host(0, "DiabloHost"));
        had.level = "MMI1";
        cad.level = "MMI1";
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "DiabloPeer"));
        for (int i = 0; i < 15; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());

        // In gated Co-op: Destination Portal to BVES is blocked, but Town Portal to CAMA ALWAYS works!
        PSY_CHECK(!hnet.drop_world_portal("velvetopia", had));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/townportal"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        // Peer sees Host's Town Portal synced in MMI1 and receives radar blip + 3D portal sync!
        const auto peer_portals = cnet.list_world_portals_in_level("MMI1");
        PSY_CHECK(peer_portals.size() == 1);
        PSY_CHECK(peer_portals[0].dest_level == "CAMA");
        PSY_CHECK(cfx.last_world_portal_sig[0].find("|MMI1|CAMA|") != std::string::npos);
        PSY_CHECK(cad.synced_portals >= 1);

        // Story guests wait for the host. The same portal permits independent
        // travel once the host enables Free-Roam.
        PSY_CHECK(cnet.follows_story_host() && !cnet.enter_world_portal(0, cad) && cad.level == "MMI1");
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/freeroam on"));
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(!cnet.follows_story_host());
        // Peer walks near Host's Town Portal and presses [E] -> warps straight to CAMA!
        cad.near_slot = 0;
        ChatOverlayState chat_st{};
        QuickMenuOverlayState menu_st{};
        OverlayKeySnapshot ek{};
        ek.letters['e' - 'a'] = true;
        // A controller has no E: both sticks open the menu on the portal, and A goes through
        const auto pad_press = [&](std::uint32_t button) {
            OverlayKeySnapshot pad{};
            pad.pad = button;
            overlay.tick(pad, 0.016f, cnet, gm, cad, chat_st, menu_st);
            overlay.tick(OverlayKeySnapshot{}, 0.016f, cnet, gm, cad, chat_st, menu_st);
        };
        pad_press(kPadSticks);
        PSY_CHECK(menu_st.open && menu_st.selected_index == 0 && menu_st.items[0] == "Enter DiabloHost's Portal");
        pad_press(kPadA);
        PSY_CHECK(cad.level == "CAMA" && !overlay.is_menu_open());
        cad.level = "MMI1";
        overlay.tick(ek, 0.016f, cnet, gm, cad, chat_st, menu_st);
        PSY_CHECK(cad.level == "CAMA");

        // Client drops a Destination Portal to BVES in CAMA -> Host sees it!
        had.level = "CAMA";
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(gm.handle_chat_command(cnet, &cad, "/dropportal velvetopia"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        const auto c_slot = cnet.local_global_index();
        const auto peer_drop = hnet.active_world_portal(c_slot);
        PSY_CHECK(peer_drop.has_value() && peer_drop->dest_level == "BVES");

        // /stats reports live Team Stats including active portal count
        had.hud_messages.clear();
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/stats"));
        bool saw_stats = false;
        for (const auto& m : had.hud_messages) {
            if (m.find("Team Stats |") != std::string::npos && m.find("Portals 2") != std::string::npos) saw_stats = true;
        }
        PSY_CHECK(saw_stats);

        // Client leaving multiplayer automatically cleans up their dropped portal!
        cnet.leave_multiplayer(cad);
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(!hnet.active_world_portal(c_slot).has_value());
        hnet.stop();
    }

    // 14. v0.9.48 Collective Unconscious door-room travel (/cu, /cuportal) & Unlock All Items (/allitems)
    {
        std::string lua_src;
        for (const char* ch : kSharedLuaHelperChunks) lua_src += ch;
        PSY_CHECK(lua_src.find("__psycoop_grant_all_items") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_open_all_cu_doors") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_enter_collective_unconscious") != std::string::npos);
        PSY_CHECK(lua_src.find("PlayerCULocator") != std::string::npos);
        PSY_CHECK(lua_src.find("Global.Props.Brainer") != std::string::npos);
        PSY_CHECK(lua_src.find("Global.Collectibles.SmellingSalts") != std::string::npos);

        class CuItemsAdapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            int near_slot = -1;
            int entered_cu = 0;
            bool items_unlocked = false;
            bool cu_doors_unlocked = false;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void warp_to_level(const std::string& code) override { level = code; }
            void enter_collective_unconscious() override { ++entered_cu; level = "CASA"; }
            void set_unlock_all_items(bool enabled) override { items_unlocked = enabled; }
            void set_unlock_cu_doors(bool enabled) override { cu_doors_unlocked = enabled; }
            int nearby_world_portal_slot() const override { return near_slot; }
        };

        CuItemsAdapter had;
        CuItemsAdapter cad;
        CoopNetworkManager hnet;
        CoopNetworkManager cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{};
        GameModeFxState cfx{};
        InGameOverlayController overlay;

        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(true, false, "CAMA", false, false);
        hnet.configure_coop_options(false, false, "");
        PSY_CHECK(hnet.start_host(0, "CuHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "CuPeer"));
        for (int i = 0; i < 15; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());
        PSY_CHECK(!had.items_unlocked && !cad.items_unlocked);
        // Gated Co-op without All Items blocks /cu
        PSY_CHECK(!hnet.enter_collective_unconscious(had));

        // Host enables /allitems on -> syncs to Client and unlocks all 10 Collective Unconscious doors!
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/allitems on"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(had.items_unlocked && cad.items_unlocked);
        PSY_CHECK(had.cu_doors_unlocked && cad.cu_doors_unlocked);

        // Unlocking items alone does not let a guest leave the story.
        PSY_CHECK(cnet.follows_story_host() && !cnet.enter_collective_unconscious(cad));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/freeroam on"));
        // Host drops a shared golden Collective Unconscious Door (/cuportal) in CAMA -> Peer enters via [E]!
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/cuportal"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        const auto cu_p = cnet.active_world_portal(0);
        PSY_CHECK(cu_p.has_value() && cu_p->dest_level == "CU");
        cad.near_slot = 0;
        ChatOverlayState cs{};
        QuickMenuOverlayState ms{};
        OverlayKeySnapshot ek{};
        ek.letters['e' - 'a'] = true;
        overlay.tick(ek, 0.016f, cnet, gm, cad, cs, ms);
        PSY_CHECK(cad.entered_cu == 1 && cad.level == "CASA");

        // Switching to a party mode automatically enables Unlock All Items too
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/allitems off"));
        PSY_CHECK(!hnet.unlock_all_items());
        gm.set_mode(hnet, GameMode::HideAndSeek, &had);
        PSY_CHECK(hnet.unlock_all_items());

        cnet.leave_multiplayer(cad);
        hnet.stop();
    }

    // 15. v0.9.49 Expanded 17-character roster (Sheegor..Chloe), Music Watchdog, Player Collision & Friendly Fire
    {
        PSY_CHECK(CharacterRegistry::builtins().size() == 100);
        const auto sheegor = CharacterRegistry::find_by_short_name("sheegor");
        const auto loboto = CharacterRegistry::find_by_short_name("loboto");
        const auto gman = CharacterRegistry::find_by_short_name("gman");
        const auto gloria = CharacterRegistry::find_by_short_name("gloria");
        const auto fred = CharacterRegistry::find_by_short_name("fred");
        const auto chloe = CharacterRegistry::find_by_short_name("chloe");
        PSY_CHECK(sheegor.has_value() && sheegor->mesh_path == "characters/sheegor.plb" && sheegor->npc_move_anim == "anims/shegore/shegore_run.jan");
        PSY_CHECK(loboto.has_value() && loboto->mesh_path == "characters/drloboto.plb" && loboto->npc_move_anim == "anims/lobato/lobatowalk.jan");
        PSY_CHECK(gman.has_value() && gman->mesh_path == "characters/gman.plb" && gman->npc_move_anim == "anims/gman/walk.jan");
        PSY_CHECK(gloria.has_value() && gloria->mesh_path == "characters/gloria.plb" && gloria->npc_move_anim == "anims/gloria/gloriawalkcycle.jan");
        PSY_CHECK(fred.has_value() && fred->mesh_path == "characters/fredbonaparte.plb" && fred->npc_move_anim == "anims/fred_bonaparte/fred_run.jan");
        PSY_CHECK(chloe.has_value() && chloe->mesh_path == "characters/chloe.plb" && chloe->npc_move_anim == "anims/campkids/run01.jan");

        std::string lua_src;
        for (const char* ch : kSharedLuaHelperChunks) lua_src += ch;
        // v0.9.717: never poll ls:resumeLevelTheme() behind Psychonauts' back (caused music stop/start loops)
        PSY_CHECK(lua_src.find("ls:resumeLevelTheme()") == std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_tick_player_collision") != std::string::npos);
        PSY_CHECK(lua_src.find("__psycoop_check_friendly_fire") != std::string::npos);

        class InteractAdapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            bool collision = false;
            bool ff = false;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return {}; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void set_player_collision(bool enabled) override { collision = enabled; }
            void set_friendly_fire(bool enabled) override { ff = enabled; }
        };

        InteractAdapter had;
        InteractAdapter cad;
        CoopNetworkManager hnet;
        CoopNetworkManager cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{};
        GameModeFxState cfx{};
        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_interaction_rules(false, false);
        PSY_CHECK(hnet.start_host(0, "InteractHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "InteractPeer"));
        for (int i = 0; i < 15; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());
        PSY_CHECK(!had.collision && !cad.collision && !had.ff && !cad.ff);

        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/collision on"));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/ff on"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(had.collision && cad.collision && cnet.player_collision());
        PSY_CHECK(had.ff && cad.ff && cnet.friendly_fire());

        cnet.leave_multiplayer(cad);
        hnet.stop();
    }

    // 16. v0.9.50 Multi-Player Boss Aggro, Cooperative Boss/Enemy Damage Sync & Enemy Difficulty Multipliers
    {
        std::string lua4;
        for (const char* ch : kSharedLuaHelperChunks) lua4 += ch;
        PSY_CHECK(lua4.find("__psycoop_tick_boss_aggro") != std::string::npos);
        PSY_CHECK(lua4.find("__psycoop_apply_enemy_damage") != std::string::npos);
        PSY_CHECK(lua4.find("__psycoop_hook_player_damage_scale") != std::string::npos);
        PSY_CHECK(lua4.find("__psycoop_set_enemy_difficulty") != std::string::npos);
        PSY_CHECK(lua4.find("__psycoop_atan2_deg") != std::string::npos);
        // Must NEVER call coroutine-yielding RotateTowards2D from non-yielding tick hook
        PSY_CHECK(lua4.find("RotateTowards2D") == std::string::npos);

        // Wire format round-trip for WorldEventKind::EnemyDamage ("ED")
        const auto parsed_ed = parse_world_events_wire("ED|LLLL|Lungfish|2|1\nED|MMDM|DenMother|psiblast|0");
        PSY_CHECK(parsed_ed.size() == 2);
        PSY_CHECK(parsed_ed[0].kind == WorldEventKind::EnemyDamage);
        PSY_CHECK(parsed_ed[0].scope == "LLLL" && parsed_ed[0].key == "Lungfish" &&
                  parsed_ed[0].value == "2" && parsed_ed[0].is_number);
        PSY_CHECK(parsed_ed[1].kind == WorldEventKind::EnemyDamage && !parsed_ed[1].is_number);
        const std::string ed_lua = format_apply_world_event_lua(parsed_ed[0]);
        PSY_CHECK(ed_lua.find("__psycoop_apply_world_event('ED', 'LLLL', 'Lungfish', '2', 1)") != std::string::npos);

        class BossCombatAdapter final : public EngineAdapter {
        public:
            std::string level = "LLLL";
            int dmg_pct = 100;
            int hp_pct = 100;
            int spd_pct = 100;
            bool area_host = false;
            int remote_ed_count = 0;
            int attacker_notes = 0;
            std::uint8_t last_attacker_slot = 0xFF;
            std::string last_hit_entity;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return {}; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void set_enemy_difficulty(int d, int h, int s) override {
                dmg_pct = d;
                hp_pct = h;
                spd_pct = s;
            }
            void set_area_host_status(bool is_ah) override { area_host = is_ah; }
            void note_remote_enemy_attacker(std::uint8_t slot, const std::string& ent) override {
                ++attacker_notes;
                last_attacker_slot = slot;
                last_hit_entity = ent;
            }
            void apply_remote_world_event(const WorldEvent& ev) override {
                if (ev.kind == WorldEventKind::EnemyDamage) {
                    ++remote_ed_count;
                    last_hit_entity = ev.key;
                }
            }
        };

        BossCombatAdapter had;
        BossCombatAdapter cad;
        CoopNetworkManager hnet;
        CoopNetworkManager cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{};
        GameModeFxState cfx{};
        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(true, false, "LLLL");
        hnet.configure_coop_options(false, true, "");
        hnet.configure_difficulty(150, 200, 125);
        PSY_CHECK(hnet.start_host(0, "BossHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "BossClient"));
        for (int i = 0; i < 15; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());
        // Initial difficulty synced from Host to Client + Area-Host status set cleanly
        PSY_CHECK(had.dmg_pct == 150 && had.hp_pct == 200 && had.spd_pct == 125);
        PSY_CHECK(cad.dmg_pct == 150 && cad.hp_pct == 200 && cad.spd_pct == 125);
        PSY_CHECK(cnet.enemy_damage_pct() == 150 && cnet.enemy_health_pct() == 200 && cnet.enemy_speed_pct() == 125);
        PSY_CHECK(had.area_host && !cad.area_host);

        // Client damages boss twice -> BOTH transient hits reach Host and note attacker slot without polluting world_events_!
        const std::size_t before_events = hnet.world_event_count();
        WorldEvent hit1{WorldEventKind::EnemyDamage, "LLLL", "Lungfish", "2", true};
        PSY_CHECK(cnet.publish_world_event(hit1));
        PSY_CHECK(cnet.publish_world_event(hit1));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(had.remote_ed_count == 2);
        PSY_CHECK(had.attacker_notes == 2);
        PSY_CHECK(had.last_attacker_slot == cnet.local_global_index());
        PSY_CHECK(had.last_hit_entity == "Lungfish");
        PSY_CHECK(hnet.world_event_count() == before_events);

        // Live Host difficulty commands (/difficulty raid, /enemydmg 300, /enemyhp 400, /enemyspeed 175)
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/difficulty raid"));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/enemydmg 300"));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/enemyhp 350"));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/enemyspeed 1.5x"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cad.dmg_pct == 300 && cad.hp_pct == 350 && cad.spd_pct == 150);
        PSY_CHECK(cnet.enemy_damage_pct() == 300 && cnet.enemy_health_pct() == 350 && cnet.enemy_speed_pct() == 150);

        cnet.leave_multiplayer(cad);
        hnet.stop();
    }

    // 17. v0.9.51 Bug Fixes (Level-Reload Rule Resync, Lua 4.0 Items Fix, 3D Mover Portals,
    //     Collision/PvP subtractHealth, Client Enemy Lock) & Features (Co-op Revive, Shared Heal, Boss HUD, Emotes)
    {
        std::string lua_all;
        for (const char* ch : kSharedLuaHelperChunks) lua_all += ch;
        // Verify Lua 4.0 truthiness fix for isInInventory (0 is truthy in Lua 4.0!)
        PSY_CHECK(lua_all.find("if has and has ~= 0 then return end") != std::string::npos);
        // Verify Mover-first 3D portal mesh with SetScale & beam pillar
        PSY_CHECK(lua_all.find("__psycoop_spawn_portal_mesh") != std::string::npos);
        PSY_CHECK(lua_all.find("SetScale(ent, sx, sx, sx)") != std::string::npos);
        PSY_CHECK(lua_all.find("PsyCoopDropBeam_") != std::string::npos);
        // Verify Player Collision velocity cancel & subtractHealth PvP damage helper
        PSY_CHECK(lua_all.find("__psycoop_hurt_local_player") != std::string::npos);
        PSY_CHECK(lua_all.find("p:subtractHealth(dmg)") != std::string::npos);
        // Verify Client 60Hz authoritative enemy sync lock & Co-op Revive / Shared Healing
        PSY_CHECK(lua_all.find("__psycoop_tick_client_npcs") != std::string::npos);
        PSY_CHECK(lua_all.find("__psycoop_tick_coop_revive") != std::string::npos);
        PSY_CHECK(lua_all.find("__psycoop_apply_team_heal") != std::string::npos);

        // Wire format round-trip for TeamHeal ("TH") and ReviveAction ("REV")
        const auto parsed_sup = parse_world_events_wire("TH|LLLL|team|1|1\nREV|LLLL|DOWN|1|0");
        PSY_CHECK(parsed_sup.size() == 2);
        PSY_CHECK(parsed_sup[0].kind == WorldEventKind::TeamHeal && parsed_sup[0].is_number);
        PSY_CHECK(parsed_sup[1].kind == WorldEventKind::ReviveAction && parsed_sup[1].key == "DOWN");
        PSY_CHECK(format_apply_world_event_lua(parsed_sup[0]).find("'TH'") != std::string::npos);
        PSY_CHECK(format_apply_world_event_lua(parsed_sup[1]).find("'REV'") != std::string::npos);

        class V0951Adapter final : public EngineAdapter {
        public:
            std::string level = "STMU";
            std::string boss_status;
            int coll_calls = 0;
            int ff_calls = 0;
            int items_calls = 0;
            int revive_calls = 0;
            int heal_calls = 0;
            int remote_th_count = 0;
            int remote_rev_count = 0;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return {}; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void set_player_collision(bool) override { ++coll_calls; }
            void set_friendly_fire(bool) override { ++ff_calls; }
            void set_unlock_all_items(bool) override { ++items_calls; }
            void set_coop_revive(bool) override { ++revive_calls; }
            void set_shared_healing(bool) override { ++heal_calls; }
            std::string read_active_boss_status() const override { return boss_status; }
            void apply_remote_world_event(const WorldEvent& ev) override {
                if (ev.kind == WorldEventKind::TeamHeal) ++remote_th_count;
                else if (ev.kind == WorldEventKind::ReviveAction) ++remote_rev_count;
            }
        };

        V0951Adapter had;
        V0951Adapter cad;
        had.level = "STMU";
        cad.level = "CAMA";
        CoopNetworkManager hnet;
        CoopNetworkManager cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{};
        GameModeFxState cfx{};
        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(true, false, "CAMA", true, true);
        hnet.configure_interaction_rules(true, true);
        hnet.configure_coop_support(true, true);
        PSY_CHECK(hnet.start_host(0, "V51Host"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "V51Client"));
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());
        const int coll_before = had.coll_calls;
        const int ff_before = had.ff_calls;
        const int items_before = had.items_calls;

        // Level load STMU -> CAMA MUST re-sync all rules into the new Lua VM!
        had.level = "CAMA";
        had.boss_status = "Lungfish|65|V51Client";
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(had.coll_calls > coll_before);
        PSY_CHECK(had.ff_calls > ff_before);
        PSY_CHECK(had.items_calls > items_before);

        // Live Boss Status HUD rendered on Client in same map!
        const ModeHudPanel client_hud = build_mode_hud_panel(cnet, gm);
        PSY_CHECK(client_hud.role_banner.find("BOSS: Lungfish") != std::string::npos);
        PSY_CHECK(client_hud.role_banner.find("TARGET: V51Client") != std::string::npos);
        PSY_CHECK(client_hud.progress_label.find("65%") != std::string::npos);

        // Transient TeamHeal + ReviveAction relay without polluting world_events_
        const std::size_t ev_before = hnet.world_event_count();
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::TeamHeal, "CAMA", "team", "1", true}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::ReviveAction, "CAMA", "DOWN", "", false}));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(had.remote_th_count == 1 && had.remote_rev_count == 1);
        PSY_CHECK(hnet.world_event_count() == ev_before);

        // Tactical emotes & Co-op support toggles
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/emote help"));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/gg"));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/revive off"));
        PSY_CHECK(!hnet.coop_revive());
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/sharedheal off"));
        PSY_CHECK(!hnet.shared_healing());

        cnet.leave_multiplayer(cad);
        hnet.stop();
    }

    // 18. v0.9.52 Deep-Audit Bug-Fix Regression Guards (Lua 4.0 degrees trig, transient dedup,
    //     re-entrancy guards, bleedout bypass, strict difficulty parsing, rules preservation)
    {
        std::string all_lua;
        for (const char* ch : kSharedLuaHelperChunks) all_lua += ch;
        // Psychonauts Lua 4.0 sin()/cos() take DEGREES directly; never pre-multiply by pi/180!
        PSY_CHECK(all_lua.find("0.0174532925") == std::string::npos);
        // Transient combat/support events must NOT be deduped after 1st occurrence in Lua
        PSY_CHECK(all_lua.find("kind ~= \"SM\" and kind ~= \"ED\" and kind ~= \"TH\" and kind ~= \"REV\"") != std::string::npos);
        // Re-entrancy & bleedout & friendly-NPC & dangling-target guards
        PSY_CHECK(all_lua.find("__psycoop_in_player_dmg_hook") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_in_enemy_dmg_hook") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_bleeding_out") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_clear_enemy_target_slot") != std::string::npos);
        // __psycoop_helpers_loaded = 1 must ONLY appear in the final chunk (Chunk4b), never Chunk3
        PSY_CHECK(std::string(kSharedLuaHelperChunk3).find("__psycoop_helpers_loaded = 1") == std::string::npos);
        PSY_CHECK(std::string(kSharedLuaHelperChunk4b).find("__psycoop_helpers_loaded = 1") != std::string::npos);

        // Strict numeric validation on /enemydmg (reject garbage instead of clamping 0 -> 50%)
        class GuardAdapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return {}; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
        };
        GuardAdapter had;
        CoopNetworkManager hnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        hnet.set_lan_broadcast_enabled(false);
        PSY_CHECK(hnet.start_host(0, "GuardHost"));
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/enemydmg 200"));
        PSY_CHECK(hnet.enemy_damage_pct() == 200);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/enemydmg notanumber"));
        PSY_CHECK(hnet.enemy_damage_pct() == 200); // Unchanged!
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/enemydmg 1.5x"));
        PSY_CHECK(hnet.enemy_damage_pct() == 150);

        // /hidestart must preserve configured custom hide_time_sec & unlock party powers/items
        GameModeRules custom_rules{};
        custom_rules.hide_time_sec = 45.0f;
        custom_rules.round_time_sec = 240.0f;
        gm.configure_rules(custom_rules);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/hidestart"));
        PSY_CHECK(static_cast<int>(gm.rules().hide_time_sec) == 45);
        PSY_CHECK(hnet.unlock_all_powers() && hnet.unlock_all_items());

        // stop_round() must clear isCaught
        hnet.session().player_sync_table(0).set("isCaught", true);
        gm.stop_round(hnet, &had);
        const auto caught_after = hnet.session().player_sync_table(0).get("isCaught");
        PSY_CHECK(caught_after.has_value() && std::holds_alternative<bool>(*caught_after) && !std::get<bool>(*caught_after));

        hnet.stop();
    }

    // 19. v0.9.53 Boss Rush Gauntlet (8th Gamemode), Server-Wide Physics Modifiers (Low Gravity &
    //     Player Speed), and Shared Team Psychic Checkpoints + /huntstart & /kothstart arg-order fix
    {
        std::string all_lua;
        for (const char* ch : kSharedLuaHelperChunks) all_lua += ch;
        PSY_CHECK(all_lua.find("SetPhysicsConstant") != std::string::npos);
        PSY_CHECK(all_lua.find("GetPhysicsConstant") != std::string::npos);
        PSY_CHECK(all_lua.find("PHYSICS_GRAVITY") != std::string::npos);
        PSY_CHECK(all_lua.find("PHYSICS_MAXENGLISHSPEED") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_set_physics_modifiers") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_set_team_checkpoint") != std::string::npos);

        class V0953Adapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            int last_grav = 100;
            int last_spd = 100;
            int physics_calls = 0;
            int cp_sync_calls = 0;
            int cp_clear_calls = 0;
            Vec3 last_tp{};
            int tp_calls = 0;
            std::vector<std::string> hud_messages;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void warp_to_level(const std::string& code) override { level = code; }
            void teleport_local_player(const Vec3& pos) override { last_tp = pos; ++tp_calls; }
            void show_hud_message(const std::string& msg) override { hud_messages.push_back(msg); }
            void set_physics_modifiers(int g, int s) override {
                last_grav = g;
                last_spd = s;
                ++physics_calls;
            }
            void sync_team_checkpoint(const std::string&, const std::string&, const Vec3&) override {
                ++cp_sync_calls;
            }
            void clear_team_checkpoint() override { ++cp_clear_calls; }
        };

        V0953Adapter had;
        V0953Adapter cad;
        CoopNetworkManager hnet;
        CoopNetworkManager cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{};
        GameModeFxState cfx{};

        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_physics_modifiers(100, 100);
        PSY_CHECK(hnet.start_host(0, "BossHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "BossPeer"));
        for (int i = 0; i < 15; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());

        // 19a. /huntstart & /kothstart argument order fix: round_time_sec vs score_goal
        GameModeRules gr{};
        gr.round_time_sec = 210.0f;
        gr.score_goal = 300;
        gm.configure_rules(gr);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/huntstart"));
        auto hunt_goal = hnet.session().global_sync_table().get("scoreGoal");
        auto hunt_timer = hnet.session().global_sync_table().get("timer");
        PSY_CHECK(hunt_goal && std::holds_alternative<std::int64_t>(*hunt_goal) && std::get<std::int64_t>(*hunt_goal) == 300);
        PSY_CHECK(hunt_timer && std::holds_alternative<std::int64_t>(*hunt_timer) && std::get<std::int64_t>(*hunt_timer) == 210);

        // 19b. Boss Rush 7-stage gauntlet start, HUD, auto-enable powers/revive, manual advance & clear
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/mode bossrush"));
        PSY_CHECK(gm.current_mode(hnet) == GameMode::BossRush);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/bossstart"));
        PSY_CHECK(had.level == "LLLL");
        PSY_CHECK(gm.round_state(hnet) == RoundState::Active);
        PSY_CHECK(hnet.unlock_all_powers() && hnet.unlock_all_items());
        PSY_CHECK(hnet.coop_revive() && hnet.shared_healing());
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            gm.tick(hnet, 0.04f, &had);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cad.level == "LLLL");
        const auto boss_panel = build_mode_hud_panel(cnet, gm);
        PSY_CHECK(boss_panel.visible);
        PSY_CHECK(boss_panel.title.find("BOSS RUSH") != std::string::npos);
        PSY_CHECK(boss_panel.title.find("STAGE 1/7") != std::string::npos);
        // Advance through stages 2..7 and complete gauntlet!
        for (int s = 2; s <= 7; ++s) {
            PSY_CHECK(gm.handle_chat_command(hnet, &had, "/nextboss"));
        }
        PSY_CHECK(had.level == "MCBB");
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/nextboss")); // End an all-skipped run.
        PSY_CHECK(gm.round_state(hnet) == RoundState::Ended);
        auto& boss_globals = hnet.session().global_sync_table();
        auto& boss_player = hnet.session().player_sync_table(0);
        PSY_CHECK(read_sync_int(boss_globals, "bossesCleared", -1) == 0);
        PSY_CHECK(read_sync_int(boss_player, "score", -1) == 0);
        const auto boss_slayer = std::int64_t{1} << static_cast<int>(MeritId::BossSlayer);
        PSY_CHECK((read_sync_int(boss_player, "meritMask") & boss_slayer) == 0);
        PSY_CHECK(read_sync_int(boss_player, "wins", 0) == 0);
        PSY_CHECK(read_sync_str(boss_globals, "winner") == "Run ended with skipped stages");

        // Starting at stage 7 and defeating it earns the stage reward only.
        gm.start_boss_rush(hnet, &had, 6);
        PSY_CHECK(gm.advance_boss_rush_stage(hnet, &had, false));
        PSY_CHECK(read_sync_int(boss_globals, "bossesCleared", -1) == 1);
        PSY_CHECK(read_sync_int(boss_player, "score", -1) == 100);
        PSY_CHECK((read_sync_int(boss_player, "meritMask") & boss_slayer) != 0);
        PSY_CHECK(read_sync_int(boss_player, "wins", 0) == 0);

        // A level change cancels an automatic transition based on the old observation.
        gm.start_boss_rush(hnet, &had, 0);
        auto& boss_host = hnet.session().network_players()[0];
        for (auto& p : hnet.session().network_players()) p.level_code = "LLLL";
        boss_globals.set("bossName", std::string("Linda"));
        boss_globals.set("bossLevel", std::string("LLLL"));
        gm.tick(hnet, 3.0f, &had);
        boss_globals.set("bossName", std::string{});
        gm.tick(hnet, 0.1f, &had);
        for (auto& p : hnet.session().network_players()) p.level_code = "CAMA"; // everyone left
        gm.tick(hnet, 1.0f, &had);
        boss_host.level_code = "LLLL";
        gm.tick(hnet, 5.0f, &had);
        PSY_CHECK(read_sync_int(boss_globals, "bossStage") == 1);
        PSY_CHECK(read_sync_int(boss_globals, "bossesCleared", -1) == 0);
        boss_globals.set("bossName", std::string("Linda"));
        gm.tick(hnet, 0.1f, &had);
        boss_globals.set("bossName", std::string{});
        gm.tick(hnet, 0.1f, &had);
        gm.tick(hnet, 4.6f, &had);
        PSY_CHECK(read_sync_int(boss_globals, "bossStage") == 2);
        PSY_CHECK(read_sync_int(boss_globals, "bossesCleared") == 1);

        // A run with all seven credited defeats earns the full-clear bonus.
        gm.start_boss_rush(hnet, &had, 0);
        for (int stage = 0; stage < GameModeManager::kBossRushStageCount; ++stage) {
            PSY_CHECK(gm.advance_boss_rush_stage(hnet, &had, false));
        }
        PSY_CHECK(read_sync_int(boss_globals, "bossesCleared", -1) == 7);
        PSY_CHECK(read_sync_int(boss_player, "score", -1) == 1000);
        PSY_CHECK(read_sync_int(boss_player, "wins", 0) == 1);

        // 19c. Server-Wide Physics Modifiers (/moon, /turbo, /gravity, /speed) sync to Client
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/moon"));
        PSY_CHECK(hnet.gravity_pct() == 50);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/turbo"));
        PSY_CHECK(hnet.player_speed_pct() == 150);
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.gravity_pct() == 50);
        PSY_CHECK(cnet.player_speed_pct() == 150);
        PSY_CHECK(cad.last_grav == 50 && cad.last_spd == 150);

        // 19d. Shared Team Psychic Checkpoint: Client drops checkpoint, Host sees it & warps back!
        gm.set_mode(hnet, GameMode::Coop, &had);
        had.level = "MMI1";
        cad.level = "MMI1";
        cad.state.position = Vec3{420.0f, 50.0f, -180.0f};
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(gm.handle_chat_command(cnet, &cad, "/cp"));
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, gm, had, hfx);
            tick_gamemode_effects(cnet, gm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        const auto cp = hnet.active_team_checkpoint();
        PSY_CHECK(cp.has_value());
        PSY_CHECK(cp->level_code == "MMI1");
        PSY_CHECK(cp->owner_name == "BossPeer");
        PSY_CHECK(had.cp_sync_calls >= 1);
        const int tp_before = had.tp_calls;
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/returncp"));
        PSY_CHECK(had.tp_calls == tp_before + 1);
        PSY_CHECK(std::fabs(had.last_tp.x - 420.0f) < 1.0f);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/clearcp"));
        PSY_CHECK(!hnet.active_team_checkpoint().has_value());

        cnet.stop();
        hnet.stop();
    }

    // 20. v0.9.54 Live-Playtest Fixes & 25-Character Roster:
    //     Silent item unlock + Bacon tutorial suppression, multi-handle Music Watchdog,
    //     non-Raz Cobweb Duster / held-item visibility, real native particle FX & active_psi_power wire sync
    {
        std::string all_lua;
        for (const char* ch : kSharedLuaHelperChunks) all_lua += ch;
        // Strict Lua 4.0 guard: never use Lua 5 "local function" syntax
        PSY_CHECK(all_lua.find("local function") == std::string::npos);
        // Silent item unlock & Bacon conversation suppression
        PSY_CHECK(all_lua.find("__psycoop_mark_item_tutorials_seen") != std::string::npos);
        PSY_CHECK(all_lua.find("SeenDusterTutorial") != std::string::npos);
        PSY_CHECK(all_lua.find("p:addToInventory(ent, 0)") != std::string::npos);
        PSY_CHECK(all_lua.find("p:replaceSelectedItemInPsack()") != std::string::npos);
        // v0.9.717: Psychonauts manages level music natively (never call ls:resumeLevelTheme() or ls:restoreTheme())
        PSY_CHECK(all_lua.find("ls:resumeLevelTheme()") == std::string::npos);
        PSY_CHECK(all_lua.find("ls:restoreTheme()") == std::string::npos);
        PSY_CHECK(all_lua.find("StopSound(__psycoop_active_voice_snd)") == std::string::npos);
        // Non-Raz Cobweb Duster & held item visibility + ENTITY_ALWAYS_POSE
        PSY_CHECK(all_lua.find("ENTITY_ALWAYS_POSE") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_install_item_hooks") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_tick_held_item") != std::string::npos);
        // Real Psychonauts native particle FX emitters & bitmask sync
        PSY_CHECK(all_lua.find("Global.Effects.PsiBlastFX") != std::string::npos);
        PSY_CHECK(all_lua.find("Global.Effects.FireStartFX") != std::string::npos);
        PSY_CHECK(all_lua.find("Global.Effects.ConfusionEmitterObject") != std::string::npos);
        PSY_CHECK(all_lua.find("Global.Effects.invisibilityShockwaveFX") != std::string::npos);
        PSY_CHECK(all_lua.find("Global.Effects.PsiBallRingsBounceFX") != std::string::npos);
        PSY_CHECK(all_lua.find("Global.Effects.DusterEndFX") != std::string::npos);
        PSY_CHECK(all_lua.find("Duster_Spinners.plb") != std::string::npos);

        // Verify all 8 new playable characters resolve cleanly (total 25)
        for (const char* cname : {"benny", "maloof", "mikhail", "phoebe", "quentin", "vernon", "matador", "napoleon"}) {
            const auto def = CharacterRegistry::find_by_short_name(cname);
            PSY_CHECK(def.has_value());
            PSY_CHECK(!def->mesh_path.empty() && !def->npc_move_anim.empty() && !def->sfx_spawn_lines.empty());
        }

        // Verify active_psi_power extended FX flags survive 30 Hz PlayerSnapshot Host <-> Client wire sync!
        class FxSyncAdapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState local_state{};
            std::uint32_t last_remote_fx = 0;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return local_state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState& st) override { last_remote_fx = st.active_psi_power; }
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
        };
        FxSyncAdapter had, cad;
        had.local_state.active_psi_power = kPsiPyrokinesis | kFxCobwebDuster | kFxPalmBomb;
        CoopNetworkManager hnet, cnet;
        hnet.set_lan_broadcast_enabled(false);
        PSY_CHECK(hnet.start_host(0, "FxHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "FxPeer"));
        for (int i = 0; i < 18; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());
        PSY_CHECK(cad.last_remote_fx == (kPsiPyrokinesis | kFxCobwebDuster | kFxPalmBomb));
        cnet.stop();
        hnet.stop();
    }

    // 21. v0.9.55 Radial Emote Wheel, Password-Protected LAN + In-Game Retry Prompt,
    //     Varied Per-Map King of the Mind Spawns, and 33-Character Rare/Unused Model Roster:
    {
        std::string all_lua;
        for (const char* ch : kSharedLuaHelperChunks) all_lua += ch;
        PSY_CHECK(all_lua.find("local function") == std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_scan_koth_spots") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_koth_spots_csv") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_local_emote_override") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_puppet_emote_override") != std::string::npos);
        PSY_CHECK(all_lua.find("SeenDowsingRodTutorial") != std::string::npos);
        PSY_CHECK(all_lua.find("bDisableTutorialBoxes") != std::string::npos);
        PSY_CHECK(all_lua.find("AddTutorialBox") != std::string::npos);

        // Verify the added characters resolve cleanly
        PSY_CHECK(CharacterRegistry::builtins().size() == 100);
        for (const char* cname : {"bvraz", "ninjaford", "chefford", "kidcoach", "cobra", "butcher", "fredtshirt", "crystal",
                                  "elton", "nils", "jt", "kitty", "franke", "clem", "scoutford", "skipperford",
                                  "tiger", "dragon", "eagle", "edgar",
                                  "crispin", "becky", "jasper", "phantom", "denmother", "squirt", "kochamara",
                                  "knifethrower", "augustus", "demonbunny", "burlycensor", "bulldog", "knight",
                                  "milka", "chops",
                                  "collie", "dalmatian", "stbernard", "lampita", "bigcensor", "bombcensor", "pokeylope", "milkman",
                                  "pigtaildancer", "afrodancer", "conedancer", "tophatdancer", "zealot", "lungfishofficer", "lungfishlady", "lungfishgent",
                                  "hellhound", "thistle", "flower", "puppy", "harpy", "birdie", "snails", "carpenter",
                                  "militia", "soldier", "cannon", "nightmare", "rat", "rabbit", "seagull", "crow"}) {
            const auto def = CharacterRegistry::find_by_short_name(cname);
            PSY_CHECK(def.has_value());
            PSY_CHECK(!def->mesh_path.empty() && !def->sfx_spawn_lines.empty());
            // Verify distinct character emote animation and voice cue selection
            const std::string ea0 = CharacterRegistry::select_emote_anim(*def, 0);
            const std::string ea2 = CharacterRegistry::select_emote_anim(*def, 2);
            const std::string ev0 = CharacterRegistry::select_emote_voice_cue(*def, 0);
            PSY_CHECK(!ea0.empty() && !ea2.empty() && !ev0.empty());
        }
        // Raz-rig emote wheel maps Wave/Dance/Taunt to distinct native common.ppf animations
        const auto& raz_def = CharacterRegistry::find_by_id(CharacterId::Raz);
        PSY_CHECK(CharacterRegistry::select_emote_anim(raz_def, 0) == "anims/dartnew/idle_bowandwave.jan");
        PSY_CHECK(CharacterRegistry::select_emote_anim(raz_def, 2) == "anims/dartnew/dance01.jan");
        PSY_CHECK(CharacterRegistry::select_emote_anim(raz_def, 3) == "anims/dartnew/rail_taunt_spineja_1.jan");
        for (int slot = 0; slot < 8; ++slot) {
            // Only the Dance slot dances, and each slot speaks the line picked for it
            if (slot != 2) {
                PSY_CHECK(CharacterRegistry::select_emote_anim(raz_def, slot).find("/dance") == std::string::npos);
            }
        }
        PSY_CHECK(CharacterRegistry::select_emote_voice_cue(raz_def, 2) == "MIAB007RA");
        PSY_CHECK(CharacterRegistry::select_emote_voice_cue(raz_def, 3) == "BBAP008RA");
        PSY_CHECK(CharacterRegistry::select_emote_voice_cue(raz_def, 4) == "GLRA064RA");
        PSY_CHECK(CharacterRegistry::select_emote_voice(raz_def, 2).bank == "mivoice");
        PSY_CHECK(emote_anim_ticks("anims/dartnew/idle_bowandwave.jan") > emote_anim_ticks("anims/dartnew/dance01.jan"));
        for (const auto& c : CharacterRegistry::builtins()) {
            for (int slot = 0; slot < 8; ++slot) {
                const auto voice = CharacterRegistry::select_emote_voice(c, slot);
                PSY_CHECK(!voice.cue.empty() && voice.cue.find('@') == std::string::npos);
                // A spoken emote is always in that character's own voice
                if (!voice.bank.empty()) {
                    PSY_CHECK(voice.cue.size() == 9 && c.sfx_emote.substr(7, 2) == voice.cue.substr(7));
                }
                const std::string anim = CharacterRegistry::select_emote_anim(c, slot);
                const bool raz_anim = anim.rfind("anims/dartnew/", 0) == 0;
                PSY_CHECK(!anim.empty() && raz_anim == c.uses_raz_rig);
            }
        }

        // Verify LAN discovery beacon serializes & parses has_password + server_name backward-compatibly
        DiscoveredLobby locked_info{};
        locked_info.game_port = 27777;
        locked_info.player_count = 3;
        locked_info.max_players = 16;
        locked_info.gamemode = "king_of_the_mind";
        locked_info.host_level = "CAMA";
        locked_info.host_name = "RazHost";
        locked_info.has_password = true;
        locked_info.server_name = "Whispering Fortress";
        const std::string wire = LanDiscovery::serialize_beacon(locked_info);
        DiscoveredLobby parsed{};
        PSY_CHECK(LanDiscovery::parse_beacon(wire, "192.168.1.10", parsed));
        PSY_CHECK(parsed.has_password);
        PSY_CHECK(parsed.server_name == "Whispering Fortress" && parsed.version == kProtocolVersion);
        PSY_CHECK(!LanDiscovery::parse_beacon("BRAINTUMBLER1|27777|1|16|coop|CAMA|Host|0|Camp|x", "192.168.1.10", parsed));
        // Backward compatibility with legacy 7-field beacons
        DiscoveredLobby legacy{};
        PSY_CHECK(LanDiscovery::parse_beacon("BRAINTUMBLER1|27777|1|16|coop|CAMA|OldHost", "192.168.1.11", legacy));
        PSY_CHECK(!legacy.has_password && legacy.version == 1);

        // Verify Emote Wheel UI + In-Game Masked Password Retry + Varied Per-Map KotM Spawns
        class Feature55Adapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            std::string koth_csv = "1200,10,400;-1400,25,900;650,15,-1300;-900,30,-1100;2100,40,150";
            std::vector<std::string> played_sfx;
            std::vector<std::string> ran_lua;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string& code) override { ran_lua.push_back(code); return true; }
            void play_sound_cue(const std::string& cue) override { played_sfx.push_back(cue); }
            std::string read_koth_map_spots() const override { return koth_csv; }
        };

        Feature55Adapter had, cad;
        CoopNetworkManager hnet, cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        InGameOverlayController overlay;
        ChatOverlayState chat_st{};
        QuickMenuOverlayState menu_st{};

        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_lobby_options("Locked Camp", "psysecret", false);
        PSY_CHECK(hnet.start_host(0, "LockHost"));

        // Client connects WITHOUT password -> rejected with clear "Password required" + triggers in-game prompt!
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "Guest"));
        for (int i = 0; i < 15; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(!cnet.is_connected());
        PSY_CHECK(cnet.needs_password_prompt());
        PSY_CHECK(cnet.last_disconnect_reason().find("Password required") != std::string::npos);

        // In-game overlay auto-opens masked password prompt even while disconnected
        OverlayKeySnapshot k0{};
        overlay.tick(k0, 0.04f, cnet, gm, cad, chat_st, menu_st);
        PSY_CHECK(overlay.is_password_prompt_open());
        PSY_CHECK(chat_st.open && chat_st.mask_input && chat_st.prompt_title == "SERVER PASSWORD REQUIRED");

        // Submitting the correct password reconnects cleanly!
        PSY_CHECK(cnet.submit_retry_password("psysecret", cad));
        for (int i = 0; i < 18; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());
        PSY_CHECK(!cnet.needs_password_prompt());

        // Press B -> opens 8-slice Radial Emote Wheel; number keys 1-9 must NOT hijack PSI power hotkeys,
        // while Arrows/WASD + Enter/Space spins and performs the emote (index 2 = Dance)!
        OverlayKeySnapshot kb{};
        kb.letters['b' - 'a'] = true;
        overlay.tick(kb, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(overlay.is_emote_wheel_open());
        PSY_CHECK(menu_st.emote_wheel.open && menu_st.emote_wheel.labels.size() == 8);
        had.played_sfx.clear();
        had.ran_lua.clear();
        OverlayKeySnapshot k3{};
        k3.digits[3] = true;
        overlay.tick(k3, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(overlay.is_emote_wheel_open());
        OverlayKeySnapshot kemote_right{};
        kemote_right.right = true;
        overlay.tick(kemote_right, 0.04f, hnet, gm, had, chat_st, menu_st);
        overlay.tick(k0, 0.04f, hnet, gm, had, chat_st, menu_st);
        overlay.tick(kemote_right, 0.04f, hnet, gm, had, chat_st, menu_st);
        OverlayKeySnapshot kemote_enter{};
        kemote_enter.enter = true;
        overlay.tick(kemote_enter, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(!overlay.is_emote_wheel_open());
        PSY_CHECK(!had.played_sfx.empty());
        bool saw_dance_anim = false;
        for (const auto& l : had.ran_lua) {
            if (l.find("dartnew/dance01.jan") != std::string::npos) saw_dance_anim = true;
        }
        PSY_CHECK(saw_dance_anim);

        // The key that closed the wheel keeps the player paused until it's released
        PSY_CHECK(overlay.locks_controls());
        overlay.tick(kemote_enter, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(overlay.locks_controls());
        overlay.tick(k0, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(!overlay.locks_controls());

        // Mouse: right picks slot 2 (3 o'clock), down picks slot 4, and a click performs it
        overlay.tick(kb, 0.04f, hnet, gm, had, chat_st, menu_st);
        OverlayKeySnapshot aim{};
        aim.mouse.dx = 80.0f;
        overlay.tick(aim, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(menu_st.emote_wheel.selected_index == 2);
        aim.mouse.dx = 0.0f;
        aim.mouse.dy = 400.0f;
        overlay.tick(aim, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(menu_st.emote_wheel.selected_index == 4);
        OverlayKeySnapshot click{};
        click.mouse.clicked = click.mouse.held = true;
        had.ran_lua.clear();
        overlay.tick(click, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(!overlay.is_emote_wheel_open() && !had.ran_lua.empty() && overlay.locks_controls());
        // A button that never reports its release can't keep the player paused
        click.mouse.clicked = false;
        for (int i = 0; i < 25; ++i) overlay.tick(click, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(!overlay.locks_controls());

        // Right click closes without an emote, and so does switching to another window
        for (const bool lose_focus : {false, true}) {
            overlay.tick(k0, 0.04f, hnet, gm, had, chat_st, menu_st);
            overlay.tick(kb, 0.04f, hnet, gm, had, chat_st, menu_st);
            PSY_CHECK(overlay.is_emote_wheel_open());
            OverlayKeySnapshot stop{};
            stop.focused = !lose_focus;
            stop.mouse.cancelled = !lose_focus;
            had.ran_lua.clear();
            overlay.tick(stop, 0.04f, hnet, gm, had, chat_st, menu_st);
            PSY_CHECK(!overlay.is_emote_wheel_open() && had.ran_lua.empty());
            overlay.tick(k0, 0.04f, hnet, gm, had, chat_st, menu_st);
            PSY_CHECK(!overlay.locks_controls());
        }

        // Varied per-map King of the Mind spawns use scanned map-wide spots (not (0,0,0)!) and rotate across them
        gm.start_king_of_the_mind(hnet, &had, "CAMA", 120.0f, 150);
        const auto& gst = hnet.session().global_sync_table();
        const auto zcount = gst.get("kothZoneCount");
        PSY_CHECK(zcount.has_value() && std::get<std::int64_t>(*zcount) == 5);
        const double x0 = std::get<double>(*gst.get("kothX"));
        const double z0 = std::get<double>(*gst.get("kothZ"));
        PSY_CHECK(std::fabs(x0) > 100.0 || std::fabs(z0) > 100.0);
        // Advance 31 seconds -> hill shifts to a genuinely different map coordinate!
        gm.tick(hnet, 31.0f, &had);
        const double x1 = std::get<double>(*gst.get("kothX"));
        const double z1 = std::get<double>(*gst.get("kothZ"));
        PSY_CHECK(std::fabs(x1 - x0) > 100.0 || std::fabs(z1 - z0) > 100.0);
        // Verify King of the Mind HUD displays dynamic SPOT X/N subtitle
        const ModeHudPanel koth_hud = build_mode_hud_panel(hnet, gm);
        PSY_CHECK(koth_hud.subtitle.find("SPOT ") != std::string::npos);
        PSY_CHECK(koth_hud.subtitle.find("/5") != std::string::npos);

        // Verify In-game character browser modal (F2 -> Browse All Characters) + /char random
        OverlayKeySnapshot kf2{};
        kf2.f2 = true;
        overlay.tick(kf2, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(menu_st.open);
        OverlayKeySnapshot kpage_m{};
        kpage_m.right = true; // Characters are on the third page
        overlay.tick(kpage_m, 0.04f, hnet, gm, had, chat_st, menu_st);
        overlay.tick(OverlayKeySnapshot{}, 0.04f, hnet, gm, had, chat_st, menu_st);
        overlay.tick(kpage_m, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(overlay.menu_page() == 2 && !overlay.is_char_picker_open());
        OverlayKeySnapshot kenter_m{};
        kenter_m.enter = true; // Choose a Character is first
        overlay.tick(kenter_m, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(overlay.is_char_picker_open());
        PSY_CHECK(menu_st.open && menu_st.items.size() == 100);
        PSY_CHECK(menu_st.subtitle.find(" of " + std::to_string(CharacterRegistry::builtins().size())) != std::string::npos);
        OverlayKeySnapshot kright{};
        kright.right = true;
        overlay.tick(kright, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(overlay.selected_menu_index() == 10);
        OverlayKeySnapshot kesc{};
        kesc.escape = true;
        overlay.tick(kesc, 0.04f, hnet, gm, had, chat_st, menu_st);
        PSY_CHECK(!overlay.is_char_picker_open());

        // Every panel keeps its keys from the game, so Esc doesn't also open the pause menu
        const auto press = [&](const OverlayKeySnapshot& k) { overlay.tick(k, 0.04f, hnet, gm, had, chat_st, menu_st); };
        PSY_CHECK(overlay.locks_controls() && !overlay.hides_game_keys()); // Esc is still down
        press(k0);
        PSY_CHECK(!overlay.locks_controls());
        OverlayKeySnapshot kchat{};
        kchat.f3 = true;
        press(kchat);
        PSY_CHECK(overlay.is_chat_open() && overlay.hides_game_keys());
        OverlayKeySnapshot away{};
        away.focused = false;
        press(away);
        PSY_CHECK(overlay.is_chat_open() && !overlay.hides_game_keys());
        press(kesc);
        press(k0);

        // Walking while the menu opens doesn't move its cursor. S, the D-pad and the wheel do after that.
        OverlayKeySnapshot walk = kf2;
        walk.letters['s' - 'a'] = true;
        press(walk);
        walk.f2 = false;
        for (int i = 0; i < 20; ++i) press(walk);
        PSY_CHECK(menu_st.open && overlay.selected_menu_index() == 0);
        press(k0);
        press(walk);
        PSY_CHECK(overlay.selected_menu_index() == 1);
        press(k0);
        OverlayKeySnapshot pad_down{};
        pad_down.pad = kPadDown;
        press(pad_down);
        PSY_CHECK(overlay.selected_menu_index() == 2 && menu_st.footer_hint.find("B CLOSE") != std::string::npos);
        OverlayKeySnapshot wheel_up{};
        wheel_up.mouse.scroll = -1;
        press(wheel_up);
        PSY_CHECK(overlay.selected_menu_index() == 1);

        // B closes it, and the player stays put until B is up. A right click closes it too.
        OverlayKeySnapshot pad_b{};
        pad_b.pad = kPadB;
        press(pad_b);
        PSY_CHECK(!overlay.is_menu_open() && overlay.locks_controls());
        press(k0);
        PSY_CHECK(!overlay.locks_controls());
        press(kf2);
        PSY_CHECK(menu_st.open);
        OverlayKeySnapshot right_click{};
        right_click.mouse.cancelled = true;
        press(right_click);
        PSY_CHECK(!overlay.is_menu_open());

        // Both sticks pressed in open it from a controller. Help is in it, and B goes back to the menu.
        press(k0);
        OverlayKeySnapshot sticks{};
        sticks.pad = kPadSticks;
        press(sticks);
        PSY_CHECK(menu_st.open && menu_st.title.rfind("HOSTING", 0) == 0);
        press(k0);
        OverlayKeySnapshot pad_left{};
        pad_left.pad = kPadLeft;
        for (int i = 0; i < 10 && menu_st.tab_index != 0; ++i) {
            press(pad_left);
            press(k0);
        }
        for (int i = 0; i < 40 && menu_st.items[static_cast<std::size_t>(menu_st.selected_index)] != "Help"; ++i) {
            press(pad_down);
            press(k0);
        }
        OverlayKeySnapshot pad_a{};
        pad_a.pad = kPadA;
        press(pad_a);
        press(k0);
        PSY_CHECK(menu_st.title == "HELP" && menu_st.tabs.size() == 5 && overlay.hides_game_keys());
        press(pad_b);
        press(k0);
        PSY_CHECK(menu_st.title.rfind("HOSTING", 0) == 0);
        press(pad_b);
        press(k0);

        // With a controller, chat shows a keyboard. A types, and only Done sends.
        press(kchat);
        press(k0);
        press(pad_a);
        press(k0);
        PSY_CHECK(chat_st.open && chat_st.input_text == "q" && chat_st.recent_lines.size() >= 6);
        press(pad_b);
        press(k0);
        PSY_CHECK(!overlay.is_chat_open());

        // Our menu makes way for the game's own
        press(k0);
        press(kf2);
        OverlayKeySnapshot paused{};
        paused.focused = false;
        paused.game_menu = true;
        press(paused);
        PSY_CHECK(!overlay.is_menu_open() && !overlay.hides_game_keys());
        press(k0);

        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/char random"));

        cnet.stop();
        hnet.stop();
    }

    // 22. v0.9.58 New Features: Psychic Crown Keep-Away (9th gamemode), Teammate Spectate Mode, and Photo Mode
    {
        class Feature58Adapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            std::string koth_csv = "1200,10,400;-1400,25,900;650,15,-1300;-900,30,-1100;2100,40,150";
            std::vector<std::string> played_sfx;
            std::vector<std::string> ran_lua;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string& code) override { ran_lua.push_back(code); return true; }
            void play_sound_cue(const std::string& cue) override { played_sfx.push_back(cue); }
            std::string read_koth_map_spots() const override { return koth_csv; }
        };

        Feature58Adapter had, cad;
        had.state.position = Vec3{0.0f, 10.0f, 0.0f};
        cad.state.position = Vec3{500.0f, 10.0f, 500.0f};
        CoopNetworkManager hnet, cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        hnet.set_lan_broadcast_enabled(false);
        PSY_CHECK(hnet.start_host(0, "CrownHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "CrownGuest"));
        for (int i = 0; i < 20; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());

        // Switch to Psychic Crown via /mode keep_away and start a 45-pt match
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/mode keep_away"));
        PSY_CHECK(gm.current_mode(hnet) == GameMode::PsychicCrown);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/crownstart CAMA 120 45"));
        PSY_CHECK(gm.round_state(hnet) == RoundState::Active);

        const auto& gst = hnet.session().global_sync_table();
        PSY_CHECK(std::get<std::int64_t>(*gst.get("crownHolderIdx")) == -1);
        const float cx = static_cast<float>(std::get<double>(*gst.get("crownX")));
        const float cy = static_cast<float>(std::get<double>(*gst.get("crownY")));
        const float cz = static_cast<float>(std::get<double>(*gst.get("crownZ")));

        // Host walks onto the unclaimed crown -> claims it & earns +5 pts/s
        had.state.position = Vec3{cx, cy, cz};
        hnet.tick(had, 0.04f);
        gm.tick(hnet, 0.10f, &had);
        PSY_CHECK(std::get<std::int64_t>(*gst.get("crownHolderIdx")) == 0);
        PSY_CHECK(std::get<std::string>(*gst.get("crownHolder")) == "CrownHost");
        gm.tick(hnet, 1.10f, &had);
        const std::int64_t host_pts = std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("score"));
        PSY_CHECK(host_pts == 5);

        // Sync state to Client and verify Psychic Crown HUD & golden CROWN radar blip
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        const ModeHudPanel host_crown_hud = build_mode_hud_panel(hnet, gm);
        PSY_CHECK(host_crown_hud.title.find("PSYCHIC CROWN") != std::string::npos);
        PSY_CHECK(host_crown_hud.role_banner.find("YOU HOLD THE CROWN") != std::string::npos);
        const ModeHudPanel cli_crown_hud = build_mode_hud_panel(cnet, gm);
        PSY_CHECK(cli_crown_hud.role_banner.find("m) (+25)") != std::string::npos);
        bool saw_crown_blip = false;
        for (const auto& bl : cli_crown_hud.radar_blips) {
            if (bl.label == "CROWN") saw_crown_blip = true;
        }
        PSY_CHECK(saw_crown_blip);

        // Wait out 2.5s steal shield, then Client tags Host -> steals crown (+25 pts) and reaches 45 pts first!
        gm.tick(hnet, 2.6f, &had);
        cad.state.position = Vec3{cx + 20.0f, cy, cz};
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        gm.tick(hnet, 0.10f, &had);
        PSY_CHECK(std::get<std::int64_t>(*gst.get("crownHolderIdx")) == 1);
        const std::int64_t cli_pts = std::get<std::int64_t>(*hnet.session().player_sync_table(1).get("score"));
        PSY_CHECK(cli_pts >= 25);
        had.state.position = Vec3{cx + 5000.0f, cy, cz};   // so the host doesn't take it back
        for (int i = 0; i < 20; ++i) hnet.tick(had, 0.04f);
        gm.tick(hnet, 4.1f, &had);
        PSY_CHECK(gm.round_state(hnet) == RoundState::Ended);
        PSY_CHECK(std::get<std::string>(*gst.get("winner")) == "CrownGuest");

        // Teammate Spectate Mode (/spectate -> follows CrownGuest, /spectate off -> stops cleanly)
        had.ran_lua.clear();
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/spectate"));
        PSY_CHECK(hnet.is_spectating());
        PSY_CHECK(hnet.spectate_target_slot() == 1);
        PSY_CHECK(hnet.spectate_target_name() == "CrownGuest");
        hnet.tick(had, 0.04f);
        bool saw_spec_tick = false;
        for (const auto& l : had.ran_lua) {
            if (l.find("__psycoop_spectate_tick(") != std::string::npos) saw_spec_tick = true;
        }
        PSY_CHECK(saw_spec_tick);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/spectate off"));
        PSY_CHECK(!hnet.is_spectating());
        bool saw_spec_stop = false;
        for (const auto& l : had.ran_lua) {
            if (l.find("__psycoop_spectate_stop") != std::string::npos) saw_spec_stop = true;
        }
        PSY_CHECK(saw_spec_stop);

        // Multiplayer Photo Mode (/photo on|off -> toggles ModeHudPanel.photo_mode)
        PSY_CHECK(!hnet.photo_mode());
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/photo on"));
        PSY_CHECK(hnet.photo_mode());
        PSY_CHECK(build_mode_hud_panel(hnet, gm).photo_mode);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/photo off"));
        PSY_CHECK(!hnet.photo_mode());
        PSY_CHECK(!build_mode_hud_panel(hnet, gm).photo_mode);

        // Verify Lua 4.0 spectate helpers exist in shared helper chunks
        std::string lua4;
        for (const char* ch : kSharedLuaHelperChunks) lua4 += ch;
        PSY_CHECK(lua4.find("function __psycoop_spectate_tick(") != std::string::npos);
        PSY_CHECK(lua4.find("function __psycoop_spectate_stop()") != std::string::npos);

        cnet.stop();
        hnet.stop();
    }

    // 23. v0.9.60 Playtest Bug Fixes (Walk Anim, Spawn Voices, Enemy Visibility, CU Domain, Physics) + Floor Is Lava, Scale & Countdown
    {
        // 23a. Static regression guards on all 8 Lua 4.0 chunks:
        //      - NEVER call 0-arg GetPsiBlastCharge() OR GetPlayerPsiBlastCharge() (null EPsiBlastManager crash on startup)
        //      - Voice bank preload supports forceAll=1 on local character switch
        //      - Enemy sync enforces visibility & spawns dynamic enemy proxies
        //      - Collective Unconscious finish wakes CU Domain & calls setEverything
        //      - Physics modifiers apply full root-motion SetEntityAnimSpeedScale & disable PHYSICS_ENHANCED_GRAVITY in low gravity
        std::string all_lua;
        for (const char* ch : kSharedLuaHelperChunks) all_lua += ch;
        PSY_CHECK(all_lua.find("GetPsiBlastCharge(") == std::string::npos);
        PSY_CHECK(all_lua.find("GetPlayerPsiBlastCharge(") == std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_preload_voice_banks(voiceBanks, 2)") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_ensure_npc_proxy") != std::string::npos);
        PSY_CHECK(all_lua.find("function __psycoop_finish_cu_entry()") != std::string::npos);
        PSY_CHECK(all_lua.find("SetEntityDomain") != std::string::npos);
        PSY_CHECK(all_lua.find("PHYSICS_ENHANCED_GRAVITY") != std::string::npos);
        PSY_CHECK(all_lua.find("function __psycoop_set_player_scale(") != std::string::npos);

        // 23b. Live test: Floor Is Lava (10th gamemode), Character Scale, Synced Countdown, and C++-persisted CU entry
        class Feature60Adapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            std::vector<std::string> ran_lua;
            std::vector<std::string> played_sfx;
            int last_scale = 100;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string& code) override { ran_lua.push_back(code); return true; }
            void play_sound_cue(const std::string& cue) override { played_sfx.push_back(cue); }
            void set_player_scale(int scale_pct) override { last_scale = scale_pct; }
        };

        Feature60Adapter had, cad;
        had.state.position = Vec3{0.0f, 0.0f, 0.0f};
        cad.state.position = Vec3{200.0f, 0.0f, 0.0f};
        CoopNetworkManager hnet, cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{}, cfx{};
        hnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(true, false, "CAMA", true, true);
        PSY_CHECK(hnet.start_host(0, "LavaHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "LavaGuest"));
        for (int i = 0; i < 20; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());

        // Collective Unconscious warp from CAMA -> persists in C++ across CASA level reload and calls __psycoop_finish_cu_entry()!
        had.ran_lua.clear();
        PSY_CHECK(hnet.enter_collective_unconscious(had));
        had.level = "CASA";
        for (int i = 0; i < 25; ++i) hnet.tick(had, 0.05f);
        bool saw_cu_finish = false;
        for (const auto& l : had.ran_lua) {
            if (l.find("__psycoop_finish_cu_entry") != std::string::npos) saw_cu_finish = true;
        }
        PSY_CHECK(saw_cu_finish);
        had.level = "CAMA";
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }

        // Character Scale (/tiny -> 55%, /giant -> 160%, /scale normal -> 100%) syncs to Client!
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/tiny"));
        PSY_CHECK(hnet.player_scale_pct() == 55);
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        tick_gamemode_effects(cnet, gm, cad, cfx);
        PSY_CHECK(cnet.player_scale_pct() == 55);
        PSY_CHECK(cad.last_scale == 55);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/giant"));
        PSY_CHECK(hnet.player_scale_pct() == 160);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/scale normal"));
        PSY_CHECK(hnet.player_scale_pct() == 100);

        // Synced Psychic Countdown (/countdown 3 -> banner "3...", then "GO!! GO!! GO!!" -> clears)
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/countdown 3"));
        PSY_CHECK(hnet.countdown_seconds_left() == 3);
        PSY_CHECK(build_mode_hud_panel(hnet, gm).center_alert.find("3...") != std::string::npos);
        for (int i = 0; i < 16; ++i) hnet.tick(had, 0.20f); // 3.2s -> hits GO! (0)
        PSY_CHECK(hnet.countdown_seconds_left() == 0);
        PSY_CHECK(build_mode_hud_panel(hnet, gm).center_alert == "GO!! GO!! GO!!");
        for (int i = 0; i < 10; ++i) hnet.tick(had, 0.25f); // clears back to -1
        PSY_CHECK(hnet.countdown_seconds_left() == -1);

        // 10th Gamemode: Floor Is Lava (/lavastart -> climb high -> wave erupts -> low player eliminated -> high player wins!)
        had.state.position = Vec3{0.0f, 0.0f, 0.0f};
        cad.state.position = Vec3{200.0f, 0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/lavastart CAMA 120"));
        PSY_CHECK(gm.current_mode(hnet) == GameMode::FloorIsLava);
        PSY_CHECK(gm.round_state(hnet) == RoundState::Active);
        PSY_CHECK(build_mode_hud_panel(hnet, gm).center_alert == "GET READY TO CLIMB");
        for (int i = 0; i < 60; ++i) {   // the starting place, then 3, 2, 1, GO
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            gm.tick(hnet, 0.1f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        const ModeHudPanel lava_warn_hud = build_mode_hud_panel(hnet, gm);
        PSY_CHECK(lava_warn_hud.title.find("FLOOR IS LAVA") != std::string::npos);
        PSY_CHECK(lava_warn_hud.role_banner.find("ALTITUDE:") != std::string::npos);

        // Host climbs high (y=250), Guest stays on floor (y=0); advance 6.2s -> Wave 1 erupts -> Guest eliminated -> Host wins!
        had.state.position = Vec3{0.0f, 250.0f, 0.0f};
        cad.state.position = Vec3{200.0f, 0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        gm.tick(hnet, 6.2f, &had);
        PSY_CHECK(gm.round_state(hnet) == RoundState::Ended);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("winner")) == "LavaHost");
        tick_gamemode_effects(hnet, gm, had, hfx);

        cnet.stop();
        hnet.stop();
    }

    // 24. v0.9.61 Audit Bug Fixes + Psychic Freeze Tag (11th Mode), One-Hit KO, Session MVP & Clean Leave Reset
    {
        // 24a. Static Lua 4.0 & Chunk Size regression guards
        std::string all_lua;
        for (const char* ch : kSharedLuaHelperChunks) {
            PSY_CHECK(std::strlen(ch) < 32768u);
            all_lua += ch;
        }
        PSY_CHECK(all_lua.find("AddTutorialBox = function(...)") != std::string::npos);
        PSY_CHECK(all_lua.find("AttachInventoryEntityToPlayer = function(...)") != std::string::npos);
        PSY_CHECK(all_lua.find("__psycoop_last_bank_load_age = -999") != std::string::npos);
        PSY_CHECK(all_lua.find("function __psycoop_cleanup_npc_proxies()") != std::string::npos);
        PSY_CHECK(all_lua.find("function __psycoop_set_one_hit_ko(") != std::string::npos);
        PSY_CHECK(all_lua.find("function __psycoop_set_photo_mode(") != std::string::npos);
        PSY_CHECK(all_lua.find("suf == \"VE\"") != std::string::npos);
        PSY_CHECK(all_lua.find("suf == \"CF\"") != std::string::npos);
        PSY_CHECK(all_lua.find("suf == \"CM\"") != std::string::npos);

        // 24b. Live tests for alias resolution, validation, Freeze Tag, One-Hit KO, MVP & leave reset
        class Audit61Adapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            int last_scale = 100;
            int last_grav = 100;
            int last_spd = 100;
            bool last_one_hit = false;
            bool last_photo = false;
            std::vector<std::string> hud_msgs;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void warp_to_level(const std::string& code) override { level = code; }
            void set_player_scale(int scale_pct) override { last_scale = scale_pct; }
            void set_physics_modifiers(int g, int s) override { last_grav = g; last_spd = s; }
            void set_one_hit_ko(bool enabled) override { last_one_hit = enabled; }
            void set_photo_mode(bool enabled) override { last_photo = enabled; }
            void show_hud_message(const std::string& m) override { hud_msgs.push_back(m); }
        };

        Audit61Adapter had, cad;
        CoopNetworkManager hnet, cnet;
        GameModeManager gm;
        gm.set_random_roles(false);
        GameModeFxState hfx{}, cfx{};
        hnet.set_lan_broadcast_enabled(false);
        cnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(false, false, "CAMA", true, true);
        PSY_CHECK(hnet.start_host(0, "FreezeHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "FreezeGuest"));
        for (int i = 0; i < 20; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());

        // /scale badarg & /countdown badarg must NOT silently mutate state
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/scale bogus"));
        PSY_CHECK(hnet.player_scale_pct() == 100);
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/countdown nope"));
        PSY_CHECK(hnet.countdown_seconds_left() == -1);

        // /lavastart & /crownstart resolve world aliases cleanly (milkman -> MMI1, velvetopia -> BVES)
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/lavastart milkman 90"));
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("arenaLevel")) == "MMI1");
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/crownstart velvetopia 90"));
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("arenaLevel")) == "BVES");
        had.level = "CAMA";
        cad.level = "CAMA";
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }

        // One-Hit KO (/onehit on) syncs from Host to Client
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/onehit on"));
        PSY_CHECK(hnet.one_hit_ko() && had.last_one_hit);
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        tick_gamemode_effects(cnet, gm, cad, cfx);
        PSY_CHECK(cnet.one_hit_ko() && cad.last_one_hit);

        // 11th Gamemode: Psychic Freeze Tag (/freezestart CAMA 90)
        had.state.position = Vec3{0.0f, 0.0f, 0.0f};
        cad.state.position = Vec3{500.0f, 0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/freezestart CAMA 90"));
        PSY_CHECK(gm.current_mode(hnet) == GameMode::FreezeTag);
        PSY_CHECK(gm.round_state(hnet) == RoundState::Active);
        const ModeHudPanel ft_hud = build_mode_hud_panel(hnet, gm);
        PSY_CHECK(ft_hud.title.find("FREEZE TAG") != std::string::npos);

        // Active competitor cannot use /spectate to cheat during Freeze Tag
        PSY_CHECK(!hnet.toggle_spectate(had, ""));

        // Host (Tagger) closes in on Guest (Runner) -> freezes Guest -> all Runners frozen -> TAGGERS win!
        cad.state.position = Vec3{30.0f, 0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        gm.tick(hnet, 0.1f, &had);
        PSY_CHECK(gm.round_state(hnet) == RoundState::Active);   // Runners get a head start
        gm.tick(hnet, 8.1f, &had);
        PSY_CHECK(gm.round_state(hnet) == RoundState::Ended);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("winner")) == "TAGGERS");

        // /mvp reports Session Leaderboard & MVP #1
        had.hud_msgs.clear();
        PSY_CHECK(gm.handle_chat_command(hnet, &had, "/mvp"));
        bool saw_mvp = false;
        for (const auto& m : had.hud_msgs) {
            if (m.find("Session Leaderboard:") != std::string::npos && m.find("MVP #1 FreezeHost") != std::string::npos) {
                saw_mvp = true;
            }
        }
        PSY_CHECK(saw_mvp);

        // Leaving multiplayer cleanly resets scale, physics, one-hit KO, and photo mode
        hnet.set_player_scale_pct(165, &had);
        hnet.set_physics_modifiers(50, 150, &had);
        hnet.set_photo_mode(true, &had);
        hnet.leave_multiplayer(had);
        PSY_CHECK(had.last_scale == 100);
        PSY_CHECK(had.last_grav == 100 && had.last_spd == 100);
        PSY_CHECK(!had.last_one_hit && !had.last_photo);

        cnet.stop();
        hnet.stop();
    }

    // 24y. The host checks a client's world events, collected items and progression before
    //      applying, saving or relaying them to everyone else.
    {
        class CheckAdapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            std::vector<WorldEvent> applied;
            std::vector<std::string> collected;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void warp_to_level(const std::string& code) override { level = code; }
            void apply_remote_world_event(const WorldEvent& ev) override { applied.push_back(ev); }
            void mark_remote_entity_collected(const std::string& name) override { collected.push_back(name); }
        };
        CheckAdapter had, cad;
        CoopNetworkManager hnet, cnet;
        hnet.set_lan_broadcast_enabled(false);
        cnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(false, false, "CAMA", true, true);
        PSY_CHECK(hnet.start_host(0, "CheckHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "CheckGuest"));
        cad.level = "CASA";
        auto pump = [&](int n) {
            for (int i = 0; i < n; ++i) {
                hnet.tick(had, 0.04f);
                cnet.tick(cad, 0.04f);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
        };
        pump(25);
        PSY_CHECK(cnet.is_connected());
        PSY_CHECK(hnet.session().network_players()[cnet.local_global_index()].level_code == "CASA");
        auto host_saw = [&](const std::string& key) {
            for (const auto& ev : had.applied) {
                if (ev.key == key) return true;
            }
            return false;
        };

        // Normal co-op events still go through.
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::SavedVar, "CA", "bLodgeDoorOpen", "1", true}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EntityMessage, "CASA", "LodgeDoor", "Open", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::InventoryItem, "CASA", "Duster", "Global.Props.CobwebDuster", false}));
        // These don't: a per-player save key, a level the sender isn't in, a message the bridge
        // never relays, and an item that isn't a prop.
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::SavedVar, "Global", "maxLives", "99", true}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EntityDestroy, "CAMA", "CampGate", "", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EntityMessage, "CASA", "Lili", "Teleport", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::InventoryItem, "CASA", "Boss", "global.characters.Linda", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::InventoryItem, "CASA", "Odd", "x.y.props.Thing", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EntityMessage, "CASA", "PsyCoopPuppet_1", "Kill", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EntityDestroy, "CASA", "Dart", "", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::InventoryItem, "CASA", "Salts", "global.collectibles.SmellingSalts", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::InventoryItem, "CASA", "PsyCoopPuppet_3", "global.collectibles.SmellingSalts", false}));
        pump(10);
        // The host is in CAMA, so it only stores the CASA door message; the count shows it was kept.
        PSY_CHECK(host_saw("bLodgeDoorOpen") && host_saw("Duster") && host_saw("Salts"));
        PSY_CHECK(!host_saw("maxLives") && !host_saw("Boss") && !host_saw("Odd") && !host_saw("PsyCoopPuppet_3"));
        PSY_CHECK(hnet.world_event_count() == 4);

        // Goals need a script-style name.
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::GoalActivate, "", "Find the brain!", "", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::GoalActivate, "", "FindTheBrain", "", false}));
        pump(8);
        PSY_CHECK(host_saw("FindTheBrain") && !host_saw("Find the brain!"));
        PSY_CHECK(hnet.world_event_count() == 5);

        // With the host in the same level: hits must be game-sized, and a revive must name a
        // connected player in that level.
        had.level = "CASA";
        pump(10);
        had.applied.clear();
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EnemyDamage, "CASA", "Censor01", "3", true}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EnemyDamage, "CASA", "Censor02", "99999", true}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EnemyDamage, "CASA", "Censor03", "hl:2", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EnemyDamage, "CASA", "Censor04", "hl:-5", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EnemyDamage, "CASA", "Censor05", "nan", true}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::EnemyDamage, "CASA", "Censor06", "melee", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::ReviveAction, "CASA", "UP", "7", false}));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::ReviveAction, "CASA", "WARP", "0", false}));
        pump(10);
        auto host_applied = [&](WorldEventKind kind, const std::string& key) {
            for (const auto& ev : had.applied) {
                if (ev.kind == kind && ev.key == key) return true;
            }
            return false;
        };
        PSY_CHECK(host_applied(WorldEventKind::EnemyDamage, "Censor01") && host_applied(WorldEventKind::EnemyDamage, "Censor03") &&
                  host_applied(WorldEventKind::EnemyDamage, "Censor06"));
        PSY_CHECK(!host_applied(WorldEventKind::EnemyDamage, "Censor02") && !host_applied(WorldEventKind::EnemyDamage, "Censor04") &&
                  !host_applied(WorldEventKind::EnemyDamage, "Censor05"));
        PSY_CHECK(!host_applied(WorldEventKind::ReviveAction, "UP") && !host_applied(WorldEventKind::ReviveAction, "WARP"));
        PSY_CHECK(cnet.publish_world_event(WorldEvent{WorldEventKind::ReviveAction, "CASA", "UP", "0", false}));
        pump(8);
        PSY_CHECK(host_applied(WorldEventKind::ReviveAction, "UP"));

        // A burst far beyond normal play is cut off.
        for (int i = 0; i < 120; ++i) {
            cnet.publish_world_event(WorldEvent{WorldEventKind::GoalActivate, "", "FloodGoal" + std::to_string(i), "", false});
        }
        pump(10);
        PSY_CHECK(hnet.world_event_count() < 5 + 120);

        // A collected item scores once. Sending it again, or with an id that isn't its name's hash, does nothing.
        (void)hnet.drain_collected_records();
        PSY_CHECK(cnet.publish_collected_entity("CASA", "FigmentBunch07"));
        pump(8);
        PSY_CHECK(hnet.drain_collected_records().size() == 1);
        EntityState again{};
        again.entity_id = hash_entity_name("FigmentBunch07");
        again.level_code = "CASA";
        again.flags = kEntityCollected;
        again.revision = 9;
        again.entity_name = "FigmentBunch07";
        cnet.publish_entity_state(again);
        EntityState forged = again;
        forged.entity_id = 12345;
        forged.entity_name = "FigmentBunch08";
        forged.revision = 1;
        cnet.publish_entity_state(forged);
        EntityState puppet = again;
        puppet.entity_name = "PsyCoopPuppet_2";
        puppet.entity_id = hash_entity_name(puppet.entity_name);
        puppet.revision = 1;
        cnet.publish_entity_state(puppet);
        pump(8);
        PSY_CHECK(hnet.drain_collected_records().empty());

        // Progression from a peer stays within what the game can hold.
        SavedProgression big{};
        big.psi_rank = 65535;
        big.unlocked_powers = 0xFFFFFFFFu;
        big.collected_brains_mask = 0xFFFFFFFFu;
        cnet.publish_saved_progression(big);
        pump(8);
        PSY_CHECK(hnet.saved_progression().psi_rank == 101);
        PSY_CHECK(hnet.saved_progression().unlocked_powers == kPsiAll);
        PSY_CHECK(hnet.saved_progression().collected_brains_mask == (1u << 19) - 1u);

        cnet.stop();
        hnet.stop();
    }

    // 24z. Mode rules reach Psychic Crown, mode/rule votes wait for the round to end,
    //      /chaos off restores the host's own settings, and mid-round joiners sit out.
    {
        class RulesAdapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void warp_to_level(const std::string& code) override { level = code; }
        };
        RulesAdapter had, cad, lad;
        CoopNetworkManager hnet, cnet, lnet;
        GameModeManager hgm, cgm;
        hgm.set_random_roles(false);
        cgm.set_random_roles(false);
        hnet.set_lan_broadcast_enabled(false);
        cnet.set_lan_broadcast_enabled(false);
        lnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(false, false, "CAMA", true, true);
        PSY_CHECK(hnet.start_host(0, "RulesHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "RulesGuest"));
        cad.state.position = Vec3{900.0f, 0.0f, 0.0f};
        auto pump = [&](int n, bool with_late) {
            for (int i = 0; i < n; ++i) {
                hnet.tick(had, 0.04f);
                cnet.tick(cad, 0.04f);
                if (with_late) lnet.tick(lad, 0.04f);
                hgm.tick(hnet, 0.04f, &had);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
        };
        pump(20, false);
        PSY_CHECK(cnet.is_connected());
        auto& g = hnet.session().global_sync_table();

        // The host's round length and score goal now apply to Psychic Crown.
        GameModeRules rules;
        rules.round_time_sec = 240.0f;
        rules.score_goal = 400;
        hgm.configure_rules(rules);
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/crownstart"));
        PSY_CHECK(hgm.current_mode(hnet) == GameMode::PsychicCrown);
        PSY_CHECK(std::get<std::int64_t>(*g.get("scoreGoal")) == 400);
        PSY_CHECK(std::get<std::int64_t>(*g.get("timer")) == 240);

        // A mode vote can't start while the round runs.
        cnet.session().player_sync_table(cnet.local_global_index()).set("voteReq", std::string("mode:hot_potato:7"));
        pump(10, false);
        {
            auto va = g.get("voteActive");
            PSY_CHECK(!va || !std::holds_alternative<bool>(*va) || !std::get<bool>(*va));
        }
        PSY_CHECK(hgm.current_mode(hnet) == GameMode::PsychicCrown);
        PSY_CHECK(hgm.round_in_progress(hnet));
        // Nor can a mutator flip PvP mid-round.
        PSY_CHECK(hnet.friendly_fire());
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos 1"));
        PSY_CHECK(hgm.last_chaos_mutator() == 0);
        PSY_CHECK(hnet.friendly_fire());
        PSY_CHECK(hgm.stop_round(hnet, &had));
        PSY_CHECK(!hgm.round_in_progress(hnet));

        // A rule vote that started before a round and passes during it applies once the round ends.
        const bool collision_before = hnet.player_collision();
        PSY_CHECK(cgm.handle_chat_command(cnet, &cad, "/vote rule collision"));
        pump(12, false);
        PSY_CHECK(std::get<bool>(*g.get("voteActive")) == true);
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/crownstart"));
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/yes"));
        pump(12, false);
        PSY_CHECK(std::get<bool>(*g.get("voteActive")) == false);
        PSY_CHECK(hnet.player_collision() == collision_before);
        PSY_CHECK(hgm.stop_round(hnet, &had));
        pump(2, false);
        PSY_CHECK(hnet.player_collision() == !collision_before);
        hnet.set_player_collision(false, &had);

        // /chaos off with no mutator on changes nothing.
        hnet.set_physics_modifiers(90, 110, &had);
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos off"));
        PSY_CHECK(hnet.gravity_pct() == 90 && hnet.player_speed_pct() == 110);

        // /chaos off puts back what the host had set, not hard-coded defaults.
        hnet.set_player_collision(true, &had);
        hnet.set_friendly_fire(true, &had);
        hnet.set_physics_modifiers(80, 120, &had);
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos 1"));
        PSY_CHECK(hnet.gravity_pct() == 50 && !hnet.friendly_fire());
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos 4"));
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos off"));
        PSY_CHECK(hnet.player_collision() && hnet.friendly_fire());
        PSY_CHECK(hnet.gravity_pct() == 80 && hnet.player_speed_pct() == 120);
        PSY_CHECK(!hnet.one_hit_ko());
        // Switching to Co-op or Boss Rush ends a mutator too.
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos 4"));
        PSY_CHECK(hnet.one_hit_ko());
        hgm.set_mode(hnet, GameMode::BossRush, &had);
        PSY_CHECK(!hnet.one_hit_ko());
        PSY_CHECK(hgm.last_chaos_mutator() == 0);
        PSY_CHECK(hnet.gravity_pct() == 80);
        hgm.set_mode(hnet, GameMode::Coop, &had);

        // A player who joins Floor Is Lava mid-round sits it out instead of arriving alive.
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/lavastart"));
        PSY_CHECK(hgm.current_mode(hnet) == GameMode::FloorIsLava);
        PSY_CHECK(hgm.round_in_progress(hnet));
        PSY_CHECK(lnet.start_client("127.0.0.1", hnet.local_port(), "LateGuest"));
        lad.state.position = Vec3{-900.0f, 0.0f, 0.0f};
        pump(20, true);
        PSY_CHECK(lnet.is_connected());
        const std::uint8_t late_idx = lnet.local_global_index();
        PSY_CHECK(std::get<bool>(*hnet.session().player_sync_table(late_idx).get("isCaught")) == true);
        PSY_CHECK(std::get<bool>(*hnet.session().player_sync_table(cnet.local_global_index()).get("isCaught")) == false);
        // The next round includes them.
        PSY_CHECK(hgm.stop_round(hnet, &had));
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/lavastart"));
        pump(4, true);
        PSY_CHECK(std::get<bool>(*hnet.session().player_sync_table(late_idx).get("isCaught")) == false);
        PSY_CHECK(hgm.stop_round(hnet, &had));

        lnet.stop();
        cnet.stop();
        hnet.stop();
    }

    // 25. v0.9.62 Expanded Features: Psychic Hot Potato (12th Mode), Party Chaos Mutators,
    //     Random Party Mode & Multiplayer Lobby Map/Mode Voting
    {
        class Expanded62Adapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            int last_scale = 100;
            int last_grav = 100;
            int last_spd = 100;
            bool last_one_hit = false;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            bool execute_game_lua(const std::string&) override { return true; }
            void warp_to_level(const std::string& code) override { level = code; }
            void set_player_scale(int scale_pct) override { last_scale = scale_pct; }
            void set_physics_modifiers(int g, int s) override { last_grav = g; last_spd = s; }
            void set_one_hit_ko(bool enabled) override { last_one_hit = enabled; }
        };

        Expanded62Adapter had, cad;
        CoopNetworkManager hnet, cnet;
        GameModeManager hgm, cgm;
        hgm.set_random_roles(false);
        cgm.set_random_roles(false);
        hnet.set_lan_broadcast_enabled(false);
        cnet.set_lan_broadcast_enabled(false);
        hnet.configure_world_entry(false, false, "CAMA", true, true);
        PSY_CHECK(hnet.start_host(0, "PotatoHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "PotatoGuest"));
        had.state.position = Vec3{0.0f, 0.0f, 0.0f};
        cad.state.position = Vec3{600.0f, 0.0f, 0.0f};
        for (int i = 0; i < 20; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(cnet.is_connected());

        // 25a. 12th Gamemode: Psychic Hot Potato (/potatostart CAMA 10)
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/potatostart CAMA 10"));
        PSY_CHECK(hgm.current_mode(hnet) == GameMode::HotPotato);
        PSY_CHECK(hgm.round_state(hnet) == RoundState::Active);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("potatoHolder")) == "PotatoHost");
        const ModeHudPanel hp_hud = build_mode_hud_panel(hnet, hgm);
        PSY_CHECK(hp_hud.title.find("HOT POTATO") != std::string::npos);

        // Expire 1.5s pass shield while apart, then move Guest within 145 units to pass the bomb!
        hgm.tick(hnet, 1.6f, &had);
        cad.state.position = Vec3{50.0f, 0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        hgm.tick(hnet, 0.1f, &had);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("potatoHolder")) == "PotatoGuest");
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("score")) == 20);
        PSY_CHECK(std::get<bool>(*hnet.session().player_sync_table(1).get("isSeeker")) == true);

        // Separate players and let remaining fuse (~8.3s) detonate Guest -> Host wins!
        cad.state.position = Vec3{600.0f, 0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        hgm.tick(hnet, 9.0f, &had);
        PSY_CHECK(hgm.round_state(hnet) == RoundState::Ended);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("winner")) == "PotatoHost");
        PSY_CHECK(std::get<bool>(*hnet.session().player_sync_table(1).get("isCaught")) == true);
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("score")) == 200);
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("wins")) == 1);

        // 25b. Party Chaos Mutators (/chaos 1 -> Moon Giants, /chaos 4 -> Glass Cannon, /chaos off)
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos 1"));
        PSY_CHECK(hnet.gravity_pct() == 50 && hnet.player_scale_pct() == 160);
        PSY_CHECK(had.last_grav == 50 && had.last_scale == 160);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("chaosMutator")).find("MOON GIANTS") != std::string::npos);

        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos 4"));
        PSY_CHECK(hnet.player_speed_pct() == 150 && hnet.one_hit_ko() && had.last_one_hit);

        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/chaos off"));
        PSY_CHECK(hnet.gravity_pct() == 100 && hnet.player_speed_pct() == 100 && hnet.player_scale_pct() == 100);
        PSY_CHECK(!hnet.one_hit_ko() && !had.last_one_hit);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("chaosMutator")).empty());

        // 25c. Random Party Mode (/randommode never repeats current mode and never picks Coop)
        const GameMode before_roll = hgm.current_mode(hnet);
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/randommode"));
        const GameMode after_roll = hgm.current_mode(hnet);
        PSY_CHECK(after_roll != before_roll && after_roll != GameMode::Coop);

        // 25d. Multiplayer Lobby Map & Mode Voting (with Host allowlist hardening)
        // Untrusted raw mode name from client must be rejected
        cnet.session().player_sync_table(cnet.local_global_index()).set("voteReq", std::string("mode:bogus_exploit:1"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        {
            auto va = hnet.session().global_sync_table().get("voteActive");
            PSY_CHECK(!va || !std::holds_alternative<bool>(*va) || !std::get<bool>(*va));
        }

        // Client proposes a legitimate world warp vote: /vote milkman -> Host votes /yes -> both warp to MMI1!
        PSY_CHECK(cgm.handle_chat_command(cnet, &cad, "/vote milkman"));
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(std::get<bool>(*hnet.session().global_sync_table().get("voteActive")) == true);
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("voteYes")) == 1);
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("voteNeeded")) == 2);

        ModeHudPanel hud_vote{};
        populate_teammate_radar(hud_vote, hnet, hgm);
        PSY_CHECK(hud_vote.center_alert.find("VOTE:") != std::string::npos);

        // Host votes YES -> majority reached (2/2) -> warps both Host and Client to MMI1!
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/yes"));
        for (int i = 0; i < 14; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(std::get<bool>(*hnet.session().global_sync_table().get("voteActive")) == false);
        PSY_CHECK(had.level == "MMI1");
        PSY_CHECK(cad.level == "MMI1");

        // 26. v0.9.64 Party Playlist & Auto-Rotation (/playlist chaos, /nextmode, /playlist off) (#65)
        had.level = "CAMA";
        cad.level = "CAMA";
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/playlist skip hunt"));   // it would leave camp
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/playlist chaos"));
        PSY_CHECK(hgm.is_party_playlist_enabled() && hgm.is_party_playlist_chaos());
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("playlistMode")) == "CHAOS");
        PSY_CHECK(build_coop_status_line(hnet, hgm).find("PLAYLIST+CHAOS") != std::string::npos);

        // Start Hot Potato, end it, then advance past the podium timer -> auto-rotates mode + rolls Chaos!
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/potatostart CAMA 8"));
        hgm.tick(hnet, 8.5f, &had);
        PSY_CHECK(hgm.round_state(hnet) == RoundState::Ended);
        const GameMode ended_mode = hgm.current_mode(hnet);
        hgm.tick(hnet, 30.5f, &had);
        PSY_CHECK(hgm.current_mode(hnet) != ended_mode);
        PSY_CHECK(hgm.current_mode(hnet) != GameMode::Coop);
        PSY_CHECK(!std::get<std::string>(*hnet.session().global_sync_table().get("chaosMutator")).empty());

        // /nextmode advances immediately to another party mode
        const GameMode before_skip = hgm.current_mode(hnet);
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/nextmode"));
        PSY_CHECK(hgm.current_mode(hnet) != before_skip);

        // /playlist off disables cleanly
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/playlist off"));
        PSY_CHECK(!hgm.is_party_playlist_enabled());
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("playlistMode")).empty());

        // 27. v0.9.65 HUD Preferences (/radar, /compacthud & brain-tumbler.ini parsing) (#67)
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/mode coop"));
        had.level = "CAMA";
        cad.level = "CAMA";
        for (int i = 0; i < 6; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(hnet.show_radar() && !hnet.compact_hud());
        {
            const ModeHudPanel p_def = build_mode_hud_panel(hnet, hgm);
            PSY_CHECK(!p_def.hotkey_strip.empty());
            PSY_CHECK(p_def.show_radar && !p_def.radar_blips.empty());
        }
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/radar off"));
        PSY_CHECK(!hnet.show_radar());
        {
            const ModeHudPanel p_norad = build_mode_hud_panel(hnet, hgm);
            PSY_CHECK(!p_norad.show_radar && p_norad.radar_blips.empty());
        }
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/radar on"));
        PSY_CHECK(hnet.show_radar());

        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/compacthud on"));
        PSY_CHECK(hnet.compact_hud());
        {
            const ModeHudPanel p_cmp = build_mode_hud_panel(hnet, hgm);
            PSY_CHECK(p_cmp.hotkey_strip.empty());
            PSY_CHECK(build_coop_status_line(hnet, hgm).find("LEAVE MP") == std::string::npos);
        }
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/compacthud off"));
        PSY_CHECK(!hnet.compact_hud());
        PSY_CHECK(build_coop_status_line(hnet, hgm).find("LEAVE MP") != std::string::npos);

        // 28. v0.9.66 In-World 1v1 Psychic Duels (/duel, /accept, /decline, KO & FF restore)
        had.state.health = 10;
        cad.state.health = 10;
        hnet.set_friendly_fire(false, &had);
        for (int i = 0; i < 6; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const std::int64_t score_before_duel = std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("score"));
        const std::int64_t wins_before_duel = std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("wins"));
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/duel PotatoGuest"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("duelState")) == 1);
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("duelP2")) == 1);
        {
            ModeHudPanel cp{};
            populate_teammate_radar(cp, cnet, cgm);
            PSY_CHECK(cp.center_alert.find("DUEL CHALLENGE") != std::string::npos);
        }

        // Guest accepts -> PvP turns ON, duelState becomes 2
        PSY_CHECK(cgm.handle_chat_command(cnet, &cad, "/accept"));
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("duelState")) == 2);
        PSY_CHECK(hnet.friendly_fire());

        // Guest drops to 0 HP -> Host wins (+50 pts, +1W) and friendly_fire restores cleanly to false!
        cad.state.health = 0;
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("duelState")) == 0);
        PSY_CHECK(!hnet.friendly_fire());
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("score")) == score_before_duel + 50);
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("wins")) == wins_before_duel + 1);

        // 29. v0.9.67 Deep Bug-Audit Regressions
        {
            // (a) start_host() must preserve configured player_scale_pct from brain-tumbler.ini
            CoopNetworkManager scale_host;
            scale_host.configure_player_scale(160);
            PSY_CHECK(scale_host.start_host(0, "ScaleHost"));
            PSY_CHECK(scale_host.player_scale_pct() == 160);
            scale_host.stop();
        }

        // (b) Client cannot spoof "isDowned" via SyncTableDelta
        hnet.session().player_sync_table(1).set("isDowned", false);
        cnet.session().player_sync_table(1).set("isDowned", true);
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        {
            auto dv = hnet.session().player_sync_table(1).get("isDowned");
            PSY_CHECK(!dv.has_value() || !std::holds_alternative<bool>(*dv) || !std::get<bool>(*dv));
        }

        // (c) Duplicate /vote is rejected while a vote is active, and vote banner shows on STMU
        // Drain the 3-2-1-GO! duel countdown from section 28 so countdown does not shadow the vote banner
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.45f);
            cnet.tick(cad, 0.45f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(hnet.countdown_seconds_left() < 0);
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/vote lava"));
        for (int i = 0; i < 6; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(std::get<bool>(*hnet.session().global_sync_table().get("voteActive")));
        const std::int64_t first_vid = std::get<std::int64_t>(*hnet.session().global_sync_table().get("voteId"));
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/vote freeze"));
        had.level = "STMU";
        hnet.tick(had, 0.04f);
        {
            ModeHudPanel stmu_p{};
            populate_teammate_radar(stmu_p, hnet, hgm);
            PSY_CHECK(stmu_p.center_alert.find("VOTE:") != std::string::npos);
        }
        had.level = "CAMA";
        // Guest votes /no -> vote fails cleanly and no queued duplicate vote fires
        PSY_CHECK(cgm.handle_chat_command(cnet, &cad, "/no"));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(!std::get<bool>(*hnet.session().global_sync_table().get("voteActive")));
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("voteId")) == first_vid);

        // (d) Non-numeric duelReq ("abc:99") is rejected; pending duel cancels cleanly if player changes area
        cad.state.health = 10;
        cnet.session().player_sync_table(1).set("duelReq", std::string("abc:99"));
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("duelState")) == 0);
        const std::string host_name = hnet.session().network_players()[0].display_name;
        PSY_CHECK(cgm.handle_chat_command(cnet, &cad, "/duel " + host_name));
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("duelState")) == 1);
        cad.level = "MMI1";
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("duelState")) == 0);
        cad.level = "CAMA";

        // (e) stop_round() clears Boss Rush sync keys cleanly
        hgm.start_boss_rush(hnet, &had, 0);
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("bossStage")) >= 1);
        PSY_CHECK(hgm.stop_round(hnet, &had));
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().global_sync_table().get("bossStage")) == 0);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("bossStageName")).empty());
        // Drain Boss Rush warp packet on Client before returning both to CAMA
        for (int i = 0; i < 4; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        // (f) Hot Potato roster has no duplicate [SEEKER] [BOMB], and < 2 players returns cleanly to Waiting
        had.level = "CAMA";
        cad.level = "CAMA";
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        hgm.start_hot_potato(hnet, &had, "CAMA", 15.0f);
        for (int i = 0; i < 6; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        {
            const auto rlines = build_coop_roster_lines(hnet, hgm);
            bool saw_bomb = false;
            for (const auto& rl : rlines) {
                if (rl.find("[BOMB]") != std::string::npos) saw_bomb = true;
                PSY_CHECK(rl.find("[SEEKER] [BOMB]") == std::string::npos);
            }
            PSY_CHECK(saw_bomb);
        }
        cnet.stop();
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(hgm.round_state(hnet) == RoundState::Waiting);
        PSY_CHECK(std::get<std::string>(*hnet.session().global_sync_table().get("potatoHolder")).empty());

        // (g) /leave resets GameModeManager session state (playlist, votes, duels)
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/playlist on"));
        PSY_CHECK(hgm.is_party_playlist_enabled());
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/leave"));
        PSY_CHECK(!hgm.is_party_playlist_enabled());
        PSY_CHECK(hnet.role() == NetworkRole::Disconnected);

        // (h) Lua 4.0 bridge chunks contain no __psycoop_local_fx typo
        for (const char* chunk : kSharedLuaHelperChunks) {
            PSY_CHECK(std::strstr(chunk, "__psycoop_local_fx") == nullptr);
        }

        hnet.stop();
    }

    // 30. v0.9.71 Per-Mode 3-Slot PSI Power Loadouts, Battle Royale Sky-Drop & Shrinking Safe Zone,
    //     Free-Roam Hangout Mode, and Bobby Zilch / Raz "Eh, eh-eh!" Taunt Emote
    {
        // (a) Verify recommended_loadout() across modes and key roles
        const auto hide_hider = GameModeManager::recommended_loadout(GameMode::HideAndSeek, false);
        const auto hide_seeker = GameModeManager::recommended_loadout(GameMode::HideAndSeek, true);
        PSY_CHECK(hide_hider.primary == PsiPowerId::Invisibility &&
                  hide_hider.slot2 == PsiPowerId::Levitation && hide_hider.slot3 == PsiPowerId::Confusion);
        PSY_CHECK(hide_seeker.primary == PsiPowerId::Clairvoyance &&
                  hide_seeker.slot2 == PsiPowerId::Levitation && hide_seeker.slot3 == PsiPowerId::PsiBlast);
        const auto br_kit = GameModeManager::recommended_loadout(GameMode::BattleRoyale, false);
        PSY_CHECK(br_kit.primary == PsiPowerId::PsiBlast &&
                  br_kit.slot2 == PsiPowerId::Levitation && br_kit.slot3 == PsiPowerId::Shield);
        const auto fr_kit = GameModeManager::recommended_loadout(GameMode::FreeRoam, false);
        PSY_CHECK(fr_kit.primary == PsiPowerId::Levitation &&
                  fr_kit.slot2 == PsiPowerId::PsiBlast && fr_kit.slot3 == PsiPowerId::Telekinesis);
        const auto coop_kit = GameModeManager::recommended_loadout(GameMode::Coop, false);
        PSY_CHECK(coop_kit.primary == PsiPowerId::Levitation);

        // (b) Verify Battle Royale Sky-Drop -> Active Shrinking Safe Zone -> Elimination -> Winner lifecycle
        //     plus automatic 3-slot loadout dispatch and Free-Roam Hangout mode!
        class V0971Adapter final : public EngineAdapter {
        public:
            std::string level = "CAMA";
            PlayerState state{};
            int loadout_calls = 0;
            int last_p1 = -1, last_p2 = -1, last_p3 = -1;
            int sky_drop_on_calls = 0;
            int sky_drop_off_calls = 0;
            bool sky_drop_active = false;
            bool enemies_attack_state = true;
            std::string last_sound_cue;
            std::string last_emote_lua;
            bool initialize() override { return true; }
            void shutdown() override {}
            std::string get_current_level_code() const override { return level; }
            PlayerState read_local_player_state() const override { return state; }
            bool ensure_remote_puppet(std::uint8_t, CharacterId) override { return true; }
            void update_remote_puppet(std::uint8_t, const PlayerState&) override {}
            void despawn_remote_puppet(std::uint8_t) override {}
            void apply_saved_progression(const SavedProgression&) override {}
            void play_sound_cue(const std::string& cue) override { last_sound_cue = cue; }
            void play_priority_sound_cue(const std::string& cue) override { last_sound_cue = cue; }
            void set_enemies_attack(bool enabled) override { enemies_attack_state = enabled; }
            bool execute_game_lua(const std::string& code) override {
                if (code.find("__psycoop_local_emote_fx") != std::string::npos) {
                    last_emote_lua = code;
                }
                return true;
            }
            void set_power_loadout(int p1, int p2, int p3, bool) override {
                ++loadout_calls;
                last_p1 = p1;
                last_p2 = p2;
                last_p3 = p3;
            }
            void set_sky_drop_mode(bool active, const Vec3&) override {
                sky_drop_active = active;
                if (active) ++sky_drop_on_calls;
                else ++sky_drop_off_calls;
            }
        };

        V0971Adapter had;
        V0971Adapter cad;
        had.state.health = 10;
        cad.state.health = 10;
        CoopNetworkManager hnet;
        CoopNetworkManager cnet;
        GameModeManager hgm;
        hgm.set_random_roles(false);
        GameModeManager cgm;
        cgm.set_random_roles(false);
        GameModeFxState hfx{};
        GameModeFxState cfx{};
        hnet.set_lan_broadcast_enabled(false);
        PSY_CHECK(hnet.start_host(0, "BRHost"));
        PSY_CHECK(cnet.start_client("127.0.0.1", hnet.local_port(), "BRGuest"));
        for (int i = 0; i < 12; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(cnet.is_connected());

        // Switch to Free-Roam Hangout via /hangout -> unlocks powers, items, Hub Portal, all 48 maps,
        // auto-enables Peaceful Mode + animal-friendly wildlife rules, and equips Free-Roam 3-slot kit
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/hangout"));
        PSY_CHECK(hgm.current_mode(hnet) == GameMode::FreeRoam);
        PSY_CHECK(hnet.unlock_all_powers() && hnet.unlock_all_items() &&
                  hnet.hub_warp_portal() && hnet.are_all_areas_unlocked());
        PSY_CHECK(!hnet.enemies_attack() && !hnet.attack_passive_animals() && hnet.peaceful_aggressive_animals());
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, hgm, had, hfx);
            tick_gamemode_effects(cnet, cgm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(!had.enemies_attack_state && !cad.enemies_attack_state && !cnet.enemies_attack());
        // Host toggles enemies back ON via /peaceful off -> syncs to Client!
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/peaceful off"));
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, hgm, had, hfx);
            tick_gamemode_effects(cnet, cgm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(hnet.enemies_attack() && cnet.enemies_attack() && had.enemies_attack_state && cad.enemies_attack_state);
        PSY_CHECK(had.loadout_calls >= 1 && had.last_p1 == static_cast<int>(PsiPowerId::Levitation));
        PSY_CHECK(cad.loadout_calls >= 1 && cad.last_p1 == static_cast<int>(PsiPowerId::Levitation));

        // Start Battle Royale via /brstart -> enters RoundState::Hiding (Sky Drop!), enables sky drop, equips BR kit
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/brstart"));
        PSY_CHECK(hgm.current_mode(hnet) == GameMode::BattleRoyale);
        PSY_CHECK(hgm.round_state(hnet) == RoundState::Hiding);
        for (int i = 0; i < 8; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            tick_gamemode_effects(hnet, hgm, had, hfx);
            tick_gamemode_effects(cnet, cgm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(had.sky_drop_active && cad.sky_drop_active);
        PSY_CHECK(had.last_p1 == static_cast<int>(PsiPowerId::PsiBlast) &&
                  had.last_p2 == static_cast<int>(PsiPowerId::Levitation) &&
                  had.last_p3 == static_cast<int>(PsiPowerId::Shield));
        {
            const ModeHudPanel br_hud = build_mode_hud_panel(hnet, hgm);
            PSY_CHECK(br_hud.subtitle.find("SKY DROP") != std::string::npos);
            PSY_CHECK(br_hud.role_banner.find("[WASD]") != std::string::npos);
        }

        // Advance past 12s Sky Drop -> Active shrinking Safe Zone with PvP enabled!
        for (int i = 0; i < 32; ++i) {
            hgm.tick(hnet, 0.45f, &had);
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            tick_gamemode_effects(hnet, hgm, had, hfx);
            tick_gamemode_effects(cnet, cgm, cad, cfx);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        PSY_CHECK(hgm.round_state(hnet) == RoundState::Active);
        PSY_CHECK(!had.sky_drop_active && !cad.sky_drop_active);
        PSY_CHECK(hnet.friendly_fire());

        // Guest eliminated (0 HP) -> Host wins Last Mind Standing (+150 pts) and PvP restores cleanly!
        cad.state.health = 0;
        for (int i = 0; i < 10; ++i) {
            hnet.tick(had, 0.04f);
            cnet.tick(cad, 0.04f);
            hgm.tick(hnet, 0.04f, &had);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        PSY_CHECK(hgm.round_state(hnet) == RoundState::Ended);
        PSY_CHECK(!hnet.friendly_fire());
        PSY_CHECK(std::get<std::int64_t>(*hnet.session().player_sync_table(0).get("score")) >= 150);

        // (c) Verify Bobby Zilch & Raz "Eh, eh-eh!" Taunt emote cues & animations via send_wheel_emote()
        hnet.set_local_character(CharacterId::BobbyZilch, &had);
        had.last_sound_cue.clear();
        had.last_emote_lua.clear();
        PSY_CHECK(hnet.send_wheel_emote(3, had)); // Slot 3 = Taunt
        PSY_CHECK(had.last_sound_cue == "BBLI009BZ");
        PSY_CHECK(had.last_emote_lua.find("anims/bobby/a_taunt01.jan") != std::string::npos);

        hnet.tick(had, 1.5f); // Clear 1.2s emote voice cooldown
        hnet.set_local_character(CharacterId::Raz, &had);
        had.last_sound_cue.clear();
        had.last_emote_lua.clear();
        PSY_CHECK(hnet.send_wheel_emote(3, had)); // Slot 3 = Taunt
        PSY_CHECK(had.last_sound_cue == "BBAP008RA");
        PSY_CHECK(had.last_emote_lua.find("anims/dartnew/rail_taunt_spineja_1.jan") != std::string::npos);

        // (d) Verify /loadout command re-equips the active mode's 3-slot kit
        const int before_loadouts = had.loadout_calls;
        PSY_CHECK(hgm.handle_chat_command(hnet, &had, "/loadout"));
        PSY_CHECK(had.loadout_calls == before_loadouts + 1);

        cnet.leave_multiplayer(cad);
        hnet.stop();
    }

    // Issue #94: PsyNet 2 auth lockout must key on peer link.id, not attacker-supplied client_nonce
    {
        RelayServer relay;
        PSY_CHECK(relay.start(0));
        const Endpoint relay_ep{"127.0.0.1", relay.local_port()};

        SecAdapter host_ad;
        CoopNetworkManager host;
        host.set_lan_broadcast_enabled(false);
        host.configure_lobby_options("Locked PsyNet", "SuperSecret94", true);
        host.configure_relay("127.0.0.1", relay.local_port(), "LOCK94");
        PSY_CHECK(host.start_host(0, "HostRaz"));

        UdpTransport att_sock;
        PSY_CHECK(att_sock.bind(0));
        PsyNet att_link;
        PSY_CHECK(att_link.start(att_sock, relay_ep, "LOCK94", false));

        auto pump = [&]() {
            relay.poll_once();
            host.tick(host_ad, 0.02f);
            ReceivedDatagram d;
            while (att_sock.poll_receive(d)) {
                att_link.input(d.payload);
            }
            att_link.tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        };

        Endpoint host_peer{};
        for (int i = 0; i < 400; ++i) {
            pump();
            host_peer = att_link.host_address();
            if (host_peer.port != 0) break;
        }
        PSY_CHECK(host_peer.port != 0);

        auto send_hello_and_recv_reject = [&](std::uint32_t nonce, const std::string& pw) -> std::string {
            PacketWriter w;
            w.write_header(PacketHeader{0x5043, kPacketFormat, PacketType::HandshakeHello, 0, 0});
            w.write_string("Attacker");
            w.write_string("CAMA");
            w.write_u16(static_cast<std::uint16_t>(CharacterId::Raz));
            w.write_string(hash_lobby_password(pw));
            w.write_u32(nonce);
            w.write_u8(0);
            w.write_u16(kProtocolVersion);
            w.finalize_header();
            att_link.send(host_peer, w.bytes());

            for (int i = 0; i < 200; ++i) {
                pump();
                ReceivedDatagram resp;
                while (att_link.poll(resp)) {
                    PacketReader r(resp.payload.data(), resp.payload.size());
                    const PacketHeader hdr = r.read_header();
                    if (r.ok() && hdr.type == PacketType::HandshakeReject) {
                        return r.read_string();
                    }
                }
            }
            return {};
        };

        for (std::uint32_t k = 1; k <= 5; ++k) {
            const std::string reason = send_hello_and_recv_reject(1000u + k, "WrongPass" + std::to_string(k));
            PSY_CHECK(reason.find("Incorrect server password") != std::string::npos);
        }

        // 6th attempt with a fresh client_nonce (and even the right password) must still be locked out
        const std::string locked = send_hello_and_recv_reject(9999u, "SuperSecret94");
        PSY_CHECK(locked.find("Too many failed password attempts") != std::string::npos);

        host.stop();
        relay.stop();
    }

    std::cout << "test_security passed\n";
    return 0;
}
