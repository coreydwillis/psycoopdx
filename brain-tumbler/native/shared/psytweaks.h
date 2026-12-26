/*
 * Runs tweaks.lua in the game's own script engine. Shared by the Linux, macOS and Windows
 * hooks, which find the Lua functions and call psytweaks_run once per frame.
 */
#ifndef PSYTWEAKS_H
#define PSYTWEAKS_H

#include <string.h>

#include "tweaks_lua.h"

typedef struct PsyLua {
    int  (*gettop)(void *L);
    void (*settop)(void *L, int index);
    void (*getglobal)(void *L, const char *name);
    int  (*type)(void *L, int index);
    int  (*dostring)(void *L, const char *code);
} PsyLua;

/* Lua 4.0's lua_type result for nil. */
#define PSY_LUA_TNIL 1

/* ",name,name," or empty when every tweak is off. */
static char g_psy_tweaks[512] = "";

/* Set by a library once the game can't write saves. A leftover level doesn't start without it. */
static int g_psy_saves_blocked = 0;

/* Copies a "name,name" list. Only lowercase letters, digits, '_' and ',' are kept, so the
 * value can't close the Lua string that it is placed in. */
static void psytweaks_configure(const char *list) {
    size_t n = 0;
    g_psy_tweaks[0] = '\0';
    if (!list || !*list) return;
    g_psy_tweaks[n++] = ',';
    for (; *list && n + 2 < sizeof(g_psy_tweaks); list++) {
        char c = *list;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == ',') {
            g_psy_tweaks[n++] = c;
        }
    }
    if (n == 1) {
        g_psy_tweaks[0] = '\0';
        return;
    }
    g_psy_tweaks[n++] = ',';
    g_psy_tweaks[n] = '\0';
}

static int psytweaks_enabled(void) {
    return g_psy_tweaks[0] != '\0';
}

/* True when the list has a leftover level to start. */
static int psytweaks_cut_level(void) {
    return strstr(g_psy_tweaks, ",cut_level_") != NULL;
}

/* Returns 1 after running the tick, 0 when there was nothing to do yet, and -1 when the
 * script did not load. */
static int psytweaks_run(const PsyLua *lua, void *L) {
    int top, loaded, ready, rc = 0;
    if (!lua->gettop || !lua->settop || !lua->getglobal || !lua->type || !lua->dostring || !L) return 0;

    top = lua->gettop(L);
    lua->getglobal(L, "Global");
    ready = lua->type(L, -1) != PSY_LUA_TNIL;
    lua->getglobal(L, "PsyLauncherTick");
    loaded = lua->type(L, -1) != PSY_LUA_TNIL;
    lua->settop(L, top);
    if (!ready) return 0;

    if (!loaded) {
        char set[sizeof(g_psy_tweaks) + 64];
        strcpy(set, "PsyLauncherTweaks = \"");
        strcat(set, g_psy_tweaks);
        strcat(set, "\"");
        if (g_psy_saves_blocked) strcat(set, " PsyLauncherSavesBlocked = 1");
        rc = lua->dostring(L, set);
        if (rc == 0) rc = lua->dostring(L, PSY_TWEAKS_LUA);
    }
    if (rc == 0) rc = lua->dostring(L, "PsyLauncherTick()");
    lua->settop(L, top);
    return rc == 0 ? 1 : -1;
}

#endif
