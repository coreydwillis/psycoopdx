/*
 * psygraphics_d3d9.dll: Optional 32-bit Windows Direct3D 9 graphics enhancer for Psychonauts (2005).
 *
 * Installed as <game_dir>/d3d9.dll only when enhanced graphics options are enabled in
 * Brain Tumbler, and removed automatically when all options return to default.
 * Never overwrites third-party d3d9.dll wrappers (identified via PSYGRAPHICS_D3D9_PROXY_V1).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../shared/psytweaks.h"

/* Marker inspected by Brain Tumbler before installing/removing d3d9.dll */
extern "C" __declspec(dllexport) const char PSYGRAPHICS_PROXY_SIGNATURE[] = "PSYGRAPHICS_D3D9_PROXY_V1";

enum LodMode {
    LOD_DEFAULT = 0,
    LOD_EXTENDED = 1,
    LOD_ULTRA = 2,
    LOD_MAX = 3,
};

enum FogMode {
    FOG_DEFAULT = 0,
    FOG_FAR = 1,
    FOG_MINIMAL = 2,
    FOG_OFF = 3,
};

static HMODULE g_real_d3d9 = nullptr;
static bool    g_cfg_loaded = false;
static bool    g_logged_present = false;
static bool    g_logged_engine = false;
static int     g_present_count = 0;

static int   g_lod_mode = LOD_DEFAULT;
static float g_draw_dist_scale = 1.0f;
static int   g_fog_mode = FOG_DEFAULT;
static int   g_af_level = 0;
static int   g_msaa_samples = 0;
static float g_mip_bias = 0.0f;
static int   g_fov_override = 0;
static int   g_blur_quality = 1;
static int   g_shadow_res = 1;
static int   g_alpha_to_cov = 0;
static int   g_trilinear = 0;
static int   g_no_bloom = 0;
static int   g_no_motion_blur = 0;
static int   g_cam_no_auto_level = 0;
static int   g_cam_no_auto_level_patched = 0;

/* Gameplay options and original-game fixes (shared/tweaks/tweaks.lua) */
static PsyLua g_lua = {};
static bool   g_tweaks_failed = false;
static DWORD  g_tweaks_last_ms = 0;
static DWORD  g_main_thread_id = 0;
/* GameApp member that holds the script engine's lua_State */
static const size_t OFF_LUA_STATE = 0x9a3c;

static int   g_blur_tex_upscaled = 0;
static int   g_shadow_tex_upscaled = 0;

static bool  g_d3d_alpha_test_on = false;
static bool  g_d3d_alpha_blend_on = false;
static bool  g_d3d_zwrite_on = true;
static DWORD g_d3d_alpha_func = D3DCMP_GREATER;
static DWORD g_d3d_alpha_ref = 0;
static bool  g_d3d_atoc_active = false;

/* Dynamically scanned Psychonauts.exe engine pointers & offsets (zero hardcoded addresses) */
typedef void *(__thiscall *fn_GameApp_GetCurrentCamera)(void *app);
typedef void *(__thiscall *fn_GameApp_GetCameraChannel)(void *app, unsigned int idx);
typedef float (__thiscall *fn_ECamera_GetFieldOfView)(void *cam);
typedef void  (__thiscall *fn_ECamera_SetFieldOfView)(void *cam, float fov, float secs, float a, float b);

static bool  g_engine_scan_done = false;
static bool  g_engine_resolved = false;
static void **g_game_app_ptr = nullptr;
static size_t g_off_scene_mgr = 0;
static size_t g_off_freeze_mgr = 0;
static fn_GameApp_GetCurrentCamera g_fn_get_current_camera = nullptr;
static fn_GameApp_GetCameraChannel g_fn_get_camera_channel = nullptr;
static fn_ECamera_GetFieldOfView   g_fn_get_fov = nullptr;
static fn_ECamera_SetFieldOfView   g_fn_set_fov = nullptr;

/* Per-scene / per-manager tracking so multipliers never compound frame-over-frame */
static void *g_last_farz_scene = nullptr;
static float g_last_applied_farz = 0.0f;
static void *g_last_fog_scene = nullptr;
static float g_last_fog_near = 0.0f;
static float g_last_fog_far = 0.0f;
static void *g_last_cull_scene = nullptr;
static float g_last_cull_max = 0.0f;
static float g_last_cull_min = 0.0f;
static void *g_last_freeze_mgr = nullptr;
static float g_last_thaw_sq = 0.0f;
static float g_last_freeze_sq = 0.0f;

typedef IDirect3D9 *(WINAPI *fn_Direct3DCreate9)(UINT);
typedef HRESULT (WINAPI *fn_Direct3DCreate9Ex)(UINT, IDirect3D9Ex **);
typedef int     (WINAPI *fn_D3DPERF_BeginEvent)(D3DCOLOR, LPCWSTR);
typedef int     (WINAPI *fn_D3DPERF_EndEvent)(void);
typedef void    (WINAPI *fn_D3DPERF_SetMarker)(D3DCOLOR, LPCWSTR);
typedef void    (WINAPI *fn_D3DPERF_SetRegion)(D3DCOLOR, LPCWSTR);
typedef BOOL    (WINAPI *fn_D3DPERF_QueryRepeatFrame)(void);
typedef void    (WINAPI *fn_D3DPERF_SetOptions)(DWORD);
typedef DWORD   (WINAPI *fn_D3DPERF_GetStatus)(void);

typedef HRESULT (STDMETHODCALLTYPE *fn_CreateDevice)(
    IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **
);
typedef HRESULT (STDMETHODCALLTYPE *fn_Reset)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);
typedef HRESULT (STDMETHODCALLTYPE *fn_Present)(
    IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *
);
typedef HRESULT (STDMETHODCALLTYPE *fn_CreateTexture)(
    IDirect3DDevice9 *, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9 **, HANDLE *
);
typedef HRESULT (STDMETHODCALLTYPE *fn_SetTransform)(IDirect3DDevice9 *, D3DTRANSFORMSTATETYPE, const D3DMATRIX *);
typedef HRESULT (STDMETHODCALLTYPE *fn_SetRenderState)(IDirect3DDevice9 *, D3DRENDERSTATETYPE, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *fn_SetSamplerState)(IDirect3DDevice9 *, DWORD, D3DSAMPLERSTATETYPE, DWORD);

static fn_CreateDevice    orig_CreateDevice = nullptr;
static fn_Reset           orig_Reset = nullptr;
static fn_Present         orig_Present = nullptr;
static fn_CreateTexture   orig_CreateTexture = nullptr;
static fn_SetTransform    orig_SetTransform = nullptr;
static fn_SetRenderState  orig_SetRenderState = nullptr;
static fn_SetSamplerState orig_SetSamplerState = nullptr;

static void get_game_dir_w(wchar_t *out, size_t out_sz) {
    DWORD n = GetModuleFileNameW(nullptr, out, (DWORD)out_sz);
    if (n == 0 || n >= out_sz) {
        out[0] = L'\0';
        return;
    }
    wchar_t *slash = wcsrchr(out, L'\\');
    if (slash) *slash = L'\0';
}

static void write_diag_log(const char *msg, bool truncate) {
    wchar_t dir[MAX_PATH];
    get_game_dir_w(dir, MAX_PATH);
    if (!dir[0]) return;
    wchar_t path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\psygraphics.log", dir);
    FILE *fp = nullptr;
    if (_wfopen_s(&fp, path, truncate ? L"w" : L"a") != 0 || !fp) return;
    fputs(msg, fp);
    fclose(fp);
}

static void apply_kv(const char *key, const char *val) {
    if (!key || !val || !*val) return;
    if (_stricmp(key, "PSY_GFX_LOD") == 0) {
        if (_stricmp(val, "max") == 0) g_lod_mode = LOD_MAX;
        else if (_stricmp(val, "ultra") == 0) g_lod_mode = LOD_ULTRA;
        else if (_stricmp(val, "extended") == 0) g_lod_mode = LOD_EXTENDED;
        else g_lod_mode = LOD_DEFAULT;
    } else if (_stricmp(key, "PSY_GFX_DRAW_DIST") == 0) {
        float f = (float)atof(val);
        if (f >= 1.0f && f <= 4.0f) g_draw_dist_scale = f;
        else if (f == 0.0f) g_draw_dist_scale = 1.0f;
    } else if (_stricmp(key, "PSY_GFX_FOG") == 0) {
        if (_stricmp(val, "off") == 0) g_fog_mode = FOG_OFF;
        else if (_stricmp(val, "minimal") == 0) g_fog_mode = FOG_MINIMAL;
        else if (_stricmp(val, "far") == 0) g_fog_mode = FOG_FAR;
        else g_fog_mode = FOG_DEFAULT;
    } else if (_stricmp(key, "PSY_GFX_AF") == 0) {
        int n = atoi(val);
        if (n == 0 || n == 2 || n == 4 || n == 8 || n == 16) g_af_level = n;
    } else if (_stricmp(key, "PSY_GFX_MSAA") == 0) {
        int n = atoi(val);
        if (n == 0 || n == 2 || n == 4 || n == 8) g_msaa_samples = n;
    } else if (_stricmp(key, "PSY_GFX_MIP_BIAS") == 0) {
        float f = (float)atof(val);
        if (f >= -2.0f && f <= 1.0f) g_mip_bias = f;
    } else if (_stricmp(key, "PSY_GFX_FOV") == 0) {
        int n = atoi(val);
        if (n == 0 || (n >= 75 && n <= 120)) g_fov_override = n;
    } else if (_stricmp(key, "PSY_GFX_BLUR_QUALITY") == 0) {
        int n = atoi(val);
        if (n == 0) g_blur_quality = 1;
        else if (n == 1 || n == 2 || n == 4 || n == 8) g_blur_quality = n;
    } else if (_stricmp(key, "PSY_GFX_SHADOW_RES") == 0) {
        int n = atoi(val);
        if (n == 0) g_shadow_res = 1;
        else if (n == 1 || n == 2 || n == 4 || n == 8) g_shadow_res = n;
    } else if (_stricmp(key, "PSY_GFX_ALPHA_TO_COV") == 0) {
        g_alpha_to_cov = (atoi(val) != 0) ? 1 : 0;
    } else if (_stricmp(key, "PSY_GFX_TRILINEAR") == 0) {
        g_trilinear = (atoi(val) != 0) ? 1 : 0;
    } else if (_stricmp(key, "PSY_GFX_NO_BLOOM") == 0) {
        g_no_bloom = (atoi(val) != 0) ? 1 : 0;
    } else if (_stricmp(key, "PSY_GFX_NO_MOTION_BLUR") == 0) {
        g_no_motion_blur = (atoi(val) != 0) ? 1 : 0;
    } else if (_stricmp(key, "PSY_CAM_NO_AUTO_LEVEL") == 0) {
        g_cam_no_auto_level = (atoi(val) != 0) ? 1 : 0;
    } else if (_stricmp(key, "PSY_TWEAKS") == 0) {
        psytweaks_configure(val);
    }
}

static void load_config_once() {
    if (g_cfg_loaded) return;
    g_cfg_loaded = true;

    /* 1. Read psygraphics.ini next to Psychonauts.exe (works even when launched via Steam) */
    wchar_t dir[MAX_PATH];
    get_game_dir_w(dir, MAX_PATH);
    if (dir[0]) {
        wchar_t ini_path[MAX_PATH];
        _snwprintf_s(ini_path, MAX_PATH, _TRUNCATE, L"%s\\psygraphics.ini", dir);
        FILE *fp = nullptr;
        if (_wfopen_s(&fp, ini_path, L"r") == 0 && fp) {
            char line[640];
            while (fgets(line, sizeof(line), fp)) {
                char *eq = strchr(line, '=');
                if (!eq) continue;
                *eq = '\0';
                char *k = line;
                char *v = eq + 1;
                while (*k == ' ' || *k == '\t') k++;
                char *end = v + strlen(v);
                while (end > v && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ' || end[-1] == '\t')) {
                    *--end = '\0';
                }
                apply_kv(k, v);
            }
            fclose(fp);
        }
    }

    /* 2. Allow PSY_GFX_* / PSY_CAM_* / PSY_TWEAKS environment variables to override INI values */
    static const char *env_keys[] = {
        "PSY_GFX_LOD", "PSY_GFX_DRAW_DIST", "PSY_GFX_FOG", "PSY_GFX_AF",
        "PSY_GFX_MSAA", "PSY_GFX_MIP_BIAS", "PSY_GFX_FOV", "PSY_GFX_BLUR_QUALITY",
        "PSY_GFX_SHADOW_RES", "PSY_GFX_ALPHA_TO_COV", "PSY_GFX_TRILINEAR",
        "PSY_GFX_NO_BLOOM", "PSY_GFX_NO_MOTION_BLUR", "PSY_CAM_NO_AUTO_LEVEL",
        "PSY_TWEAKS",
    };
    for (size_t i = 0; i < sizeof(env_keys) / sizeof(env_keys[0]); i++) {
        char buf[512];
        DWORD n = GetEnvironmentVariableA(env_keys[i], buf, sizeof(buf));
        if (n > 0 && n < sizeof(buf)) {
            apply_kv(env_keys[i], buf);
        }
    }

    /* 3. The INI holds single-player options. In multiplayer the host picks the rules, and multiplayer applies them. */
    char multiplayer[2] = {};
    if (GetEnvironmentVariableA("BRAIN_TUMBLER_MULTIPLAYER", multiplayer, sizeof(multiplayer)) == 1 && multiplayer[0] == '1') {
        psytweaks_configure("");
    }

    char msg[1024];
    _snprintf_s(
        msg, sizeof(msg), _TRUNCATE,
        "[psygraphics-win] loaded lod=%d draw_dist=%.2f fog=%d af=%d msaa=%d mip_bias=%.2f fov=%d blur=%dx shadow_res=%dx a2c=%d trilin=%d no_bloom=%d no_mblur=%d cam_no_autolevel=%d tweaks=%s\n",
        g_lod_mode, g_draw_dist_scale, g_fog_mode, g_af_level, g_msaa_samples, g_mip_bias,
        g_fov_override, g_blur_quality, g_shadow_res, g_alpha_to_cov, g_trilinear,
        g_no_bloom, g_no_motion_blur, g_cam_no_auto_level,
        psytweaks_enabled() ? g_psy_tweaks : "off"
    );
    write_diag_log(msg, true);
}

static inline bool is_valid_ptr(const void *p) {
    uintptr_t v = (uintptr_t)p;
    return v >= 0x10000u && v < 0xfff00000u;
}

static const uint8_t *find_bytes(const uint8_t *hay, size_t hay_len, const void *needle, size_t nlen) {
    if (!hay || !needle || nlen == 0 || hay_len < nlen) return nullptr;
    const uint8_t *n = (const uint8_t *)needle;
    for (size_t i = 0; i + nlen <= hay_len; i++) {
        if (hay[i] == n[0] && memcmp(hay + i, n, nlen) == 0) {
            return hay + i;
        }
    }
    return nullptr;
}

/* Makes the game's save function return without writing anything. All saving goes through it: the
 * autosave when a level starts, the autosave a script asks for, and the save menu. */
static bool block_saves(uint8_t *text_base, size_t text_size) {
    /*
     *   55 8B EC               push ebp; mov ebp, esp
     *   81 EC 24 0B 00 00      sub  esp, 0xb24
     *   89 8D 70 F5 FF FF      mov  [ebp-0xa90], ecx
     *   8B 0D                  mov  ecx, [game]
     */
    static const uint8_t code[17] = {
        0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x24, 0x0B, 0x00, 0x00,
        0x89, 0x8D, 0x70, 0xF5, 0xFF, 0xFF, 0x8B, 0x0D,
    };
    static const uint8_t done[5] = { 0x33, 0xC0, 0xC2, 0x0C, 0x00 }; /* xor eax, eax; ret 12 */
    uint8_t *save = (uint8_t *)find_bytes(text_base, text_size, code, sizeof(code));
    if (!save) return false;
    size_t rest = (size_t)(text_base + text_size - save) - 1;
    if (find_bytes(save + 1, rest, code, sizeof(code))) return false;
    DWORD old_prot = 0;
    if (!VirtualProtect(save, sizeof(done), PAGE_EXECUTE_READWRITE, &old_prot)) return false;
    memcpy(save, done, sizeof(done));
    VirtualProtect(save, sizeof(done), old_prot, &old_prot);
    FlushInstructionCache(GetCurrentProcess(), save, sizeof(done));
    return true;
}

static uintptr_t find_lua_binding_impl(
    const uint8_t *img, size_t img_size,
    const uint8_t *text_base, size_t text_size,
    const char *lua_name
) {
    size_t nlen = strlen(lua_name) + 1;
    const uint8_t *str_ptr = find_bytes(img, img_size, lua_name, nlen);
    if (!str_ptr) return 0;
    uint32_t str_va = (uint32_t)(uintptr_t)str_ptr;
    uint8_t push_str[5];
    push_str[0] = 0x68;
    memcpy(push_str + 1, &str_va, 4);
    const uint8_t *reg = find_bytes(text_base, text_size, push_str, 5);
    if (!reg || (size_t)(reg - text_base) + 10 > text_size || reg[5] != 0x68) return 0;
    uint32_t fn_va = 0;
    memcpy(&fn_va, reg + 6, 4);
    if (fn_va < (uint32_t)(uintptr_t)text_base || fn_va >= (uint32_t)(uintptr_t)(text_base + text_size - 0x40)) {
        return 0;
    }
    const uint8_t *fn = (const uint8_t *)(uintptr_t)fn_va;
    /* Follow the 94-byte Lua stack-switch thunk (+0x35: E8 rel32) if present */
    if (fn[0] == 0x55 && fn[1] == 0x8b && fn[2] == 0xec && fn[0x35] == 0xe8) {
        int32_t rel = 0;
        memcpy(&rel, fn + 0x36, 4);
        uint32_t impl_va = fn_va + 0x35 + 5 + rel;
        if (impl_va >= (uint32_t)(uintptr_t)text_base && impl_va < (uint32_t)(uintptr_t)(text_base + text_size - 0x20)) {
            return (uintptr_t)impl_va;
        }
    }
    return (uintptr_t)fn_va;
}

/*
 * Finds the Lua 4.0 functions. lua_gettop's whole body is known, and the others sit at fixed
 * distances from it in the GOG and Steam builds. Anything unexpected leaves the tweaks off.
 */
static void resolve_lua(const uint8_t *text_base, size_t text_size) {
    /* push ebp; mov ebp,esp; mov eax,[ebp+8]; mov ecx,[ebp+8]; mov eax,[eax];
       sub eax,[ecx+0x10]; sar eax,3; pop ebp; ret */
    static const uint8_t gettop_code[] = {
        0x55, 0x8b, 0xec, 0x8b, 0x45, 0x08, 0x8b, 0x4d, 0x08, 0x8b, 0x00,
        0x2b, 0x41, 0x10, 0xc1, 0xf8, 0x03, 0x5d, 0xc3,
    };
    static const uint8_t prologue[] = {0x55, 0x8b, 0xec};
    static const size_t OFF_SETTOP = 0x20, OFF_TYPE = 0x160, OFF_GETGLOBAL = 0x9a0, OFF_DOSTRING = 0x1d80;

    const uint8_t *top = find_bytes(text_base, text_size, gettop_code, sizeof(gettop_code));
    if (!top || (size_t)(top - text_base) + OFF_DOSTRING + sizeof(prologue) > text_size) return;
    size_t after = (size_t)(top - text_base) + sizeof(gettop_code);
    if (find_bytes(text_base + after, text_size - after, gettop_code, sizeof(gettop_code))) return;
    if (memcmp(top + OFF_SETTOP, prologue, sizeof(prologue)) != 0 ||
        memcmp(top + OFF_TYPE, prologue, sizeof(prologue)) != 0 ||
        memcmp(top + OFF_GETGLOBAL, prologue, sizeof(prologue)) != 0 ||
        memcmp(top + OFF_DOSTRING, prologue, sizeof(prologue)) != 0) {
        return;
    }
    uintptr_t base = (uintptr_t)top;
    g_lua.gettop = (int (*)(void *))base;
    g_lua.settop = (void (*)(void *, int))(base + OFF_SETTOP);
    g_lua.type = (int (*)(void *, int))(base + OFF_TYPE);
    g_lua.getglobal = (void (*)(void *, const char *))(base + OFF_GETGLOBAL);
    g_lua.dostring = (int (*)(void *, const char *))(base + OFF_DOSTRING);
}

static void resolve_engine_once() {
    if (g_engine_scan_done) return;
    g_engine_scan_done = true;

    HMODULE exe = GetModuleHandleA(nullptr);
    if (!exe) return;
    const uint8_t *img = (const uint8_t *)exe;
    auto *dos = (const IMAGE_DOS_HEADER *)img;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto *nt = (const IMAGE_NT_HEADERS32 *)(img + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    size_t img_size = nt->OptionalHeader.SizeOfImage;
    const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    const uint8_t *text_base = nullptr;
    size_t text_size = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(sec[i].Name, ".text", 5) == 0) {
            text_base = img + sec[i].VirtualAddress;
            text_size = sec[i].Misc.VirtualSize;
            break;
        }
    }
    if (!text_base || text_size < 0x1000) return;

    uintptr_t img_lo = (uintptr_t)img;
    uintptr_t img_hi = img_lo + img_size;
    uintptr_t text_lo = (uintptr_t)text_base;
    uintptr_t text_hi = text_lo + text_size;

    /* 1. Resolve gGameApp and m_pSceneManager offset from SetDetailCullingRange_impl */
    uintptr_t cull_impl = find_lua_binding_impl(img, img_size, text_base, text_size, "SetDetailCullingRange");
    if (cull_impl >= text_lo && cull_impl + 12 <= text_hi) {
        const uint8_t *p = (const uint8_t *)cull_impl;
        size_t max_i = (size_t)(text_hi - cull_impl - 12);
        if (max_i > 0x110) max_i = 0x110;
        for (size_t i = 0; i < max_i; i++) {
            /* mov edx, [gGameApp] (8b 15 xx) ; mov eax, [edx + off] (8b 82 yy) */
            if (p[i] == 0x8b && p[i + 1] == 0x15 && p[i + 6] == 0x8b && p[i + 7] == 0x82) {
                uint32_t ga = 0, off = 0;
                memcpy(&ga, p + i + 2, 4);
                memcpy(&off, p + i + 8, 4);
                if (ga >= img_lo && ga < img_hi && off >= 0x40 && off < 0x2000) {
                    g_game_app_ptr = (void **)(uintptr_t)ga;
                    g_off_scene_mgr = off;
                    break;
                }
            }
        }
    }

    /* 2. Resolve m_pFreezeManager offset from GetFreezeThawDists_impl */
    uintptr_t freeze_impl = find_lua_binding_impl(img, img_size, text_base, text_size, "GetFreezeThawDists");
    if (freeze_impl >= text_lo && freeze_impl + 11 <= text_hi && g_game_app_ptr) {
        const uint8_t *p = (const uint8_t *)freeze_impl;
        uint32_t ga_va = (uint32_t)(uintptr_t)g_game_app_ptr;
        size_t max_i = (size_t)(text_hi - freeze_impl - 11);
        if (max_i > 0x40) max_i = 0x40;
        for (size_t i = 0; i < max_i; i++) {
            /* mov eax, [gGameApp] (a1 xx) ; mov ecx, [eax + off] (8b 88 yy) */
            if (p[i] == 0xa1 && p[i + 5] == 0x8b && p[i + 6] == 0x88) {
                uint32_t ga = 0, off = 0;
                memcpy(&ga, p + i + 1, 4);
                memcpy(&off, p + i + 7, 4);
                if (ga == ga_va && off >= 0x40 && off < 0x2000) {
                    g_off_freeze_mgr = off;
                    break;
                }
            }
        }
    }

    /* 3. Resolve GetCurrentCamera, GetCameraChannel, and GetFieldOfView from GetCameraFieldOfView_impl */
    uintptr_t get_fov_impl = find_lua_binding_impl(img, img_size, text_base, text_size, "GetCameraFieldOfView");
    if (get_fov_impl >= text_lo && get_fov_impl + 18 <= text_hi && g_game_app_ptr) {
        const uint8_t *p = (const uint8_t *)get_fov_impl;
        /* 8b 0d <gGameApp> ; e8 <GetCurrentCamera> ; 8b c8 ; e8 <GetFOV> */
        uint32_t ga_va = (uint32_t)(uintptr_t)g_game_app_ptr;
        size_t max_i = (size_t)(text_hi - get_fov_impl - 18);
        if (max_i > 0x20) max_i = 0x20;
        for (size_t i = 0; i < max_i; i++) {
            if (p[i] == 0x8b && p[i + 1] == 0x0d && p[i + 6] == 0xe8 &&
                p[i + 11] == 0x8b && p[i + 12] == 0xc8 && p[i + 13] == 0xe8) {
                uint32_t ga = 0;
                int32_t rel1 = 0, rel2 = 0;
                memcpy(&ga, p + i + 2, 4);
                memcpy(&rel1, p + i + 7, 4);
                memcpy(&rel2, p + i + 14, 4);
                if (ga == ga_va) {
                    uintptr_t gcc = get_fov_impl + i + 6 + 5 + rel1;
                    uintptr_t gfov = get_fov_impl + i + 13 + 5 + rel2;
                    if (gcc >= text_lo && gcc < text_hi && gfov >= text_lo && gfov < text_hi) {
                        g_fn_get_current_camera = (fn_GameApp_GetCurrentCamera)gcc;
                        g_fn_get_fov = (fn_ECamera_GetFieldOfView)gfov;
                        /* Inside GetCurrentCamera: push 0; mov ecx, [ebp-4]; call GetCameraChannel */
                        const uint8_t *gc = (const uint8_t *)gcc;
                        size_t max_j = (text_hi - gcc > 5) ? (size_t)(text_hi - gcc - 5) : 0;
                        if (max_j > 0x18) max_j = 0x18;
                        for (size_t j = 0; j < max_j; j++) {
                            if (gc[j] == 0xe8) {
                                int32_t rel_ch = 0;
                                memcpy(&rel_ch, gc + j + 1, 4);
                                uintptr_t ch_va = gcc + j + 5 + rel_ch;
                                if (ch_va >= text_lo && ch_va < text_hi) {
                                    g_fn_get_camera_channel = (fn_GameApp_GetCameraChannel)ch_va;
                                }
                                break;
                            }
                        }
                    }
                    break;
                }
            }
        }
    }

    /* 4. Resolve SetFieldOfView from SetCameraFieldOfView_impl */
    uintptr_t set_fov_impl = find_lua_binding_impl(img, img_size, text_base, text_size, "SetCameraFieldOfView");
    if (set_fov_impl >= text_lo && set_fov_impl + 12 <= text_hi && g_fn_get_current_camera) {
        const uint8_t *p = (const uint8_t *)set_fov_impl;
        uintptr_t gcc = (uintptr_t)g_fn_get_current_camera;
        size_t max_i = (size_t)(text_hi - set_fov_impl - 12);
        if (max_i > 0x110) max_i = 0x110;
        for (size_t i = 0x80; i < max_i; i++) {
            if (p[i] == 0xe8 && p[i + 5] == 0x8b && p[i + 6] == 0xc8 && p[i + 7] == 0xe8) {
                int32_t rel1 = 0, rel2 = 0;
                memcpy(&rel1, p + i + 1, 4);
                memcpy(&rel2, p + i + 8, 4);
                if (set_fov_impl + i + 5 + rel1 == gcc) {
                    uintptr_t sfov = set_fov_impl + i + 7 + 5 + rel2;
                    if (sfov >= text_lo && sfov < text_hi) {
                        g_fn_set_fov = (fn_ECamera_SetFieldOfView)sfov;
                    }
                    break;
                }
            }
        }
    }

    if (psytweaks_enabled()) {
        resolve_lua(text_base, text_size);
    }
    if (psytweaks_cut_level()) {
        g_psy_saves_blocked = block_saves((uint8_t *)text_base, text_size) ? 1 : 0;
        write_diag_log(g_psy_saves_blocked ? "[psygraphics-win] saving is off for this level\n"
                                           : "[psygraphics-win] the level was not started: saving can't be turned off\n", false);
    }

    /* 5. Optional: Patch ECamera::UpdateChaseCamera to hold vertical pitch (PSY_CAM_NO_AUTO_LEVEL) */
    if (g_cam_no_auto_level) {
        /*
         * When Raz moves, the camera clears bit 2 (m_bPreserveUserAltitude) of this+0xa38:
         *   8A 88 38 0A 00 00      mov  cl, [eax+0xa38]
         *   80 E1 FB               and  cl, 0xfb
         *   8B 94 24 ?? ?? ?? ??   mov  edx, [esp+??]
         *   88 8A 38 0A 00 00      mov  [edx+0xa38], cl
         * Changing 0xFB to 0xFF keeps the bit, as the Linux and macOS libraries do.
         * The camera's constructor clears it too, but through [ebp-??], so it doesn't match.
         */
        static const int pat[22] = {
            0x8A, 0x88, 0x38, 0x0A, 0x00, 0x00,
            0x80, 0xE1, 0xFB,
            0x8B, 0x94, 0x24, -1, -1, -1, -1,
            0x88, 0x8A, 0x38, 0x0A, 0x00, 0x00,
        };
        uint8_t *patch_target = nullptr;
        int matches = 0;
        for (size_t i = 0; i + 22 <= text_size && matches < 2; i++) {
            size_t k = 0;
            while (k < 22 && (pat[k] < 0 || text_base[i + k] == (uint8_t)pat[k])) k++;
            if (k == 22) {
                patch_target = (uint8_t *)(text_base + i + 8);
                matches++;
            }
        }
        if (matches == 1) {
            DWORD old_prot = 0;
            if (VirtualProtect(patch_target, 1, PAGE_EXECUTE_READWRITE, &old_prot)) {
                *patch_target = 0xFF;
                VirtualProtect(patch_target, 1, old_prot, &old_prot);
                g_cam_no_auto_level_patched = 1;
            }
        }
    }

    g_engine_resolved = (g_game_app_ptr != nullptr && g_off_scene_mgr != 0);
}

static void apply_engine_enhancements() {
    resolve_engine_once();
    if (!g_engine_resolved || !is_valid_ptr(g_game_app_ptr)) return;
    void *app = *g_game_app_ptr;
    if (!is_valid_ptr(app)) return;

    /* 1. Mesh LOD / Object Detail Distance via CameraChannel->m_fLODBias (+0x14) */
    if (g_lod_mode != LOD_DEFAULT && g_fn_get_camera_channel) {
        void *ch = g_fn_get_camera_channel(app, 0);
        if (is_valid_ptr(ch)) {
            float bias = (g_lod_mode == LOD_MAX) ? -100000.0f
                       : (g_lod_mode == LOD_ULTRA) ? -5000.0f
                       : -2000.0f;
            *(float *)((char *)ch + 0x14) = bias;
        }
    }

    /* 2. Gameplay Camera FOV (ECamera::GetFieldOfView / SetFieldOfView) */
    void *cam = g_fn_get_current_camera ? g_fn_get_current_camera(app) : nullptr;
    if (is_valid_ptr(cam) && g_fov_override >= 75 && g_fov_override <= 120 &&
        g_fn_get_fov && g_fn_set_fov) {
        float cur_fov = g_fn_get_fov(cam);
        if (fabsf(cur_fov - 104.0f) < 1.5f) {
            g_fn_set_fov(cam, (float)g_fov_override, 0.0f, 0.0f, 0.0f);
            *((uint8_t *)((char *)cam + 0x530)) |= 1u;
        }
    }

    /* 3. EFreezeManager prop/grass freeze & thaw distances */
    float dist_factor = g_draw_dist_scale;
    if (g_lod_mode == LOD_MAX && dist_factor < 4.0f) dist_factor = 4.0f;
    else if (g_lod_mode == LOD_ULTRA && dist_factor < 3.0f) dist_factor = 3.0f;
    else if (g_lod_mode == LOD_EXTENDED && dist_factor < 2.0f) dist_factor = 2.0f;

    if (dist_factor > 1.01f && g_off_freeze_mgr != 0) {
        void *freeze_mgr = *(void **)((char *)app + g_off_freeze_mgr);
        if (is_valid_ptr(freeze_mgr)) {
            float *thaw_sq   = (float *)((char *)freeze_mgr + 0x44);
            float *freeze_sq = (float *)((char *)freeze_mgr + 0x48);
            float cur_thaw   = *thaw_sq;
            float cur_freeze = *freeze_sq;
            if (cur_thaw > 1.0f && cur_freeze > 1.0f && cur_freeze < 1.0e11f) {
                if (freeze_mgr != g_last_freeze_mgr ||
                    fabsf(cur_thaw - g_last_thaw_sq) > 10.0f ||
                    fabsf(cur_freeze - g_last_freeze_sq) > 10.0f) {
                    float mult_sq = dist_factor * dist_factor;
                    float new_thaw   = cur_thaw * mult_sq;
                    float new_freeze = cur_freeze * mult_sq;
                    if (new_thaw > 1.0e11f) new_thaw = 1.0e11f;
                    if (new_freeze > 1.0e11f) new_freeze = 1.0e11f;
                    *thaw_sq   = new_thaw;
                    *freeze_sq = new_freeze;
                    g_last_freeze_mgr = freeze_mgr;
                    g_last_thaw_sq    = new_thaw;
                    g_last_freeze_sq  = new_freeze;
                }
            }
        }
    }

    /* 4. EScene Far Clip Plane, Detail Culling, Shader LOD, Fog, and Post-FX */
    void *mgr = *(void **)((char *)app + g_off_scene_mgr);
    void *scene = is_valid_ptr(mgr) ? *(void **)mgr : nullptr;
    if (is_valid_ptr(scene)) {
        /* Far Clip Plane: EScene + 0x0c */
        if (g_draw_dist_scale > 1.01f) {
            float *farz = (float *)((char *)scene + 0x0c);
            float cur_farz = *farz;
            if (cur_farz > 10.0f && cur_farz < 900000.0f) {
                if (scene != g_last_farz_scene || fabsf(cur_farz - g_last_applied_farz) > 1.0f) {
                    float target = cur_farz * g_draw_dist_scale;
                    if (target > 1000000.0f) target = 1000000.0f;
                    *farz = target;
                    g_last_farz_scene = scene;
                    g_last_applied_farz = target;
                }
            }
        }

        /* Disable Shader LOD on Ultra / Maximum */
        if (g_lod_mode == LOD_ULTRA || g_lod_mode == LOD_MAX) {
            *((uint8_t *)((char *)scene + 0x15c)) = 0;
        }

        /* Detail Culling (grass / small-object stipple fade-out): EScene +0x50 max, +0x54 min */
        if (dist_factor > 1.01f || g_lod_mode != LOD_DEFAULT) {
            float *cull_max = (float *)((char *)scene + 0x50);
            float *cull_min = (float *)((char *)scene + 0x54);
            float cur_max = *cull_max;
            float cur_min = *cull_min;
            if (cur_max > 0.002f && cur_max <= 1.0f) {
                if (scene != g_last_cull_scene ||
                    fabsf(cur_max - g_last_cull_max) > 0.0005f ||
                    fabsf(cur_min - g_last_cull_min) > 0.0005f) {
                    float new_max, new_min;
                    if (g_lod_mode == LOD_MAX) {
                        new_max = 0.001f;
                        new_min = 0.0f;
                    } else {
                        new_max = cur_max / dist_factor;
                        new_min = cur_min / dist_factor;
                        if (new_max < 0.001f) new_max = 0.001f;
                        if (new_min >= new_max) new_min = new_max * 0.5f;
                    }
                    *cull_max = new_max;
                    *cull_min = new_min;
                    g_last_cull_scene = scene;
                    g_last_cull_max   = new_max;
                    g_last_cull_min   = new_min;
                }
            }
        }

        /* Distance Fog: EScene +0x1c enable, +0x2c near, +0x30 far */
        if (g_fog_mode != FOG_DEFAULT) {
            uint8_t *fog_enable = (uint8_t *)((char *)scene + 0x1c);
            float   *fog_near   = (float *)((char *)scene + 0x2c);
            float   *fog_far    = (float *)((char *)scene + 0x30);
            if (g_fog_mode == FOG_OFF) {
                *fog_enable = 0;
            } else if (*fog_enable) {
                float mult = (g_fog_mode == FOG_MINIMAL) ? 4.0f : 2.0f;
                float cur_near = *fog_near;
                float cur_far  = *fog_far;
                if (cur_far > cur_near && cur_far > 10.0f && cur_far < 500000.0f) {
                    if (scene != g_last_fog_scene ||
                        fabsf(cur_far - g_last_fog_far) > 1.0f ||
                        fabsf(cur_near - g_last_fog_near) > 1.0f) {
                        float new_near = cur_near * mult;
                        float new_far  = cur_far * mult;
                        if (new_far > 1000000.0f) new_far = 1000000.0f;
                        if (new_near > new_far * 0.8f) new_near = new_far * 0.8f;
                        *fog_near = new_near;
                        *fog_far  = new_far;
                        g_last_fog_scene = scene;
                        g_last_fog_near  = new_near;
                        g_last_fog_far   = new_far;
                    }
                }
            }
        }

        /* Optional Bloom / Motion Blur toggles */
        if (g_no_bloom) {
            *((int *)((char *)scene + 0xd0)) = 0;
        }
        if (g_no_motion_blur) {
            *((uint8_t *)((char *)scene + 0xec)) = 0;
        }

        if (!g_logged_engine) {
            g_logged_engine = true;
            char msg[512];
            _snprintf_s(
                msg, sizeof(msg), _TRUNCATE,
                "[psygraphics-win] engine active: gGameApp=%p sceneMgr=0x%x freezeMgr=0x%x cam=%p farZ=%.1f cull=(%.4f,%.4f) freezeSq=(%.1f,%.1f) camPatch=%d lua=%d\n",
                (void *)g_game_app_ptr, (unsigned)g_off_scene_mgr, (unsigned)g_off_freeze_mgr,
                cam, g_last_applied_farz, g_last_cull_max, g_last_cull_min,
                g_last_thaw_sq, g_last_freeze_sq, g_cam_no_auto_level_patched,
                g_lua.dostring ? 1 : 0
            );
            write_diag_log(msg, false);
        }
    }
}

/* Runs the tweaks about once a second. The loading screen presents from another thread while a
 * level's scripts are being set up, so only the thread that made the device may use Lua. */
static void run_tweaks() {
    if (!psytweaks_enabled() || g_tweaks_failed || !g_lua.dostring || !g_engine_resolved) return;
    if (GetCurrentThreadId() != g_main_thread_id) return;
    DWORD now = GetTickCount();
    if (now - g_tweaks_last_ms < 1000) return;
    g_tweaks_last_ms = now;

    void *app = *g_game_app_ptr;
    if (!is_valid_ptr(app)) return;
    void *L = *(void **)((char *)app + OFF_LUA_STATE);
    if (!is_valid_ptr(L)) return;
    if (psytweaks_run(&g_lua, L) < 0) {
        g_tweaks_failed = true;
        write_diag_log("[psygraphics-win] tweaks turned off: the script did not run\n", false);
    }
}

static bool load_real_d3d9() {
    if (g_real_d3d9) return true;
    char sys_dir[MAX_PATH];
    UINT n = GetSystemDirectoryA(sys_dir, sizeof(sys_dir));
    if (n == 0 || n >= sizeof(sys_dir)) return false;
    char dll_path[MAX_PATH];
    _snprintf_s(dll_path, sizeof(dll_path), _TRUNCATE, "%s\\d3d9.dll", sys_dir);
    g_real_d3d9 = LoadLibraryA(dll_path);
    return g_real_d3d9 != nullptr;
}

static void *hook_vtable_slot(void *obj, size_t slot, void *detour) {
    if (!obj || !detour) return nullptr;
    void **vtable = *(void ***)obj;
    if (!vtable || vtable[slot] == detour) return nullptr;
    DWORD old_prot = 0;
    if (!VirtualProtect(&vtable[slot], sizeof(void *), PAGE_EXECUTE_READWRITE, &old_prot)) {
        return nullptr;
    }
    void *orig = vtable[slot];
    vtable[slot] = detour;
    VirtualProtect(&vtable[slot], sizeof(void *), old_prot, &old_prot);
    return orig;
}

static void apply_msaa_params(IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE dev_type, D3DPRESENT_PARAMETERS *pp) {
    if (!d3d || !pp || g_msaa_samples <= 0) return;
    D3DMULTISAMPLE_TYPE req = (D3DMULTISAMPLE_TYPE)g_msaa_samples;
    DWORD quality = 0;
    if (SUCCEEDED(d3d->CheckDeviceMultiSampleType(
            adapter, dev_type, pp->BackBufferFormat, pp->Windowed, req, &quality))) {
        pp->MultiSampleType = req;
        pp->MultiSampleQuality = (quality > 0) ? (quality - 1) : 0;
        pp->SwapEffect = D3DSWAPEFFECT_DISCARD;
    }
}

static HRESULT STDMETHODCALLTYPE hook_Reset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *pp) {
    g_d3d_alpha_test_on = false;
    g_d3d_alpha_blend_on = false;
    g_d3d_zwrite_on = true;
    g_d3d_alpha_func = D3DCMP_GREATER;
    g_d3d_alpha_ref = 0;
    g_d3d_atoc_active = false;
    if (g_msaa_samples > 0 && dev && pp) {
        IDirect3D9 *d3d = nullptr;
        if (SUCCEEDED(dev->GetDirect3D(&d3d)) && d3d) {
            D3DDEVICE_CREATION_PARAMETERS cp;
            if (SUCCEEDED(dev->GetCreationParameters(&cp))) {
                apply_msaa_params(d3d, cp.AdapterOrdinal, cp.DeviceType, pp);
            }
            d3d->Release();
        }
    }
    return orig_Reset(dev, pp);
}

static HRESULT STDMETHODCALLTYPE hook_Present(
    IDirect3DDevice9 *dev, const RECT *src, const RECT *dst, HWND wnd, const RGNDATA *dirty
) {
    g_present_count++;
    if (g_present_count >= 5) {
        apply_engine_enhancements();
        run_tweaks();
    }
    if (!g_logged_present) {
        g_logged_present = true;
        char msg[256];
        _snprintf_s(
            msg, sizeof(msg), _TRUNCATE,
            "[psygraphics-win] first frame active: blurTex=%d shadowTex=%d\n",
            g_blur_tex_upscaled, g_shadow_tex_upscaled
        );
        write_diag_log(msg, false);
    }
    return orig_Present(dev, src, dst, wnd, dirty);
}

static HRESULT STDMETHODCALLTYPE hook_CreateTexture(
    IDirect3DDevice9 *dev, UINT w, UINT h, UINT levels, DWORD usage,
    D3DFORMAT fmt, D3DPOOL pool, IDirect3DTexture9 **tex, HANDLE *shared
) {
    if ((usage & D3DUSAGE_RENDERTARGET) != 0 && levels <= 1) {
        if (g_shadow_res > 1 && ((w == 128 && h == 128) || (w == 64 && h == 64))) {
            UINT nw = w * (UINT)g_shadow_res;
            UINT nh = h * (UINT)g_shadow_res;
            if (nw > 2048) nw = 2048;
            if (nh > 2048) nh = 2048;
            w = nw;
            h = nh;
            g_shadow_tex_upscaled++;
        } else if (g_blur_quality > 1 &&
                   ((w == 160 && h == 120) || (w == 320 && h == 240) ||
                    (w == 80 && h == 60) || (w == 32 && h == 32))) {
            UINT nw = w * (UINT)g_blur_quality;
            UINT nh = h * (UINT)g_blur_quality;
            if (nw > 2560) {
                nh = (nh * 2560u) / nw;
                nw = 2560;
            }
            if (nh > 2560) {
                nw = (nw * 2560u) / nh;
                nh = 2560;
            }
            w = nw;
            h = nh;
            g_blur_tex_upscaled++;
        }
    }
    return orig_CreateTexture(dev, w, h, levels, usage, fmt, pool, tex, shared);
}

static HRESULT STDMETHODCALLTYPE hook_SetTransform(
    IDirect3DDevice9 *dev, D3DTRANSFORMSTATETYPE state, const D3DMATRIX *mat
) {
    /* Only fall back to D3D9 projection matrix scaling if engine-level camera/scene patching is unavailable */
    if (!g_engine_resolved && state == D3DTS_PROJECTION && mat &&
        (g_draw_dist_scale > 1.01f || (g_fov_override >= 75 && g_fov_override <= 120))) {
        /* Detect D3D perspective projection matrix (m._34 == 1 or -1, m._44 == 0) */
        if (fabsf(mat->_44) < 0.001f && fabsf(fabsf(mat->_34) - 1.0f) < 0.001f &&
            mat->_11 > 0.1f && mat->_22 > 0.3f && mat->_22 < 4.0f) {
            D3DMATRIX copy = *mat;

            if (g_fov_override >= 75 && g_fov_override <= 120) {
                float cur_hfov = 2.0f * atanf(1.0f / copy._11) * (180.0f / 3.14159265f);
                if (cur_hfov > 70.0f && cur_hfov < 115.0f) {
                    float aspect = copy._22 / copy._11;
                    float rad = ((float)g_fov_override * 0.5f) * (3.14159265f / 180.0f);
                    float new_x = 1.0f / tanf(rad);
                    copy._11 = new_x;
                    copy._22 = new_x * aspect;
                }
            }

            if (g_draw_dist_scale > 1.01f) {
                float sign = (copy._34 > 0.0f) ? 1.0f : -1.0f;
                float q = copy._33 * sign;
                if (q > 1.00001f && q < 1.2f && fabsf(copy._43) > 0.001f) {
                    float zn = -copy._43 / q;
                    float zf = (q * zn) / (q - 1.0f);
                    if (zn > 0.01f && zf > zn * 2.0f && zf < 500000.0f) {
                        float nzf = zf * g_draw_dist_scale;
                        if (nzf > 1000000.0f) nzf = 1000000.0f;
                        float nq = nzf / (nzf - zn);
                        copy._33 = nq * sign;
                        copy._43 = -nq * zn;
                    }
                }
            }

            return orig_SetTransform(dev, state, &copy);
        }
    }
    return orig_SetTransform(dev, state, mat);
}

static void sync_d3d_atoc(IDirect3DDevice9 *dev) {
    if (!g_alpha_to_cov || !orig_SetRenderState) return;
    bool want = g_d3d_alpha_test_on &&
                !g_d3d_alpha_blend_on &&
                g_d3d_zwrite_on &&
                (g_d3d_alpha_func == D3DCMP_GREATER || g_d3d_alpha_func == D3DCMP_GREATEREQUAL) &&
                g_d3d_alpha_ref >= 64;
    if (want != g_d3d_atoc_active) {
        g_d3d_atoc_active = want;
        DWORD atoc = want ? MAKEFOURCC('A', 'T', 'O', 'C') : 0;
        orig_SetRenderState(dev, D3DRS_ADAPTIVETESS_Y, atoc);
    }
}

static HRESULT STDMETHODCALLTYPE hook_SetRenderState(
    IDirect3DDevice9 *dev, D3DRENDERSTATETYPE state, DWORD value
) {
    if (!g_engine_resolved) {
        if (g_fog_mode == FOG_OFF && state == D3DRS_FOGENABLE) {
            value = FALSE;
        } else if ((g_fog_mode == FOG_FAR || g_fog_mode == FOG_MINIMAL) &&
                   (state == D3DRS_FOGSTART || state == D3DRS_FOGEND)) {
            float f = 0.0f;
            memcpy(&f, &value, sizeof(float));
            f *= (g_fog_mode == FOG_MINIMAL) ? 4.0f : 2.0f;
            memcpy(&value, &f, sizeof(DWORD));
        }
    }

    HRESULT hr = orig_SetRenderState(dev, state, value);
    if (g_alpha_to_cov) {
        switch (state) {
        case D3DRS_ALPHATESTENABLE:
            g_d3d_alpha_test_on = (value != FALSE);
            sync_d3d_atoc(dev);
            break;
        case D3DRS_ALPHABLENDENABLE:
            g_d3d_alpha_blend_on = (value != FALSE);
            sync_d3d_atoc(dev);
            break;
        case D3DRS_ZWRITEENABLE:
            g_d3d_zwrite_on = (value != FALSE);
            sync_d3d_atoc(dev);
            break;
        case D3DRS_ALPHAFUNC:
            g_d3d_alpha_func = value;
            sync_d3d_atoc(dev);
            break;
        case D3DRS_ALPHAREF:
            g_d3d_alpha_ref = value;
            sync_d3d_atoc(dev);
            break;
        default:
            break;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE hook_SetSamplerState(
    IDirect3DDevice9 *dev, DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value
) {
    if (g_af_level > 0) {
        if (type == D3DSAMP_MAXANISOTROPY) {
            value = (DWORD)g_af_level;
        } else if (type == D3DSAMP_MINFILTER && value == D3DTEXF_LINEAR) {
            value = D3DTEXF_ANISOTROPIC;
            orig_SetSamplerState(dev, sampler, D3DSAMP_MAXANISOTROPY, (DWORD)g_af_level);
        }
    }
    if (g_trilinear && type == D3DSAMP_MIPFILTER && value == D3DTEXF_POINT) {
        value = D3DTEXF_LINEAR;
    }
    if (fabsf(g_mip_bias) > 0.01f) {
        DWORD bias_dw = 0;
        memcpy(&bias_dw, &g_mip_bias, sizeof(DWORD));
        if (type == D3DSAMP_MIPMAPLODBIAS) {
            value = bias_dw;
        } else if (type == D3DSAMP_MINFILTER) {
            orig_SetSamplerState(dev, sampler, D3DSAMP_MIPMAPLODBIAS, bias_dw);
        }
    }
    return orig_SetSamplerState(dev, sampler, type, value);
}

static HRESULT STDMETHODCALLTYPE hook_CreateDevice(
    IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE dev_type, HWND focus_wnd,
    DWORD behavior, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out_dev
) {
    if (g_msaa_samples > 0 && pp) {
        apply_msaa_params(d3d, adapter, dev_type, pp);
    }
    g_main_thread_id = GetCurrentThreadId();
    HRESULT hr = orig_CreateDevice(d3d, adapter, dev_type, focus_wnd, behavior, pp, out_dev);
    if (SUCCEEDED(hr) && out_dev && *out_dev) {
        IDirect3DDevice9 *dev = *out_dev;
        if (!orig_Reset)           orig_Reset           = (fn_Reset)hook_vtable_slot(dev, 16, (void *)hook_Reset);
        if (!orig_Present)         orig_Present         = (fn_Present)hook_vtable_slot(dev, 17, (void *)hook_Present);
        if (!orig_CreateTexture)   orig_CreateTexture   = (fn_CreateTexture)hook_vtable_slot(dev, 23, (void *)hook_CreateTexture);
        if (!orig_SetTransform)    orig_SetTransform    = (fn_SetTransform)hook_vtable_slot(dev, 44, (void *)hook_SetTransform);
        if (!orig_SetRenderState)  orig_SetRenderState  = (fn_SetRenderState)hook_vtable_slot(dev, 57, (void *)hook_SetRenderState);
        if (!orig_SetSamplerState) orig_SetSamplerState = (fn_SetSamplerState)hook_vtable_slot(dev, 69, (void *)hook_SetSamplerState);
    }
    return hr;
}

extern "C" IDirect3D9 *WINAPI Proxy_Direct3DCreate9(UINT sdk_version) {
    load_config_once();
    if (!load_real_d3d9()) return nullptr;
    auto real_fn = (fn_Direct3DCreate9)GetProcAddress(g_real_d3d9, "Direct3DCreate9");
    if (!real_fn) return nullptr;
    IDirect3D9 *d3d = real_fn(sdk_version);
    if (d3d && !orig_CreateDevice) {
        orig_CreateDevice = (fn_CreateDevice)hook_vtable_slot(d3d, 16, (void *)hook_CreateDevice);
    }
    return d3d;
}

extern "C" HRESULT WINAPI Proxy_Direct3DCreate9Ex(UINT sdk_version, IDirect3D9Ex **out) {
    load_config_once();
    if (!load_real_d3d9()) return E_FAIL;
    auto real_fn = (fn_Direct3DCreate9Ex)GetProcAddress(g_real_d3d9, "Direct3DCreate9Ex");
    return real_fn ? real_fn(sdk_version, out) : E_NOTIMPL;
}

extern "C" int WINAPI Proxy_D3DPERF_BeginEvent(D3DCOLOR col, LPCWSTR name) {
    if (!load_real_d3d9()) return 0;
    auto fn = (fn_D3DPERF_BeginEvent)GetProcAddress(g_real_d3d9, "D3DPERF_BeginEvent");
    return fn ? fn(col, name) : 0;
}

extern "C" int WINAPI Proxy_D3DPERF_EndEvent(void) {
    if (!load_real_d3d9()) return 0;
    auto fn = (fn_D3DPERF_EndEvent)GetProcAddress(g_real_d3d9, "D3DPERF_EndEvent");
    return fn ? fn() : 0;
}

extern "C" void WINAPI Proxy_D3DPERF_SetMarker(D3DCOLOR col, LPCWSTR name) {
    if (!load_real_d3d9()) return;
    auto fn = (fn_D3DPERF_SetMarker)GetProcAddress(g_real_d3d9, "D3DPERF_SetMarker");
    if (fn) fn(col, name);
}

extern "C" void WINAPI Proxy_D3DPERF_SetRegion(D3DCOLOR col, LPCWSTR name) {
    if (!load_real_d3d9()) return;
    auto fn = (fn_D3DPERF_SetRegion)GetProcAddress(g_real_d3d9, "D3DPERF_SetRegion");
    if (fn) fn(col, name);
}

extern "C" BOOL WINAPI Proxy_D3DPERF_QueryRepeatFrame(void) {
    if (!load_real_d3d9()) return FALSE;
    auto fn = (fn_D3DPERF_QueryRepeatFrame)GetProcAddress(g_real_d3d9, "D3DPERF_QueryRepeatFrame");
    return fn ? fn() : FALSE;
}

extern "C" void WINAPI Proxy_D3DPERF_SetOptions(DWORD opts) {
    if (!load_real_d3d9()) return;
    auto fn = (fn_D3DPERF_SetOptions)GetProcAddress(g_real_d3d9, "D3DPERF_SetOptions");
    if (fn) fn(opts);
}

extern "C" DWORD WINAPI Proxy_D3DPERF_GetStatus(void) {
    if (!load_real_d3d9()) return 0;
    auto fn = (fn_D3DPERF_GetStatus)GetProcAddress(g_real_d3d9, "D3DPERF_GetStatus");
    return fn ? fn() : 0;
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID lpvReserved) {
    if (reason == DLL_PROCESS_DETACH && lpvReserved == nullptr && g_real_d3d9) {
        FreeLibrary(g_real_d3d9);
        g_real_d3d9 = nullptr;
    }
    return TRUE;
}
