cmake_minimum_required(VERSION 3.20)
project(brain-tumbler-multiplayer VERSION 1.12.0 LANGUAGES C CXX)

# Shown on the brain, so players can see which version is running.
# Brain Tumbler's version also has the build number in test builds. See scripts/label_build.py.
set(BRAIN_TUMBLER_PRODUCT "${CMAKE_CURRENT_SOURCE_DIR}/brain-tumbler/platforms/shared/product.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BRAIN_TUMBLER_PRODUCT}")
file(READ "${BRAIN_TUMBLER_PRODUCT}" BRAIN_TUMBLER_JSON)
string(JSON BRAIN_TUMBLER_VERSION GET "${BRAIN_TUMBLER_JSON}" version)
add_compile_definitions(MULTIPLAYER_VERSION="${PROJECT_VERSION}" BRAIN_TUMBLER_VERSION="${BRAIN_TUMBLER_VERSION}")

include(FetchContent)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Visual Studio builds one file of a project at a time without this
if (MSVC)
    add_compile_options(/MP)
endif()

option(BRAIN_TUMBLER_BUILD_TESTS "Build unit tests for brain_tumbler_core" ON)
option(BRAIN_TUMBLER_BUILD_DLL "Build the Windows/macOS-Wine x86 dinput8.dll proxy" ${WIN32})
option(BRAIN_TUMBLER_BUILD_LINUX_PRELOAD "Build the 32-bit Linux LD_PRELOAD adapter (.so) for native GOG/Steam Psychonauts" OFF)
option(BRAIN_TUMBLER_BUILD_MACOS_DYLIB "Build the 64-bit x86_64 macOS DYLD_INSERT_LIBRARIES adapter (.dylib) for native GOG Psychonauts.app" ${APPLE})

if (BRAIN_TUMBLER_BUILD_LINUX_PRELOAD AND UNIX AND NOT APPLE)
    add_compile_options(-m32)
    add_link_options(-m32)
endif()

FetchContent_Declare(juice
    URL https://codeload.github.com/paullouisageneau/libjuice/tar.gz/v1.7.6
    URL_HASH SHA256=eeff67ebd5c163e219d93dc1957ec0c60bf9d9e3df5fcf4e7560fdd71d4db062
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR unused)
FetchContent_Declare(hydrogen
    URL https://codeload.github.com/jedisct1/libhydrogen/tar.gz/05d569efd91bde52f722f29b5937df99c75d22bc
    URL_HASH SHA256=ed7396161899b010cab7297051d9ca1d34f9b6def4855c01bc54d7ccc2bdd99b
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR unused)
# The PsyNet server, shared with other games: https://github.com/coreydwillis/psynet-server
FetchContent_Declare(psynet_server
    URL https://codeload.github.com/coreydwillis/psynet-server/tar.gz/abc0b14ae585e243006b5f7c60403ae9ae638242
    URL_HASH SHA256=80a1e92b8bb00544cf207cfc539bb358b4d45835a954304d443d9021086eef6d
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(juice hydrogen psynet_server)
set(NO_TESTS ON)
set(NO_SERVER ON)
set(BUILD_SHARED_LIBS OFF)
add_subdirectory("${juice_SOURCE_DIR}" "${juice_BINARY_DIR}" EXCLUDE_FROM_ALL)
add_library(psynet_crypto STATIC "${hydrogen_SOURCE_DIR}/hydrogen.c")
target_include_directories(psynet_crypto PUBLIC "${hydrogen_SOURCE_DIR}")
set_target_properties(juice-static psynet_crypto PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)

add_subdirectory("${psynet_server_SOURCE_DIR}" "${psynet_server_BINARY_DIR}" EXCLUDE_FROM_ALL)

# Embedded MIT Lua 5.4.7 runtime for sandboxed community mods (#3).
# Compiled with hidden symbol visibility so ZERO lua_* symbols are ever exported
# into Psychonauts' process (which links its own legacy Lua 4.0 runtime).
FetchContent_Declare(
    lua54
    URL https://www.lua.org/ftp/lua-5.4.7.tar.gz
    URL_HASH SHA256=9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(lua54)

set(BRAIN_TUMBLER_LUA54_SOURCES
    ${lua54_SOURCE_DIR}/src/lapi.c
    ${lua54_SOURCE_DIR}/src/lauxlib.c
    ${lua54_SOURCE_DIR}/src/lbaselib.c
    ${lua54_SOURCE_DIR}/src/lcode.c
    ${lua54_SOURCE_DIR}/src/lcorolib.c
    ${lua54_SOURCE_DIR}/src/lctype.c
    ${lua54_SOURCE_DIR}/src/ldebug.c
    ${lua54_SOURCE_DIR}/src/ldo.c
    ${lua54_SOURCE_DIR}/src/ldump.c
    ${lua54_SOURCE_DIR}/src/lfunc.c
    ${lua54_SOURCE_DIR}/src/lgc.c
    ${lua54_SOURCE_DIR}/src/llex.c
    ${lua54_SOURCE_DIR}/src/lmathlib.c
    ${lua54_SOURCE_DIR}/src/lmem.c
    ${lua54_SOURCE_DIR}/src/lobject.c
    ${lua54_SOURCE_DIR}/src/lopcodes.c
    ${lua54_SOURCE_DIR}/src/lparser.c
    ${lua54_SOURCE_DIR}/src/lstate.c
    ${lua54_SOURCE_DIR}/src/lstring.c
    ${lua54_SOURCE_DIR}/src/lstrlib.c
    ${lua54_SOURCE_DIR}/src/ltable.c
    ${lua54_SOURCE_DIR}/src/ltablib.c
    ${lua54_SOURCE_DIR}/src/ltm.c
    ${lua54_SOURCE_DIR}/src/lundump.c
    ${lua54_SOURCE_DIR}/src/lutf8lib.c
    ${lua54_SOURCE_DIR}/src/lvm.c
    ${lua54_SOURCE_DIR}/src/lzio.c
)
add_library(brain_tumbler_lua54 STATIC ${BRAIN_TUMBLER_LUA54_SOURCES})
target_include_directories(brain_tumbler_lua54 PUBLIC ${lua54_SOURCE_DIR}/src)
set_target_properties(brain_tumbler_lua54 PROPERTIES
    C_STANDARD 99
    C_VISIBILITY_PRESET hidden
    POSITION_INDEPENDENT_CODE ON
)
if (NOT MSVC)
    target_compile_options(brain_tumbler_lua54 PRIVATE -w)
endif()

# Core platform-independent networking, sync, gamemode, Lua 5.4 mod host, and adapter interfaces
add_library(brain_tumbler_core STATIC
    src/core/session.cpp
    src/mods/gamemode_manager.cpp
    src/mods/gamemode_scavenger_hunt.cpp
    src/mods/gamemode_team_modes.cpp
    src/mods/lua_mod_host.cpp
    src/net/discord_presence.cpp
    src/ui/clipboard.cpp
    src/net/lan_discovery.cpp
    src/net/network_manager.cpp
    src/net/menu_players.cpp
    src/net/online_lobbies.cpp
    src/net/psynet.cpp
    src/net/udp_transport.cpp
    src/sync/sync_table.cpp
)
set_target_properties(brain_tumbler_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(brain_tumbler_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(brain_tumbler_core PRIVATE brain_tumbler_lua54 juice-static psynet_crypto)

if (WIN32)
    target_compile_definitions(brain_tumbler_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(brain_tumbler_core PUBLIC ws2_32)
endif()

if (MSVC)
    target_compile_options(brain_tumbler_core PRIVATE /W4)
else()
    target_compile_options(brain_tumbler_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Phase 1 Windows & macOS (CrossOver/Whisky/Wine) x86 drop-in dinput8.dll proxy
if (BRAIN_TUMBLER_BUILD_DLL)
    add_library(braintumbler SHARED
        src/core/dll_main.cpp
        src/core/dinput8.def
    )
    set_target_properties(braintumbler PROPERTIES OUTPUT_NAME "dinput8")
    target_link_libraries(braintumbler PRIVATE brain_tumbler_core user32 gdi32)
endif()

# Phase 1 Native Linux 32-bit LD_PRELOAD adapter (targets unstripped GOG/Steam ELF binary)
if (BRAIN_TUMBLER_BUILD_LINUX_PRELOAD AND UNIX AND NOT APPLE)
    add_library(braintumbler SHARED
        src/adapter/linux_preload_adapter.cpp
    )
    target_link_libraries(braintumbler PRIVATE brain_tumbler_core dl)
    target_link_options(braintumbler PRIVATE -Wl,--exclude-libs,ALL)
endif()

# Phase 1 Native macOS 64-bit x86_64 dylib adapter (targets unstripped 2021+ GOG Psychonauts.app)
if (BRAIN_TUMBLER_BUILD_MACOS_DYLIB AND APPLE)
    add_library(braintumbler SHARED
        src/adapter/macos_dylib_adapter.cpp
    )
    target_link_libraries(braintumbler PRIVATE brain_tumbler_core "-framework CoreFoundation" "-framework AppKit" objc)
endif()

# The PsyNet server under the name the launchers start for Local Relay (#5)
add_executable(brain_tumbler_relay "${psynet_server_SOURCE_DIR}/src/main.cpp")
target_link_libraries(brain_tumbler_relay PRIVATE psynet::relay)

if (BRAIN_TUMBLER_BUILD_TESTS)
    enable_testing()

    add_executable(test_sync_table tests/test_sync_table.cpp)
    target_link_libraries(test_sync_table PRIVATE brain_tumbler_core)
    add_test(NAME test_sync_table COMMAND test_sync_table)

    add_executable(test_net_protocol tests/test_net_protocol.cpp)
    target_link_libraries(test_net_protocol PRIVATE brain_tumbler_core)
    add_test(NAME test_net_protocol COMMAND test_net_protocol)

    add_executable(test_loopback_session tests/test_loopback_session.cpp)
    target_link_libraries(test_loopback_session PRIVATE brain_tumbler_core)
    add_test(NAME test_loopback_session COMMAND test_loopback_session)

    add_executable(test_gamemode_and_resilience tests/test_gamemode_and_resilience.cpp)
    target_link_libraries(test_gamemode_and_resilience PRIVATE brain_tumbler_core psynet::relay)
    add_test(NAME test_gamemode_and_resilience COMMAND test_gamemode_and_resilience)

    add_executable(test_discovery_and_entities tests/test_discovery_and_entities.cpp)
    target_link_libraries(test_discovery_and_entities PRIVATE brain_tumbler_core)
    add_test(NAME test_discovery_and_entities COMMAND test_discovery_and_entities)

    add_executable(test_win32_scanner tests/test_win32_scanner.cpp)
    target_link_libraries(test_win32_scanner PRIVATE brain_tumbler_core)
    add_test(NAME test_win32_scanner COMMAND test_win32_scanner)

    add_executable(test_psynet tests/test_psynet.cpp)
    target_link_libraries(test_psynet PRIVATE brain_tumbler_core psynet::relay)
    add_test(NAME test_psynet_ice COMMAND test_psynet)
    add_test(NAME test_psynet_relay COMMAND test_psynet relay)
    set_tests_properties(test_psynet_relay PROPERTIES ENVIRONMENT "BRAIN_TUMBLER_RELAY_ONLY=1")

    add_executable(test_relay_server tests/test_relay_server.cpp)
    target_link_libraries(test_relay_server PRIVATE brain_tumbler_core psynet::relay)
    add_test(NAME test_relay_server COMMAND test_relay_server)

    add_executable(test_peer_channel tests/test_peer_channel.cpp)
    target_link_libraries(test_peer_channel PRIVATE brain_tumbler_core)
    add_test(NAME test_peer_channel COMMAND test_peer_channel)
    add_executable(test_party_modes tests/test_party_modes.cpp)
    target_link_libraries(test_party_modes PRIVATE brain_tumbler_core)
    add_test(NAME test_party_modes COMMAND test_party_modes)

    add_executable(test_game_rules tests/test_game_rules.cpp)
    target_link_libraries(test_game_rules PRIVATE brain_tumbler_core brain_tumbler_lua54)
    add_test(NAME test_game_rules COMMAND test_game_rules)

    add_executable(test_host_migration tests/test_host_migration.cpp)
    target_link_libraries(test_host_migration PRIVATE brain_tumbler_core psynet::relay)
    add_test(NAME test_host_migration COMMAND test_host_migration)

    add_executable(test_security tests/test_security.cpp)
    target_link_libraries(test_security PRIVATE brain_tumbler_core psynet::relay)
    add_test(NAME test_security COMMAND test_security)
    if(MSVC)
        # Its main() holds dozens of sessions of about 21 KB each, more than the 1 MB Windows gives
        target_link_options(test_security PRIVATE /STACK:8388608)
    endif()

    add_executable(test_dedicated_server tests/test_dedicated_server.cpp)
    target_link_libraries(test_dedicated_server PRIVATE brain_tumbler_core)
    add_test(NAME test_dedicated_server COMMAND test_dedicated_server)
    add_executable(test_discord_presence tests/test_discord_presence.cpp)
    target_link_libraries(test_discord_presence PRIVATE brain_tumbler_core psynet::relay)
    add_test(NAME test_discord_presence COMMAND test_discord_presence)

    add_executable(test_lua_mod_host tests/test_lua_mod_host.cpp)
    target_link_libraries(test_lua_mod_host PRIVATE brain_tumbler_core)
    add_test(NAME test_lua_mod_host COMMAND test_lua_mod_host)

    add_executable(test_overlay_mouse tests/test_overlay_mouse.cpp)
    target_link_libraries(test_overlay_mouse PRIVATE brain_tumbler_core brain_tumbler_lua54)
    add_test(NAME test_overlay_mouse COMMAND test_overlay_mouse)

    add_executable(test_coop_scenes tests/test_coop_scenes.cpp)
    target_link_libraries(test_coop_scenes PRIVATE brain_tumbler_core brain_tumbler_lua54)
    add_test(NAME test_coop_scenes COMMAND test_coop_scenes)

    add_executable(test_character_fit tests/test_character_fit.cpp)
    target_link_libraries(test_character_fit PRIVATE brain_tumbler_core brain_tumbler_lua54)
    add_test(NAME test_character_fit COMMAND test_character_fit)

    add_executable(test_brain_menu tests/test_brain_menu.cpp)
    target_link_libraries(test_brain_menu PRIVATE brain_tumbler_core brain_tumbler_lua54 psynet::relay)
    add_test(NAME test_brain_menu COMMAND test_brain_menu)
    # Listens on the real LAN discovery port, which tests that host a game also open
    set_tests_properties(test_brain_menu PROPERTIES RUN_SERIAL TRUE)

    add_executable(test_hosting_file tests/test_hosting_file.cpp)
    target_link_libraries(test_hosting_file PRIVATE brain_tumbler_core)
    add_test(NAME test_hosting_file COMMAND test_hosting_file
             ${CMAKE_CURRENT_SOURCE_DIR}/brain-tumbler/brain_tumbler/core/hosting-options.json
             ${CMAKE_CURRENT_SOURCE_DIR}/brain-tumbler/tests/hosting-setup-mistakes.json)

    add_executable(test_decomp_adapter tests/test_decomp_adapter.cpp)
    target_link_libraries(test_decomp_adapter PRIVATE brain_tumbler_core)
    add_test(NAME test_decomp_adapter COMMAND test_decomp_adapter)

    # The network fixtures use assert for both setup and verification.
    # Keep them active on test targets only, without leaking into production targets.
    set(BRAIN_TUMBLER_TEST_TARGETS
        test_sync_table
        test_net_protocol
        test_loopback_session
        test_gamemode_and_resilience
        test_discovery_and_entities
        test_win32_scanner
        test_psynet
        test_relay_server
        test_security
        test_dedicated_server
        test_hosting_file
        test_game_rules
        test_discord_presence
        test_lua_mod_host
        test_decomp_adapter
        test_overlay_mouse
        test_character_fit
        test_coop_scenes
    )
    foreach(test_target IN LISTS BRAIN_TUMBLER_TEST_TARGETS)
        if (MSVC)
            target_compile_options(${test_target} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${test_target} PRIVATE -UNDEBUG)
        endif()
    endforeach()
endif()
