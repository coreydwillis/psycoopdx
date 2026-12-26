/*
 * libpsygraphics.so: Optional 32-bit Linux runtime graphics enhancer for Psychonauts (2005).
 *
 * Loaded via LD_PRELOAD only when enhanced graphics options are enabled in Brain Tumbler.
 * Resolves engine symbols dynamically via dlsym(RTLD_DEFAULT, ...) with zero hardcoded addresses
 * and exits cleanly as a no-op if loaded into any non-Psychonauts process (such as start.sh).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <time.h>
#include "../shared/psysymbols.h"
#include "../shared/psytweaks.h"
#include "../shared/psysaves.h"

#define SDL_GL_MULTISAMPLESAMPLES_ATTR 14
#define GL_TEXTURE_FILTER_CONTROL_ENUM 0x8500u
#define GL_TEXTURE_LOD_BIAS_ENUM       0x8501u
#define GL_ALPHA_TEST_ENUM             0x0BC0u
#define GL_BLEND_ENUM                  0x0BE2u
#define GL_SAMPLE_ALPHA_TO_COV_ENUM    0x809Eu
#define GL_GREATER_ENUM                0x0204u
#define GL_GEQUAL_ENUM                 0x0206u
#define GL_FRAMEBUFFER_EXT_ENUM        0x8D40u
#define GL_DRAW_FRAMEBUFFER_EXT_ENUM   0x8CA9u
#define GL_TEXTURE_MIN_FILTER_ENUM     0x2801u
#define GL_LINEAR_MIPMAP_NEAREST_ENUM  0x2701u
#define GL_LINEAR_MIPMAP_LINEAR_ENUM   0x2703u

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

typedef int   (*fn_SDL_GL_SetAttribute)(int attr, int value);
typedef void  (*fn_SDL_GL_SwapBuffers)(void);
typedef void *(*fn_SDL_GL_GetProcAddress)(const char *proc);
typedef int   (*fn_SDL_EnableUNICODE)(int enable);
typedef int   (*fn_SDL_PollEvent)(void *event);
typedef int   (*fn_SDL2_IsTextInputActive)(void);
typedef void  (*fn_SDL2_StopTextInput)(void);
typedef void *(*fn_SDL3_GetKeyboardFocus)(void);
typedef uint8_t (*fn_SDL3_TextInputActive)(void *window);
typedef uint8_t (*fn_SDL3_StopTextInput)(void *window);
typedef void  (*fn_glTexEnvf)(unsigned int target, unsigned int pname, float param);
typedef void  (*fn_glEnable)(unsigned int cap);
typedef void  (*fn_glDisable)(unsigned int cap);
typedef void  (*fn_glAlphaFunc)(unsigned int func, float ref);
typedef void  (*fn_glDepthMask)(unsigned char flag);
typedef void  (*fn_glBindFramebuffer)(unsigned int target, unsigned int framebuffer);
typedef void  (*fn_glTexParameteri)(unsigned int target, unsigned int pname, int param);

typedef void *(*fn_GameApp_GetRenderCamera)(void *app);
typedef void *(*fn_GameApp_GetCurrentCamera)(void *app);
typedef void *(*fn_GameApp_GetCameraChannel)(void *app, unsigned int idx);
typedef void *(*fn_GameApp_GetRenderChannel)(void *app);
typedef void *(*fn_GameApp_GetSceneManager)(void *app);
typedef void  (*fn_GameApp_SetAnisotropyLevel)(void *app, float level);
typedef void *(*fn_ESceneManager_GetCurrentScene)(void *mgr);
typedef void *(*fn_GetGlobalState)(void *vm);
typedef float (*fn_ECamera_GetViewportFarZ)(void *cam);
typedef void  (*fn_ECamera_SetViewportFarZ)(void *cam, float farz);
typedef float (*fn_ECamera_GetFieldOfView)(void *cam);
typedef void  (*fn_ECamera_SetFieldOfView)(void *cam, float fov, float secs, float a, float b);
typedef void *(*fn_SpriteDataArray_ElementGet)(void *arr, uint32_t id);
typedef void  (*fn_HudRender)(void *self);
typedef void  (*fn_SpriteDrawAll)(void *self, const void *trans, const void *scale);
typedef uint32_t (*fn_CreateBitmapTexture)(
    void *self, uint32_t fmt, uint32_t w, uint32_t h, uint32_t levels, uint32_t flags, uint32_t extra
);

static int g_initialized = 0;
static int g_is_psychonauts = 0;

/* Configuration parsed from PSY_GFX_* environment variables */
static int   g_lod_mode = LOD_DEFAULT;
static float g_draw_dist_scale = 1.0f;
static int   g_fog_mode = FOG_DEFAULT;
static int   g_af_level = 0;
static int   g_msaa_samples = 0;
static float g_mip_bias = 0.0f;
static int   g_fov_override = 0;
static float g_hud_scale = 1.0f;
static int   g_hud_fix_aspect = 0;
static int   g_blur_quality = 1;
static int   g_shadow_res = 1;
static float g_shadow_dist_scale = 1.0f;
static int   g_alpha_to_cov = 0;
static int   g_trilinear = 0;
static int   g_no_bloom = 0;
static int   g_no_motion_blur = 0;
static int   g_no_distortion = 0;
static int   g_cam_no_auto_level = 0;
static int   g_fix_wayland_textinput = 0;

/* Resolved real SDL / GL functions */
static fn_SDL_GL_SetAttribute   real_SDL_GL_SetAttribute = NULL;
static fn_SDL_GL_SwapBuffers    real_SDL_GL_SwapBuffers = NULL;
static fn_SDL_GL_GetProcAddress real_SDL_GL_GetProcAddress = NULL;
static fn_SDL_EnableUNICODE     real_SDL_EnableUNICODE = NULL;
static fn_SDL_PollEvent         real_SDL_PollEvent = NULL;
static fn_SDL2_IsTextInputActive sym_SDL2_IsTextInputActive = NULL;
static fn_SDL2_StopTextInput     sym_SDL2_StopTextInput = NULL;
static fn_SDL3_GetKeyboardFocus  sym_SDL3_GetKeyboardFocus = NULL;
static fn_SDL3_TextInputActive   sym_SDL3_TextInputActive = NULL;
static fn_SDL3_StopTextInput     sym_SDL3_StopTextInput = NULL;
static int g_sdl_textinput_resolved = 0;
static int g_unicode_requested = 0;
static int g_textinput_stopped_count = 0;
static fn_glTexEnvf             real_glTexEnvf = NULL;
static fn_glEnable              real_glEnable = NULL;
static fn_glDisable             real_glDisable = NULL;
static fn_glAlphaFunc           real_glAlphaFunc = NULL;
static fn_glDepthMask           real_glDepthMask = NULL;
static fn_glBindFramebuffer     real_glBindFramebuffer = NULL;
static fn_glTexParameteri       real_glTexParameteri = NULL;

/* Tracked OpenGL state so Alpha-to-Coverage only applies to opaque cutout geometry */
static int g_gl_alpha_test_on = 0;
static int g_gl_blend_on = 0;
static int g_gl_depth_mask_on = 1;
static unsigned int g_gl_alpha_func = GL_GREATER_ENUM;
static float g_gl_alpha_ref = 0.0f;
static unsigned int g_gl_draw_fbo = 0;
static int g_gl_a2c_active = 0;

/* Gameplay options and original-game fixes (shared/tweaks/tweaks.lua) */
static PsyLua g_lua;
static void **sym_ScriptVM = NULL;
static fn_GetGlobalState sym_GetGlobalState = NULL;
static int g_tweaks_failed = 0;
static struct timespec g_tweaks_last;

/* Resolved Psychonauts engine symbols */
static void **sym_gGameApp = NULL;
static fn_GameApp_GetRenderCamera        sym_GetRenderCamera = NULL;
static fn_GameApp_GetCurrentCamera       sym_GetCurrentCamera = NULL;
static fn_GameApp_GetCameraChannel       sym_GetCameraChannel = NULL;
static fn_GameApp_GetRenderChannel       sym_GetRenderChannel = NULL;
static fn_GameApp_GetSceneManager        sym_GetSceneManager = NULL;
static fn_GameApp_SetAnisotropyLevel     sym_SetAnisotropyLevel = NULL;
static fn_ESceneManager_GetCurrentScene  sym_GetCurrentScene = NULL;
static fn_ECamera_GetViewportFarZ        sym_GetViewportFarZ = NULL;
static fn_ECamera_SetViewportFarZ        sym_SetViewportFarZ = NULL;
static fn_ECamera_GetFieldOfView         sym_GetFieldOfView = NULL;
static fn_ECamera_SetFieldOfView         sym_SetFieldOfView = NULL;
static fn_SpriteDataArray_ElementGet     sym_SpriteElementGet = NULL;

static fn_SpriteDrawAll orig_SpriteManager_DrawAll = NULL;
static fn_HudRender orig_RenderFrame = NULL;
static fn_CreateBitmapTexture orig_CreateBitmapTexture = NULL;
static uint8_t *g_trampoline_page = NULL;
static size_t g_trampoline_used = 0;
static int g_hud_hooks_installed = 0;
static int g_blur_hook_installed = 0;
static int g_render_hook_installed = 0;
static int g_render_started = 0;
static int g_swap_count = 0;
static int g_blur_textures_upscaled = 0;
static int g_shadow_textures_upscaled = 0;
static int g_shadow_dist_patched = 0;
static int g_postfx_patched = 0;
static int g_cam_no_auto_level_patched = 0;
static int g_logged_hud_scale = 0;

static inline int is_valid_ptr(const void *p) {
    return ((uintptr_t)p >= 0x10000u && (uintptr_t)p < 0xffff0000u);
}

/* Per-scene / per-camera tracking so multipliers never compound frame-over-frame */
static void *g_last_cam = NULL;
static float g_last_applied_farz = 0.0f;
static void *g_last_fog_scene = NULL;
static float g_last_fog_near = 0.0f;
static float g_last_fog_far = 0.0f;
static void *g_last_cull_scene = NULL;
static float g_last_cull_max = 0.0f;
static float g_last_cull_min = 0.0f;
static void *g_last_freeze_mgr = NULL;
static float g_last_thaw_sq = 0.0f;
static float g_last_freeze_sq = 0.0f;
static int   g_logged_first_frame = 0;

static void write_diag_log(const char *msg) {
    const char *home = getenv("HOME");
    if (!home || !*home) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/.local/share/Psychonauts/psygraphics.log", home);
    FILE *fp = fopen(path, "a");
    if (!fp) return;
    fputs(msg, fp);
    fclose(fp);
}

static void reset_diag_log(void) {
    const char *home = getenv("HOME");
    if (!home || !*home) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/.local/share/Psychonauts/psygraphics.log", home);
    FILE *fp = fopen(path, "w");
    if (!fp) return;
    fprintf(
        fp,
        "[psygraphics] loaded pid=%d lod=%d draw_dist=%.2f fog=%d af=%d msaa=%d mip_bias=%.2f fov=%d hud_scale=%.2f hud_aspect=%d blur=%dx shadow_res=%dx shadow_dist=%.1fx a2c=%d trilin=%d no_bloom=%d no_mblur=%d no_distort=%d cam_no_autolevel=%d wl_textfix=%d tweaks=%s lua=%d\n",
        (int)getpid(), g_lod_mode, g_draw_dist_scale, g_fog_mode,
        g_af_level, g_msaa_samples, g_mip_bias, g_fov_override,
        g_hud_scale, g_hud_fix_aspect, g_blur_quality,
        g_shadow_res, g_shadow_dist_scale, g_alpha_to_cov, g_trilinear,
        g_no_bloom, g_no_motion_blur, g_no_distortion,
        g_cam_no_auto_level, g_fix_wayland_textinput,
        psytweaks_enabled() ? g_psy_tweaks : "off", (g_lua.dostring && sym_ScriptVM) ? 1 : 0
    );
    fclose(fp);
}

static void parse_env_config(void) {
    const char *v;

    psytweaks_configure(getenv("PSY_TWEAKS"));
    g_psy_saves_blocked = psysaves_blocked();

    v = getenv("PSY_GFX_LOD");
    if (v) {
        if (strcmp(v, "max") == 0) g_lod_mode = LOD_MAX;
        else if (strcmp(v, "ultra") == 0) g_lod_mode = LOD_ULTRA;
        else if (strcmp(v, "extended") == 0) g_lod_mode = LOD_EXTENDED;
        else g_lod_mode = LOD_DEFAULT;
    }

    v = getenv("PSY_GFX_DRAW_DIST");
    if (v && *v) {
        float f = strtof(v, NULL);
        if (f >= 1.0f && f <= 4.0f) g_draw_dist_scale = f;
    }

    v = getenv("PSY_GFX_FOG");
    if (v) {
        if (strcmp(v, "off") == 0) g_fog_mode = FOG_OFF;
        else if (strcmp(v, "minimal") == 0) g_fog_mode = FOG_MINIMAL;
        else if (strcmp(v, "far") == 0) g_fog_mode = FOG_FAR;
        else g_fog_mode = FOG_DEFAULT;
    }

    v = getenv("PSY_GFX_AF");
    if (v && *v) {
        int n = atoi(v);
        if (n == 2 || n == 4 || n == 8 || n == 16) g_af_level = n;
    }

    v = getenv("PSY_GFX_MSAA");
    if (v && *v) {
        int n = atoi(v);
        if (n == 2 || n == 4 || n == 8) g_msaa_samples = n;
    }

    v = getenv("PSY_GFX_MIP_BIAS");
    if (v && *v) {
        float f = strtof(v, NULL);
        if (f >= -2.0f && f <= 1.0f) g_mip_bias = f;
    }

    v = getenv("PSY_GFX_FOV");
    if (v && *v) {
        int n = atoi(v);
        if (n >= 75 && n <= 120) g_fov_override = n;
    }

    v = getenv("PSY_GFX_HUD_SCALE");
    if (v && *v) {
        float f = strtof(v, NULL);
        if (f >= 0.50f && f <= 1.00f) g_hud_scale = f;
    }

    v = getenv("PSY_GFX_HUD_ASPECT");
    if (v && *v) {
        g_hud_fix_aspect = (atoi(v) != 0) ? 1 : 0;
    }

    v = getenv("PSY_GFX_BLUR_QUALITY");
    if (v && *v) {
        int n = atoi(v);
        if (n == 2 || n == 4 || n == 8) g_blur_quality = n;
    }

    v = getenv("PSY_GFX_SHADOW_RES");
    if (v && *v) {
        int n = atoi(v);
        if (n == 2 || n == 4 || n == 8) g_shadow_res = n;
    }

    v = getenv("PSY_GFX_SHADOW_DIST");
    if (v && *v) {
        float f = strtof(v, NULL);
        if (f >= 1.0f && f <= 10.0f) g_shadow_dist_scale = f;
    }

    v = getenv("PSY_GFX_ALPHA_TO_COV");
    if (v && *v) g_alpha_to_cov = (atoi(v) != 0) ? 1 : 0;

    v = getenv("PSY_GFX_TRILINEAR");
    if (v && *v) g_trilinear = (atoi(v) != 0) ? 1 : 0;

    v = getenv("PSY_GFX_NO_BLOOM");
    if (v && *v) g_no_bloom = (atoi(v) != 0) ? 1 : 0;

    v = getenv("PSY_GFX_NO_MOTION_BLUR");
    if (v && *v) g_no_motion_blur = (atoi(v) != 0) ? 1 : 0;

    v = getenv("PSY_GFX_NO_DISTORTION");
    if (v && *v) g_no_distortion = (atoi(v) != 0) ? 1 : 0;

    v = getenv("PSY_CAM_NO_AUTO_LEVEL");
    if (v && *v) g_cam_no_auto_level = (atoi(v) != 0) ? 1 : 0;

    v = getenv("PSY_WAYLAND_FIX_TEXTINPUT");
    if (v && *v) {
        g_fix_wayland_textinput = (atoi(v) != 0) ? 1 : 0;
    } else {
        const char *drv = getenv("SDL_VIDEODRIVER");
        const char *wl = getenv("WAYLAND_DISPLAY");
        if ((drv && strcmp(drv, "wayland") == 0) || (!drv && wl && *wl)) {
            g_fix_wayland_textinput = 1;
        }
    }
}

static void resolve_sdl_textinput_syms(void) {
    if (g_sdl_textinput_resolved) return;
    void *h2 = dlopen("libSDL2-2.0.so.0", RTLD_NOLOAD | RTLD_NOW);
    if (h2) {
        sym_SDL2_IsTextInputActive = (fn_SDL2_IsTextInputActive)dlsym(h2, "SDL_IsTextInputActive");
        sym_SDL2_StopTextInput     = (fn_SDL2_StopTextInput)dlsym(h2, "SDL_StopTextInput");
        dlclose(h2);
    }
    void *h3 = dlopen("libSDL3.so.0", RTLD_NOLOAD | RTLD_NOW);
    if (h3) {
        sym_SDL3_GetKeyboardFocus = (fn_SDL3_GetKeyboardFocus)dlsym(h3, "SDL_GetKeyboardFocus");
        sym_SDL3_TextInputActive  = (fn_SDL3_TextInputActive)dlsym(h3, "SDL_TextInputActive");
        sym_SDL3_StopTextInput    = (fn_SDL3_StopTextInput)dlsym(h3, "SDL_StopTextInput");
        dlclose(h3);
    }
    if (sym_SDL2_StopTextInput || sym_SDL3_StopTextInput) {
        g_sdl_textinput_resolved = 1;
    }
}

static void ensure_wayland_textinput_disabled(void) {
    if (!g_fix_wayland_textinput) return;
    resolve_sdl_textinput_syms();
    if (sym_SDL2_StopTextInput) {
        if (!sym_SDL2_IsTextInputActive || sym_SDL2_IsTextInputActive()) {
            sym_SDL2_StopTextInput();
            g_textinput_stopped_count++;
        }
    }
    if (sym_SDL3_GetKeyboardFocus && sym_SDL3_StopTextInput) {
        void *win = sym_SDL3_GetKeyboardFocus();
        if (is_valid_ptr(win)) {
            if (!sym_SDL3_TextInputActive || sym_SDL3_TextInputActive(win)) {
                sym_SDL3_StopTextInput(win);
                g_textinput_stopped_count++;
            }
        }
    }
}

static void scale_active_ui_sprites(void *app, void *sprite_mgr) {
    if (!is_valid_ptr(app) || !is_valid_ptr(sprite_mgr) || !sym_SpriteElementGet) return;
    void     *data_arr = *(void **)sprite_mgr;
    uint32_t *id_list  = *(uint32_t **)((char *)sprite_mgr + 0x04);
    uint32_t  count    = *(uint32_t *)((char *)sprite_mgr + 0x0c);
    if (!is_valid_ptr(data_arr) || !is_valid_ptr(id_list) || count == 0 || count > 4096) return;

    float sx = g_hud_scale;
    float sy = g_hud_scale;
    if (g_hud_fix_aspect) {
        void *renderer = *(void **)((char *)app + 0x208);
        if (is_valid_ptr(renderer)) {
            int sw = *(int *)((char *)renderer + 0x2c4);
            int sh = *(int *)((char *)renderer + 0x2c8);
            if (sw > 0 && sh > 0) {
                float aspect = (float)sw / (float)sh;
                float ratio = (4.0f / 3.0f) / aspect;
                if (ratio > 0.35f && ratio < 0.995f) {
                    sx *= ratio;
                }
            }
        }
    }

    if (fabsf(sx - 1.0f) < 0.005f && fabsf(sy - 1.0f) < 0.005f) return;

    const float margin_x = 12.0f;
    const float margin_y = 10.0f;
    int scaled = 0;

    for (uint32_t i = 0; i < count; i++) {
        uint8_t *sp = (uint8_t *)sym_SpriteElementGet(data_arr, id_list[i]);
        if (!is_valid_ptr(sp)) continue;
        float *v = (float *)(sp + 0x24);
        float min_x = v[0], max_x = v[0];
        float min_y = v[1], max_y = v[1];
        for (int k = 1; k < 4; k++) {
            float vx = v[k * 2 + 0];
            float vy = v[k * 2 + 1];
            if (vx < min_x) min_x = vx;
            if (vx > max_x) max_x = vx;
            if (vy < min_y) min_y = vy;
            if (vy > max_y) max_y = vy;
        }
        float bw = max_x - min_x;
        float bh = max_y - min_y;
        /* Keep full-screen fades, blur overlays, backgrounds, and letterbox bars untouched */
        if ((bw > 560.0f && bh > 360.0f) || (bw > 620.0f && bh > 180.0f)) continue;

        float cx = 0.5f * (min_x + max_x);
        float cy = 0.5f * (min_y + max_y);
        float ax, ay;
        /* Edge/HUD elements anchor into their nearest screen corner; centered popups scale around center */
        if (cx < 210.0f || cx > 430.0f || cy < 150.0f || cy > 330.0f) {
            ax = (cx < 320.0f) ? margin_x : (640.0f - margin_x);
            ay = (cy < 240.0f) ? margin_y : (480.0f - margin_y);
        } else {
            ax = 320.0f;
            ay = 240.0f;
        }
        for (int k = 0; k < 4; k++) {
            v[k * 2 + 0] = ax + (v[k * 2 + 0] - ax) * sx;
            v[k * 2 + 1] = ay + (v[k * 2 + 1] - ay) * sy;
        }
        scaled++;
    }

    if (scaled > 0 && !g_logged_hud_scale) {
        g_logged_hud_scale = 1;
        char buf[256];
        snprintf(buf, sizeof(buf), "[psygraphics] HUD/UI scaling active: scaled %d sprites (sx=%.3f, sy=%.3f)\n", scaled, sx, sy);
        write_diag_log(buf);
    }
}

static void hook_SpriteManager_DrawAll(void *self, const void *trans, const void *scale) {
    if (!orig_SpriteManager_DrawAll) return;
    void *app = is_valid_ptr(sym_gGameApp) ? *sym_gGameApp : NULL;
    if (is_valid_ptr(app) && is_valid_ptr(self)) {
        scale_active_ui_sprites(app, self);
    }
    orig_SpriteManager_DrawAll(self, trans, scale);
}

static uint32_t hook_CreateBitmapTexture(
    void *self, uint32_t fmt, uint32_t w, uint32_t h, uint32_t levels, uint32_t flags, uint32_t extra
) {
    if (!orig_CreateBitmapTexture) return 0;
    if (levels <= 1 && (flags & 0x8u) != 0) {
        /* 1. Projected character & NPC shadow maps (128x128 Raz, 64x64 NPCs) */
        if (g_shadow_res > 1 && flags == 0x8u &&
            ((w == 128 && h == 128) || (w == 64 && h == 64))) {
            uint32_t nw = w * (uint32_t)g_shadow_res;
            uint32_t nh = h * (uint32_t)g_shadow_res;
            if (nw > 2048) nw = 2048;
            if (nh > 2048) nh = 2048;
            g_shadow_textures_upscaled++;
            w = nw;
            h = nh;
        }
        /* 2. Menu blur/DOF and glare/bloom screen targets (GameApp::CreateScreenTargetTextures uses flags == 0xC) */
        else if (g_blur_quality > 1 && flags == 0xCu &&
                 ((w == 160 && h == 120) || (w == 320 && h == 240) ||
                  (w == 80 && h == 60) || (w == 32 && h == 32))) {
            uint32_t nw = w * (uint32_t)g_blur_quality;
            uint32_t nh = h * (uint32_t)g_blur_quality;
            if (nw > 2560) {
                nh = (nh * 2560u) / nw;
                nw = 2560;
            }
            if (nh > 2560) {
                nw = (nw * 2560u) / nh;
                nh = 2560;
            }
            g_blur_textures_upscaled++;
            w = nw;
            h = nh;
        }
    }
    return orig_CreateBitmapTexture(self, fmt, w, h, levels, flags, extra);
}

static void *install_x86_hook(void *target, const uint8_t *expected, size_t nbytes, void *detour) {
    if (!target || !detour || nbytes < 5 || nbytes > 16) return NULL;
    if (memcmp(target, expected, nbytes) != 0) return NULL;

    if (!g_trampoline_page) {
        g_trampoline_page = (uint8_t *)mmap(
            NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0
        );
        if (g_trampoline_page == MAP_FAILED) {
            g_trampoline_page = NULL;
            return NULL;
        }
        g_trampoline_used = 0;
    }
    if (g_trampoline_used + nbytes + 5 > 4096) return NULL;

    uint8_t *tramp = g_trampoline_page + g_trampoline_used;
    memcpy(tramp, target, nbytes);
    tramp[nbytes] = 0xE9;
    int32_t back_rel = (int32_t)(((uintptr_t)target + nbytes) - ((uintptr_t)tramp + nbytes + 5));
    memcpy(tramp + nbytes + 1, &back_rel, 4);
    g_trampoline_used += (nbytes + 5 + 15) & ~(size_t)15;

    long page_sz = sysconf(_SC_PAGESIZE);
    if (page_sz <= 0) page_sz = 4096;
    uintptr_t page_start = (uintptr_t)target & ~(uintptr_t)(page_sz - 1);
    size_t protect_len = (size_t)(((uintptr_t)target + nbytes) - page_start);
    if (mprotect((void *)page_start, protect_len, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        return NULL;
    }

    uint8_t *dst = (uint8_t *)target;
    dst[0] = 0xE9;
    int32_t fwd_rel = (int32_t)((uintptr_t)detour - ((uintptr_t)target + 5));
    memcpy(dst + 1, &fwd_rel, 4);
    for (size_t i = 5; i < nbytes; i++) dst[i] = 0x90;

    mprotect((void *)page_start, protect_len, PROT_READ | PROT_EXEC);
    return (void *)tramp;
}

static void install_hud_hooks_if_needed(void) {
    if (g_hud_hooks_installed) return;
    g_hud_hooks_installed = 1;
    if (g_hud_scale >= 0.995f && !g_hud_fix_aspect) return;
    if (!sym_SpriteElementGet) return;

    void *p_draw = dlsym(RTLD_DEFAULT, "_ZN14ESpriteManager7DrawAllEPK5EVec2S2_");
    if (p_draw) {
        /* push ebp; mov ebp,esp; push esi; push ebx */
        static const uint8_t expected_draw[5] = { 0x55, 0x89, 0xE5, 0x56, 0x53 };
        orig_SpriteManager_DrawAll = (fn_SpriteDrawAll)install_x86_hook(
            p_draw, expected_draw, sizeof(expected_draw), (void *)hook_SpriteManager_DrawAll
        );
    }
}

static int patch_function_ret(void *target) {
    if (!target) return 0;
    const uint8_t *p = (const uint8_t *)target;
    /* Verify standard cdecl prologue: push ebp; mov ebp,esp (55 89 E5) */
    if (p[0] != 0x55 || p[1] != 0x89 || p[2] != 0xE5) return 0;
    long page_sz = sysconf(_SC_PAGESIZE);
    if (page_sz <= 0) page_sz = 4096;
    uintptr_t page_start = (uintptr_t)target & ~(uintptr_t)(page_sz - 1);
    if (mprotect((void *)page_start, (size_t)page_sz, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        return 0;
    }
    *(uint8_t *)target = 0xC3; /* ret */
    mprotect((void *)page_start, (size_t)page_sz, PROT_READ | PROT_EXEC);
    return 1;
}

static void patch_npc_shadow_distance_if_needed(void) {
    if (g_shadow_dist_scale <= 1.01f) return;
    void *fn = dlsym(RTLD_DEFAULT, "_ZN7GameApp31renderProjectedShadowsToTextureEv");
    if (!fn) return;
    const uint8_t *code = (const uint8_t *)fn;
    /* Scan for mov [player_dist=1000.0f], eax followed closely by mov [npc_dist=100.0f], eax */
    for (size_t i = 0; i < 0x900; i++) {
        if (code[i] == 0xA1 && code[i + 5] == 0xEB && code[i + 7] == 0xA1) {
            uint32_t addr_player = 0, addr_npc = 0;
            memcpy(&addr_player, code + i + 1, 4);
            memcpy(&addr_npc, code + i + 8, 4);
            if (addr_player > 0x08048000u && addr_npc > 0x08048000u &&
                addr_player < 0x09000000u && addr_npc < 0x09000000u) {
                float pval = *(const float *)(uintptr_t)addr_player;
                float nval = *(const float *)(uintptr_t)addr_npc;
                if (fabsf(pval - 1000.0f) < 1.0f && fabsf(nval - 100.0f) < 1.0f) {
                    long page_sz = sysconf(_SC_PAGESIZE);
                    if (page_sz <= 0) page_sz = 4096;
                    uintptr_t page_start = (uintptr_t)addr_npc & ~(uintptr_t)(page_sz - 1);
                    if (mprotect((void *)page_start, (size_t)page_sz, PROT_READ | PROT_WRITE) == 0) {
                        float target = 100.0f * g_shadow_dist_scale;
                        if (target > 1000.0f) target = 1000.0f;
                        *(float *)(uintptr_t)addr_npc = target;
                        mprotect((void *)page_start, (size_t)page_sz, PROT_READ);
                        g_shadow_dist_patched = 1;
                    }
                    break;
                }
            }
        }
    }
}

static void install_postfx_and_texture_patches(void) {
    if (g_postfx_patched) return;
    g_postfx_patched = 1;

    /* Always prevent legacy low-VRAM automatic texture downscaling when enhanced graphics are active */
    patch_function_ret(dlsym(RTLD_DEFAULT, "_ZN19EGameTextureManager18AutoReduceTexturesEj"));

    if (g_no_bloom) {
        patch_function_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp19renderGlareToScreenEPK5EVec2S2_"));
    }
    if (g_no_motion_blur) {
        patch_function_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp24renderMotionBlurToScreenEv"));
    }
    if (g_no_distortion) {
        patch_function_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp25renderPsychedelicToScreenEv"));
        patch_function_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp23ApplyDistortionToScreenEjfRK5EVec3P5ERect"));
    }
}

static void patch_camera_no_auto_level_if_needed(void) {
    if (!g_cam_no_auto_level) return;
    void *fn = dlsym(RTLD_DEFAULT, "_ZN7ECamera17UpdateChaseCameraEPK5Inputf");
    if (!is_valid_ptr(fn)) return;
    /*
     * Inside ECamera::UpdateChaseCamera(Input const*, float), whenever Raz moves or turns,
     * the engine clears bit 2 (0x04 = m_bPreserveUserAltitude) of this+0xa38:
     *   0F B6 90 38 0A 00 00   movzbl 0xa38(%eax), %edx
     *   83 E2 FB               and    $-5, %edx
     *   88 90 38 0A 00 00      mov    %dl, 0xa38(%eax)
     * Changing 0xFB -> 0xFF keeps bit 2 intact so the camera holds the vertical pitch
     * aimed by the player while moving instead of springing back down to default altitude.
     */
    static const uint8_t pat[16] = {
        0x0F, 0xB6, 0x90, 0x38, 0x0A, 0x00, 0x00,
        0x83, 0xE2, 0xFB,
        0x88, 0x90, 0x38, 0x0A, 0x00, 0x00,
    };
    uint8_t *code = (uint8_t *)fn;
    for (size_t i = 0; i < 0x2000; i++) {
        if (memcmp(code + i, pat, sizeof(pat)) == 0) {
            uint8_t *imm = code + i + 9;
            long page_sz = sysconf(_SC_PAGESIZE);
            if (page_sz <= 0) page_sz = 4096;
            uintptr_t page_start = (uintptr_t)imm & ~(uintptr_t)(page_sz - 1);
            if (mprotect((void *)page_start, (size_t)page_sz, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
                *imm = 0xFF;
                mprotect((void *)page_start, (size_t)page_sz, PROT_READ | PROT_EXEC);
                g_cam_no_auto_level_patched = 1;
            }
            break;
        }
    }
}

static void apply_frame_enhancements(void *self_app);

static void resolve_tweaks(void) {
    if (!psytweaks_enabled()) return;
    sym_ScriptVM       = (void **)psy_find_symbol("_ZN9EScriptVM12m_spScriptVME");
    sym_GetGlobalState = (fn_GetGlobalState)psy_find_symbol("_ZN9EScriptVM14GetGlobalStateEv");
    g_lua.gettop    = (int (*)(void *))psy_find_symbol("lua_gettop");
    g_lua.settop    = (void (*)(void *, int))psy_find_symbol("lua_settop");
    g_lua.getglobal = (void (*)(void *, const char *))psy_find_symbol("lua_getglobal");
    g_lua.type      = (int (*)(void *, int))psy_find_symbol("lua_type");
    g_lua.dostring  = (int (*)(void *, const char *))psy_find_symbol("lua_dostring");
}

/* Runs the tweaks about once a second. Only the main thread may use Lua, because the loading
 * screen can draw from another thread while a level's scripts are being set up. */
static void run_tweaks(void) {
    if (!psytweaks_enabled() || g_tweaks_failed || !is_valid_ptr(sym_ScriptVM) || !sym_GetGlobalState) return;
    if (syscall(SYS_gettid) != getpid()) return;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double since = (double)(now.tv_sec - g_tweaks_last.tv_sec) + (double)(now.tv_nsec - g_tweaks_last.tv_nsec) / 1e9;
    if (since >= 0.0 && since < 1.0) return;
    g_tweaks_last = now;

    void *vm = *sym_ScriptVM;
    void *L = is_valid_ptr(vm) ? sym_GetGlobalState(vm) : NULL;
    if (!is_valid_ptr(L)) return;
    if (psytweaks_run(&g_lua, L) < 0) {
        g_tweaks_failed = 1;
        write_diag_log("[psygraphics] tweaks turned off: the script did not run\n");
    }
}

static void hook_RenderFrame(void *self) {
    g_render_started = 1;
    apply_frame_enhancements(self);
    run_tweaks();
    if (orig_RenderFrame) {
        orig_RenderFrame(self);
    }
}

static void install_render_hook_if_needed(void) {
    if (g_render_hook_installed) return;
    g_render_hook_installed = 1;
    void *p_rf = dlsym(RTLD_DEFAULT, "_ZN7GameApp11RenderFrameEv");
    if (p_rf) {
        /* push ebp; mov ebp,esp; push esi; push ebx */
        static const uint8_t expected_rf[5] = { 0x55, 0x89, 0xE5, 0x56, 0x53 };
        orig_RenderFrame = (fn_HudRender)install_x86_hook(
            p_rf, expected_rf, sizeof(expected_rf), (void *)hook_RenderFrame
        );
    }
}

static void install_blur_hook_if_needed(void) {
    if (g_blur_hook_installed) return;
    g_blur_hook_installed = 1;
    if (g_blur_quality <= 1 && g_shadow_res <= 1) return;

    void *p_cbt = dlsym(RTLD_DEFAULT, "_ZN9ERenderer19CreateBitmapTextureE13TEXTUREFORMATjjjjj");
    if (p_cbt) {
        /* push ebp; mov ebp,esp; push esi; push ebx */
        static const uint8_t expected_cbt[5] = { 0x55, 0x89, 0xE5, 0x56, 0x53 };
        orig_CreateBitmapTexture = (fn_CreateBitmapTexture)install_x86_hook(
            p_cbt, expected_cbt, sizeof(expected_cbt), (void *)hook_CreateBitmapTexture
        );
    }
}

static void init_once(void) {
    if (g_initialized) return;
    g_initialized = 1;

    parse_env_config();

    real_SDL_GL_SetAttribute = (fn_SDL_GL_SetAttribute)dlsym(RTLD_NEXT, "SDL_GL_SetAttribute");
    real_SDL_GL_SwapBuffers = (fn_SDL_GL_SwapBuffers)dlsym(RTLD_NEXT, "SDL_GL_SwapBuffers");
    real_SDL_GL_GetProcAddress = (fn_SDL_GL_GetProcAddress)dlsym(RTLD_NEXT, "SDL_GL_GetProcAddress");
    real_SDL_EnableUNICODE = (fn_SDL_EnableUNICODE)dlsym(RTLD_NEXT, "SDL_EnableUNICODE");
    real_SDL_PollEvent = (fn_SDL_PollEvent)dlsym(RTLD_NEXT, "SDL_PollEvent");

    sym_gGameApp = (void **)dlsym(RTLD_DEFAULT, "gGameApp");
    if (!sym_gGameApp && psytweaks_enabled()) sym_gGameApp = (void **)psy_find_symbol("gGameApp");
    if (!sym_gGameApp) {
        g_is_psychonauts = 0;
        return;
    }
    g_is_psychonauts = 1;

    sym_GetRenderCamera    = (fn_GameApp_GetRenderCamera)dlsym(RTLD_DEFAULT, "_ZN7GameApp15GetRenderCameraEv");
    sym_GetCurrentCamera   = (fn_GameApp_GetCurrentCamera)dlsym(RTLD_DEFAULT, "_ZN7GameApp16GetCurrentCameraEv");
    sym_GetCameraChannel   = (fn_GameApp_GetCameraChannel)dlsym(RTLD_DEFAULT, "_ZN7GameApp16GetCameraChannelEj");
    sym_GetRenderChannel   = (fn_GameApp_GetRenderChannel)dlsym(RTLD_DEFAULT, "_ZN7GameApp16GetRenderChannelEv");
    sym_GetSceneManager    = (fn_GameApp_GetSceneManager)dlsym(RTLD_DEFAULT, "_ZN7GameApp15GetSceneManagerEv");
    sym_SetAnisotropyLevel = (fn_GameApp_SetAnisotropyLevel)dlsym(RTLD_DEFAULT, "_ZN7GameApp18SetAnisotropyLevelEf");
    sym_GetCurrentScene    = (fn_ESceneManager_GetCurrentScene)dlsym(RTLD_DEFAULT, "_ZN13ESceneManager15GetCurrentSceneEv");
    sym_GetViewportFarZ    = (fn_ECamera_GetViewportFarZ)dlsym(RTLD_DEFAULT, "_ZN7ECamera15GetViewportFarZEv");
    sym_SetViewportFarZ    = (fn_ECamera_SetViewportFarZ)dlsym(RTLD_DEFAULT, "_ZN7ECamera15SetViewportFarZEf");
    sym_GetFieldOfView     = (fn_ECamera_GetFieldOfView)dlsym(RTLD_DEFAULT, "_ZN7ECamera14GetFieldOfViewEv");
    sym_SetFieldOfView     = (fn_ECamera_SetFieldOfView)dlsym(RTLD_DEFAULT, "_ZN7ECamera14SetFieldOfViewEffff");
    sym_SpriteElementGet   = (fn_SpriteDataArray_ElementGet)dlsym(RTLD_DEFAULT, "_ZN10EDataArrayI7ESpriteE10ElementGetEj");
    resolve_tweaks();
    reset_diag_log();
    install_render_hook_if_needed();
    install_hud_hooks_if_needed();
    install_blur_hook_if_needed();
    patch_npc_shadow_distance_if_needed();
    install_postfx_and_texture_patches();
    patch_camera_no_auto_level_if_needed();
}

static void apply_frame_enhancements(void *self_app) {
    ensure_wayland_textinput_disabled();

    if (!g_is_psychonauts || !is_valid_ptr(sym_gGameApp)) return;
    void *global_app = *sym_gGameApp;
    void *app = is_valid_ptr(self_app) ? self_app : global_app;
    if (!is_valid_ptr(app)) return;
    /* Guard against mid-shutdown frames where gGameApp has already been cleared or differs */
    if (is_valid_ptr(self_app) && global_app != NULL && global_app != self_app) return;

    /* 1. Mesh LOD / Object Detail Distance (EMesh::GetLODForCamera) */
    if (g_lod_mode == LOD_MAX) {
        /* GameApp + 0xf0 = m_iForceLOD (1 = highest polygon detail LOD 1) */
        *((uint8_t *)((char *)app + 0xf0)) = 1;
    } else if (g_lod_mode == LOD_EXTENDED || g_lod_mode == LOD_ULTRA) {
        *((uint8_t *)((char *)app + 0xf0)) = 0;
        void *ch = sym_GetCameraChannel ? sym_GetCameraChannel(app, 0) : NULL;
        if (!is_valid_ptr(ch) && sym_GetRenderChannel) ch = sym_GetRenderChannel(app);
        if (is_valid_ptr(ch)) {
            /* CameraChannel + 0x14 = m_fLODBias added to camera-to-mesh distance */
            *((float *)((char *)ch + 0x14)) = (g_lod_mode == LOD_ULTRA) ? -5000.0f : -2000.0f;
        }
    }

    /* 2. Anisotropic Filtering (GameApp::SetAnisotropicFiltering multiplies level by 4.0f) */
    if (g_af_level > 0 && sym_SetAnisotropyLevel) {
        *((uint8_t *)((char *)app + 0xbd)) = 1;
        sym_SetAnisotropyLevel(app, (float)g_af_level / 4.0f);
    }

    /* 3. Texture Sharpness (OpenGL Mipmap LOD Bias) */
    if (fabsf(g_mip_bias) > 0.01f) {
        if (!real_glTexEnvf) {
            if (real_SDL_GL_GetProcAddress) {
                real_glTexEnvf = (fn_glTexEnvf)real_SDL_GL_GetProcAddress("glTexEnvf");
            }
            if (!real_glTexEnvf) {
                real_glTexEnvf = (fn_glTexEnvf)dlsym(RTLD_DEFAULT, "glTexEnvf");
            }
        }
        if (real_glTexEnvf) {
            real_glTexEnvf(GL_TEXTURE_FILTER_CONTROL_ENUM, GL_TEXTURE_LOD_BIAS_ENUM, g_mip_bias);
        }
    }

    /* 4. Camera Far Clip Plane (Draw Distance) and Field of View on active gameplay camera */
    void *cam = sym_GetCurrentCamera ? sym_GetCurrentCamera(app) : NULL;
    if (!is_valid_ptr(cam) && sym_GetRenderCamera) cam = sym_GetRenderCamera(app);
    if (is_valid_ptr(cam)) {
        if (g_draw_dist_scale > 1.01f && sym_GetViewportFarZ && sym_SetViewportFarZ) {
            float cur_farz = sym_GetViewportFarZ(cam);
            if (cur_farz > 10.0f && cur_farz < 900000.0f) {
                if (cam != g_last_cam || fabsf(cur_farz - g_last_applied_farz) > 1.0f) {
                    float target = cur_farz * g_draw_dist_scale;
                    if (target > 1000000.0f) target = 1000000.0f;
                    sym_SetViewportFarZ(cam, target);
                    g_last_cam = cam;
                    g_last_applied_farz = target;
                }
            }
        }

        if (g_fov_override >= 75 && g_fov_override <= 120 && sym_GetFieldOfView && sym_SetFieldOfView) {
            float cur_fov = sym_GetFieldOfView(cam);
            /* Only override default gameplay chase FOV (104 deg) so cutscene zooms stay intact */
            if (fabsf(cur_fov - 104.0f) < 1.5f) {
                sym_SetFieldOfView(cam, (float)g_fov_override, 0.0f, 0.0f, 0.0f);
            }
        }
    }

    /* 5. EFreezeManager prop/grass freeze & fade distances (GameApp + 0x250 -> +0x44 thawSq, +0x48 freezeSq) */
    float dist_factor = g_draw_dist_scale;
    if (g_lod_mode == LOD_MAX && dist_factor < 4.0f) dist_factor = 4.0f;
    else if (g_lod_mode == LOD_ULTRA && dist_factor < 3.0f) dist_factor = 3.0f;
    else if (g_lod_mode == LOD_EXTENDED && dist_factor < 2.0f) dist_factor = 2.0f;

    if (dist_factor > 1.01f) {
        void *freeze_mgr = *(void **)((char *)app + 0x250);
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

    /* 6. Scene Detail Culling (grass/small-object pixelated fade-out) and Distance Fog */
    if (sym_GetSceneManager && sym_GetCurrentScene) {
        void *mgr = sym_GetSceneManager(app);
        void *scene = is_valid_ptr(mgr) ? sym_GetCurrentScene(mgr) : NULL;
        if (is_valid_ptr(scene)) {
            /* Disable Shader LOD on Ultra / Maximum so distant mountains & rocks keep full detail shaders */
            if (g_lod_mode == LOD_ULTRA || g_lod_mode == LOD_MAX) {
                *((uint8_t *)((char *)scene + 0x15c)) = 0;
            }

            /* Detail Culling: EScene + 0x50 = m_fDetailCullMax, + 0x54 = m_fDetailCullMin */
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
                            /* Virtually eliminate small-object/grass stipple fade-out */
                            new_max = 0.001f;
                            new_min = 0.0f;
                        } else {
                            float div = dist_factor;
                            new_max = cur_max / div;
                            new_min = cur_min / div;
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
                            g_last_fog_near = new_near;
                            g_last_fog_far  = new_far;
                        }
                    }
                }
            }
        }
    }

    if (!g_logged_first_frame) {
        g_logged_first_frame = 1;
        char buf[512];
        snprintf(
            buf, sizeof(buf),
            "[psygraphics] first frame active: cam=%p spriteDrawHook=%d rtHook=%d blurTex=%d shadowTex=%d shadowDistPatched=%d camNoAutoLevel=%d textInputStopped=%d farZ=%.1f cull=(%.4f,%.4f) freezeSq=(%.1f,%.1f)\n",
            cam,
            orig_SpriteManager_DrawAll != NULL ? 1 : 0,
            orig_CreateBitmapTexture != NULL ? 1 : 0,
            g_blur_textures_upscaled,
            g_shadow_textures_upscaled,
            g_shadow_dist_patched,
            g_cam_no_auto_level_patched,
            g_textinput_stopped_count,
            g_last_applied_farz,
            g_last_cull_max, g_last_cull_min,
            g_last_thaw_sq, g_last_freeze_sq
        );
        write_diag_log(buf);
    }
}

static void sync_alpha_to_coverage(void) {
    if (!g_is_psychonauts || !g_alpha_to_cov || !real_glEnable || !real_glDisable) return;
    /*
     * Only activate GL_SAMPLE_ALPHA_TO_COVERAGE for opaque cutout geometry (foliage/grass/fences):
     * - GL_ALPHA_TEST enabled with a real cutout reference (>= 0.25)
     * - GL_BLEND disabled (never dither semi-transparent glass, water, figments, ghosts, particles)
     * - Depth writes enabled (opaque pass)
     * - Drawing to the main MSAA backbuffer (FBO 0), not offscreen blur/shadow/glare FBOs
     */
    int want = (g_gl_alpha_test_on &&
                !g_gl_blend_on &&
                g_gl_depth_mask_on &&
                g_gl_draw_fbo == 0u &&
                (g_gl_alpha_func == GL_GREATER_ENUM || g_gl_alpha_func == GL_GEQUAL_ENUM) &&
                g_gl_alpha_ref >= 0.25f) ? 1 : 0;
    if (want != g_gl_a2c_active) {
        g_gl_a2c_active = want;
        if (want) real_glEnable(GL_SAMPLE_ALPHA_TO_COV_ENUM);
        else      real_glDisable(GL_SAMPLE_ALPHA_TO_COV_ENUM);
    }
}

static void wrap_glEnable(unsigned int cap) {
    if (real_glEnable) {
        real_glEnable(cap);
        if (g_is_psychonauts && g_alpha_to_cov) {
            if (cap == GL_ALPHA_TEST_ENUM) {
                g_gl_alpha_test_on = 1;
                sync_alpha_to_coverage();
            } else if (cap == GL_BLEND_ENUM) {
                g_gl_blend_on = 1;
                sync_alpha_to_coverage();
            }
        }
    }
}

static void wrap_glDisable(unsigned int cap) {
    if (real_glDisable) {
        real_glDisable(cap);
        if (g_is_psychonauts && g_alpha_to_cov) {
            if (cap == GL_ALPHA_TEST_ENUM) {
                g_gl_alpha_test_on = 0;
                sync_alpha_to_coverage();
            } else if (cap == GL_BLEND_ENUM) {
                g_gl_blend_on = 0;
                sync_alpha_to_coverage();
            }
        }
    }
}

static void wrap_glAlphaFunc(unsigned int func, float ref) {
    if (real_glAlphaFunc) {
        real_glAlphaFunc(func, ref);
        if (g_is_psychonauts && g_alpha_to_cov) {
            g_gl_alpha_func = func;
            g_gl_alpha_ref = ref;
            sync_alpha_to_coverage();
        }
    }
}

static void wrap_glDepthMask(unsigned char flag) {
    if (real_glDepthMask) {
        real_glDepthMask(flag);
        if (g_is_psychonauts && g_alpha_to_cov) {
            g_gl_depth_mask_on = (flag != 0) ? 1 : 0;
            sync_alpha_to_coverage();
        }
    }
}

static void wrap_glBindFramebuffer(unsigned int target, unsigned int framebuffer) {
    if (real_glBindFramebuffer) {
        real_glBindFramebuffer(target, framebuffer);
        if (g_is_psychonauts && g_alpha_to_cov &&
            (target == GL_FRAMEBUFFER_EXT_ENUM || target == GL_DRAW_FRAMEBUFFER_EXT_ENUM)) {
            g_gl_draw_fbo = framebuffer;
            sync_alpha_to_coverage();
        }
    }
}

static void wrap_glTexParameteri(unsigned int target, unsigned int pname, int param) {
    if (real_glTexParameteri) {
        if (g_is_psychonauts && g_trilinear &&
            pname == GL_TEXTURE_MIN_FILTER_ENUM && param == (int)GL_LINEAR_MIPMAP_NEAREST_ENUM) {
            param = (int)GL_LINEAR_MIPMAP_LINEAR_ENUM;
        }
        real_glTexParameteri(target, pname, param);
    }
}

void *SDL_GL_GetProcAddress(const char *proc) {
    init_once();
    void *fn = real_SDL_GL_GetProcAddress ? real_SDL_GL_GetProcAddress(proc) : NULL;
    if (g_is_psychonauts && proc && fn) {
        if (g_alpha_to_cov) {
            if (strcmp(proc, "glEnable") == 0) {
                real_glEnable = (fn_glEnable)fn;
                return (void *)wrap_glEnable;
            }
            if (strcmp(proc, "glDisable") == 0) {
                real_glDisable = (fn_glDisable)fn;
                return (void *)wrap_glDisable;
            }
            if (strcmp(proc, "glAlphaFunc") == 0) {
                real_glAlphaFunc = (fn_glAlphaFunc)fn;
                return (void *)wrap_glAlphaFunc;
            }
            if (strcmp(proc, "glDepthMask") == 0) {
                real_glDepthMask = (fn_glDepthMask)fn;
                return (void *)wrap_glDepthMask;
            }
            if (strcmp(proc, "glBindFramebufferEXT") == 0 || strcmp(proc, "glBindFramebuffer") == 0) {
                real_glBindFramebuffer = (fn_glBindFramebuffer)fn;
                return (void *)wrap_glBindFramebuffer;
            }
        }
        if (g_trilinear && strcmp(proc, "glTexParameteri") == 0) {
            real_glTexParameteri = (fn_glTexParameteri)fn;
            return (void *)wrap_glTexParameteri;
        }
    }
    return fn;
}

int SDL_GL_SetAttribute(int attr, int value) {
    init_once();
    if (g_is_psychonauts && g_msaa_samples > 0 && attr == SDL_GL_MULTISAMPLESAMPLES_ATTR && value == 4) {
        /* Override the game's hardcoded 4x MSAA request while keeping its 2x/0x fallbacks intact */
        value = g_msaa_samples;
    }
    if (real_SDL_GL_SetAttribute) {
        return real_SDL_GL_SetAttribute(attr, value);
    }
    return -1;
}

int SDL_EnableUNICODE(int enable) {
    init_once();
    int prev = g_unicode_requested;
    if (enable >= 0) {
        g_unicode_requested = (enable != 0) ? 1 : 0;
    }
    if (g_is_psychonauts && g_fix_wayland_textinput) {
        /*
         * Keep SDL 1.2 UNICODE mode off in sdl12-compat so sdl2-compat / SDL3 never
         * activates Wayland zwp_text_input_v3 (which causes KDE Plasma 6 KWin to intercept
         * held letter keys like A, S, D, C for press-and-hold accent/IME popups).
         * ASCII unicode values for profile/text entry are synthesized cleanly in SDL_PollEvent.
         */
        if (real_SDL_EnableUNICODE && enable > 0) {
            real_SDL_EnableUNICODE(0);
        }
        return prev;
    }
    if (real_SDL_EnableUNICODE) {
        return real_SDL_EnableUNICODE(enable);
    }
    return prev;
}

int SDL_PollEvent(void *event) {
    init_once();
    if (!real_SDL_PollEvent) return 0;
    int res = real_SDL_PollEvent(event);
    if (res == 1 && event && g_is_psychonauts && g_fix_wayland_textinput && g_unicode_requested) {
        uint8_t *ev = (uint8_t *)event;
        if (ev[0] == 2) { /* SDL_KEYDOWN */
            int32_t sym = *(int32_t *)(ev + 8);
            uint32_t mod = *(uint32_t *)(ev + 12);
            uint16_t *uni = (uint16_t *)(ev + 16);
            if (*uni == 0) {
                if (sym >= 0x20 && sym <= 0x7e) {
                    int shift = ((mod & 0x03u) != 0) ? 1 : 0;
                    int caps  = ((mod & 0x2000u) != 0) ? 1 : 0;
                    if (sym >= 'a' && sym <= 'z' && (shift ^ caps)) {
                        *uni = (uint16_t)(sym - 'a' + 'A');
                    } else {
                        *uni = (uint16_t)sym;
                    }
                } else if (sym == 0x08 || sym == 0x09 || sym == 0x0d || sym == 0x1b) {
                    *uni = (uint16_t)sym;
                }
            }
        }
    }
    return res;
}

void SDL_GL_SwapBuffers(void) {
    init_once();
    g_swap_count++;
    if (g_swap_count <= 5) {
        ensure_wayland_textinput_disabled();
    }
    /* Never touch gGameApp during ERenderer::initPlatform() before GameApp::StartUp() finishes */
    if (orig_RenderFrame == NULL && g_swap_count >= 5) {
        apply_frame_enhancements(NULL);
        run_tweaks();
    }
    if (real_SDL_GL_SwapBuffers) {
        real_SDL_GL_SwapBuffers();
    }
}
