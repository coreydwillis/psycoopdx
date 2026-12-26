/*
 * libpsygraphics.dylib: Optional macOS runtime graphics enhancer for Psychonauts (2005).
 *
 * Loaded via DYLD_INSERT_LIBRARIES when enhanced graphics options or camera pitch hold
 * are active in Brain Tumbler.
 *
 * Because the 64-bit macOS port statically links SDL2, resolves OpenGL dynamically via
 * dlsym(), uses MojoShader shaders, and exports its C++ engine symbols, this library:
 *   1. Hooks Psychonauts engine functions directly on x86_64 (RenderFrame, CreateBitmapTexture,
 *      GetLODForCamera, SetDetailCullingAlpha, EFreezeManager::ProcessFrame, SetViewportFarZ)
 *      using Mach vm_protect + W^X-safe trampolines.
 *   2. Interposes dlsym() to wrap dynamically resolved OpenGL calls (glTexParameteri,
 *      glSamplerParameteri, glEnable, glDisable, glAlphaFunc, glDepthMask, glBindFramebuffer)
 *      for Anisotropic Filtering, Trilinear Filtering, Mipmap LOD Bias, and transparency-safe
 *      Alpha-to-Coverage.
 */
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <limits.h>
#include <mach/mach.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include "../shared/psysymbols.h"
#include "../shared/psytweaks.h"
#include "../shared/psysaves.h"

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_TEXTURE_FILTER_CONTROL
#define GL_TEXTURE_FILTER_CONTROL 0x8500
#endif
#ifndef GL_TEXTURE_LOD_BIAS
#define GL_TEXTURE_LOD_BIAS 0x8501
#endif
#ifndef GL_SAMPLE_ALPHA_TO_COVERAGE
#define GL_SAMPLE_ALPHA_TO_COVERAGE 0x809E
#endif
#ifndef GL_FRAMEBUFFER_EXT
#define GL_FRAMEBUFFER_EXT 0x8D40
#endif
#ifndef GL_DRAW_FRAMEBUFFER_EXT
#define GL_DRAW_FRAMEBUFFER_EXT 0x8CA9
#endif

#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static struct { const void *replacement; const void *replacee; } \
    _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(unsigned long)&_replacement, \
        (const void *)(unsigned long)&_replacee \
    };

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

typedef void  (*fn_glEnable)(GLenum cap);
typedef void  (*fn_glDisable)(GLenum cap);
typedef void  (*fn_glAlphaFunc)(GLenum func, GLclampf ref);
typedef void  (*fn_glDepthMask)(GLboolean flag);
typedef void  (*fn_glBindFramebuffer)(GLenum target, GLuint framebuffer);
typedef void  (*fn_glTexParameteri)(GLenum target, GLenum pname, GLint param);
typedef void  (*fn_glSamplerParameteri)(GLuint sampler, GLenum pname, GLint param);
typedef void  (*fn_glSamplerParameterf)(GLuint sampler, GLenum pname, GLfloat param);
typedef void  (*fn_glTexEnvf)(GLenum target, GLenum pname, GLfloat param);

typedef void *(*fn_GameApp_GetRenderCamera)(void *app);
typedef void *(*fn_GameApp_GetCurrentCamera)(void *app);
typedef void *(*fn_GameApp_GetSceneManager)(void *app);
typedef void  (*fn_GameApp_SetAnisotropyLevel)(void *app, float level);
typedef void *(*fn_ESceneManager_GetCurrentScene)(void *mgr);
typedef void *(*fn_GetGlobalState)(void *vm);
typedef float (*fn_ECamera_GetViewportFarZ)(void *cam);
typedef void  (*fn_ECamera_SetViewportFarZ)(void *cam, float farz);
typedef float (*fn_ECamera_GetFieldOfView)(void *cam);
typedef void  (*fn_ECamera_SetFieldOfView)(void *cam, float fov, float secs, float a, float b);
typedef void  (*fn_GameApp_RenderFrame)(void *self);
typedef uint8_t (*fn_EMesh_GetLODForCamera)(void *self, void *cam);
typedef void  (*fn_EMeshEntity_SetDetailCullingAlpha)(void *self, float alpha);
typedef void  (*fn_EFreezeManager_ProcessFrame)(void *self, float dt);
typedef uint32_t (*fn_CreateBitmapTexture)(
    void *self, uint32_t fmt, uint32_t w, uint32_t h, uint32_t levels, uint32_t flags, uint32_t extra
);

static int   g_initialized = 0;
static int   g_is_psychonauts = 0;

/* Configuration parsed from PSY_GFX_*, PSY_CAM_* and PSY_TWEAKS environment variables */
static int   g_lod_mode = LOD_DEFAULT;
static float g_draw_dist_scale = 1.0f;
static int   g_fog_mode = FOG_DEFAULT;
static int   g_af_level = 0;
static float g_mip_bias = 0.0f;
static int   g_fov_override = 0;
static int   g_blur_quality = 1;
static int   g_shadow_res = 1;
static int   g_alpha_to_cov = 0;
static int   g_trilinear = 0;
static int   g_no_bloom = 0;
static int   g_no_motion_blur = 0;
static int   g_no_distortion = 0;
static int   g_cam_no_auto_level = 0;

/* Resolved OpenGL functions captured via dlsym() */
static fn_glEnable            real_glEnable = NULL;
static fn_glDisable           real_glDisable = NULL;
static fn_glAlphaFunc         real_glAlphaFunc = NULL;
static fn_glDepthMask         real_glDepthMask = NULL;
static fn_glBindFramebuffer   real_glBindFramebuffer = NULL;
static fn_glTexParameteri     real_glTexParameteri = NULL;
static fn_glSamplerParameteri real_glSamplerParameteri = NULL;
static fn_glSamplerParameterf real_glSamplerParameterf = NULL;
static fn_glTexEnvf           real_glTexEnvf = NULL;

/* Tracked GL state for transparency-safe Alpha-to-Coverage */
static int    g_gl_alpha_test_on = 0;
static int    g_gl_blend_on = 0;
static int    g_gl_depth_mask_on = 1;
static GLenum g_gl_alpha_func = GL_GREATER;
static float  g_gl_alpha_ref = 0.0f;
static GLuint g_gl_draw_fbo = 0;
static int    g_gl_a2c_active = 0;
static int    g_gl_dlsym_wrapped = 0;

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
static fn_GameApp_GetSceneManager        sym_GetSceneManager = NULL;
static fn_GameApp_SetAnisotropyLevel     sym_SetAnisotropyLevel = NULL;
static fn_ESceneManager_GetCurrentScene  sym_GetCurrentScene = NULL;
static fn_ECamera_GetViewportFarZ        sym_GetViewportFarZ = NULL;
static fn_ECamera_SetViewportFarZ        sym_SetViewportFarZ = NULL;
static fn_ECamera_GetFieldOfView         sym_GetFieldOfView = NULL;
static fn_ECamera_SetFieldOfView         sym_SetFieldOfView = NULL;

/* Installed x86_64 hook originals */
static fn_GameApp_RenderFrame               orig_RenderFrame = NULL;
static fn_CreateBitmapTexture               orig_CreateBitmapTexture = NULL;
static fn_EMesh_GetLODForCamera             orig_GetLODForCamera = NULL;
static fn_EMeshEntity_SetDetailCullingAlpha orig_SetDetailCullingAlpha = NULL;
static fn_EFreezeManager_ProcessFrame       orig_FreezeProcessFrame = NULL;
static fn_ECamera_SetViewportFarZ           orig_SetViewportFarZ = NULL;
static fn_ECamera_SetFieldOfView            orig_SetFieldOfView = NULL;

/* Diagnostic counters and per-scene tracking */
static int   g_postfx_patched = 0;
static int   g_cam_no_auto_level_patched = 0;
static int   g_logged_first_frame = 0;
static int   g_flush_count = 0;
static int   g_blur_tex_upscaled = 0;
static int   g_shadow_tex_upscaled = 0;
static int   g_in_our_farz_call = 0;
static int   g_in_our_fov_call = 0;

static void *g_last_cam = NULL;
static float g_last_applied_farz = 0.0f;
static void *g_last_fog_scene = NULL;
static float g_last_fog_near = 0.0f;
static float g_last_fog_far = 0.0f;
static void *g_last_cull_scene = NULL;
static float g_last_cull_max = 0.0f;
static float g_last_cull_min = 0.0f;
static int   g_scene_shift = -1;
static void *g_last_freeze_mgr = NULL;
static int   g_freeze_sq_offset = -1;
static float g_last_thaw_sq = 0.0f;
static float g_last_freeze_sq = 0.0f;

static inline int is_valid_ptr(const void *p) {
    uintptr_t a = (uintptr_t)p;
    return (a >= 0x100000ULL && a < 0x0000800000000000ULL);
}

static void write_diag_log(const char *msg, int truncate) {
    const char *home = getenv("HOME");
    if (!home || !*home) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/Library/Application Support/Psychonauts/psygraphics.log", home);
    FILE *fp = fopen(path, truncate ? "w" : "a");
    if (!fp) return;
    fputs(msg, fp);
    fclose(fp);
}

#if defined(__x86_64__)
static uint8_t *g_tramp_page = NULL;
static size_t   g_tramp_used = 0;

static int write_code_bytes(void *target, const void *bytes, size_t len) {
    long page_sz = sysconf(_SC_PAGESIZE);
    if (page_sz <= 0) page_sz = 4096;
    uintptr_t page_start = (uintptr_t)target & ~(uintptr_t)(page_sz - 1);
    size_t protect_len = (size_t)(((uintptr_t)target + len) - page_start);
    protect_len = (protect_len + (size_t)page_sz - 1) & ~((size_t)page_sz - 1);

    kern_return_t kr = vm_protect(
        mach_task_self(), (vm_address_t)page_start, (vm_size_t)protect_len,
        FALSE, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY
    );
    if (kr != KERN_SUCCESS) {
        kr = vm_protect(
            mach_task_self(), (vm_address_t)page_start, (vm_size_t)protect_len,
            FALSE, VM_PROT_READ | VM_PROT_WRITE
        );
        if (kr != KERN_SUCCESS) return 0;
    }

    memcpy(target, bytes, len);
    sys_icache_invalidate(target, len);

    vm_protect(
        mach_task_self(), (vm_address_t)page_start, (vm_size_t)protect_len,
        FALSE, VM_PROT_READ | VM_PROT_EXECUTE
    );
    return 1;
}

static uint8_t *ensure_near_tramp_page(void *target) {
    if (g_tramp_page) {
        int64_t diff = (int64_t)(uintptr_t)g_tramp_page - (int64_t)(uintptr_t)target;
        if (diff > -0x70000000LL && diff < 0x70000000LL && g_tramp_used + 64 <= 4096) {
            return g_tramp_page;
        }
    }
    uintptr_t base = ((uintptr_t)target) & ~(uintptr_t)0xFFFFFULL;
    for (int64_t delta = 0x1000000LL; delta <= 0x60000000LL; delta += 0x200000LL) {
        for (int dir = 0; dir < 2; dir++) {
            vm_address_t candidate = (dir == 0)
                ? (vm_address_t)(base + (uintptr_t)delta)
                : (base > (uintptr_t)delta ? (vm_address_t)(base - (uintptr_t)delta) : 0);
            if (candidate < 0x10000000ULL) continue;
            if (vm_allocate(mach_task_self(), &candidate, 4096, VM_FLAGS_FIXED) == KERN_SUCCESS) {
                g_tramp_page = (uint8_t *)(uintptr_t)candidate;
                g_tramp_used = 0;
                return g_tramp_page;
            }
        }
    }
    return NULL;
}

/* Decode non-RIP-relative x86_64 prologue instructions until >= 5 bytes are covered */
static size_t decode_x64_prologue_len(const uint8_t *p) {
    size_t off = 0;
    while (off < 5) {
        uint8_t b0 = p[off];
        /* push r64 (50..57) */
        if (b0 >= 0x50 && b0 <= 0x57) {
            off += 1;
            continue;
        }
        /* push r8..r15 (41 50..57) */
        if (b0 == 0x41 && p[off + 1] >= 0x50 && p[off + 1] <= 0x57) {
            off += 2;
            continue;
        }
        /* mov r32, r32 / xor r32, r32 (89 / 31 with mod=11) */
        if ((b0 == 0x89 || b0 == 0x31) && (p[off + 1] & 0xC0) == 0xC0) {
            off += 2;
            continue;
        }
        /* REX + mov/xor reg, reg or reg, [reg+disp] (non-SIB, non-RIP) */
        if ((b0 >= 0x40 && b0 <= 0x4F)) {
            uint8_t op = p[off + 1];
            uint8_t modrm = p[off + 2];
            uint8_t mod = (modrm >> 6) & 3;
            uint8_t rm = modrm & 7;
            if (op == 0x89 || op == 0x8B || op == 0x31 || op == 0x85) {
                if (mod == 3) {
                    off += 3;
                    continue;
                }
                if (mod == 1 && rm != 4) {
                    off += 4;
                    continue;
                }
                if (mod == 2 && rm != 4) {
                    off += 7;
                    continue;
                }
                if (mod == 0 && rm != 4 && rm != 5) {
                    off += 3;
                    continue;
                }
            }
            /* sub rsp, imm8 (48 83 EC xx) */
            if (b0 == 0x48 && op == 0x83 && modrm == 0xEC) {
                off += 4;
                continue;
            }
            /* sub rsp, imm32 (48 81 EC xx xx xx xx) */
            if (b0 == 0x48 && op == 0x81 && modrm == 0xEC) {
                off += 7;
                continue;
            }
            /* movss/movsd with REX (rare) or lea reg, [reg+disp8/32] */
            if (op == 0x8D && rm != 4 && mod == 1) {
                off += 4;
                continue;
            }
            if (op == 0x8D && rm != 4 && mod == 2) {
                off += 7;
                continue;
            }
        }
        /* movaps xmm, xmm (0F 28 mod=11) */
        if (b0 == 0x0F && p[off + 1] == 0x28 && (p[off + 2] & 0xC0) == 0xC0) {
            off += 3;
            continue;
        }
        /* movss / movsd (F3/F2 0F 10/11) non-SIB, non-RIP */
        if ((b0 == 0xF3 || b0 == 0xF2) && p[off + 1] == 0x0F &&
            (p[off + 2] == 0x10 || p[off + 2] == 0x11)) {
            uint8_t modrm = p[off + 3];
            uint8_t mod = (modrm >> 6) & 3;
            uint8_t rm = modrm & 7;
            if (mod == 3) { off += 4; continue; }
            if (mod == 1 && rm != 4) { off += 5; continue; }
            if (mod == 2 && rm != 4) { off += 8; continue; }
            if (mod == 0 && rm != 4 && rm != 5) { off += 4; continue; }
        }
        return 0;
    }
    return (off <= 16) ? off : 0;
}

static void *install_x64_hook(void *target, void *detour, const char *name) {
    if (!target || !detour) return NULL;
    size_t stolen = decode_x64_prologue_len((const uint8_t *)target);
    if (stolen < 5) {
        const uint8_t *b = (const uint8_t *)target;
        char buf[192];
        snprintf(
            buf, sizeof(buf),
            "[psygraphics-macos] skip hook %s (unrecognized prologue: %02x %02x %02x %02x %02x %02x %02x %02x)\n",
            name ? name : "?", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]
        );
        write_diag_log(buf, 0);
        return NULL;
    }

    uint8_t *page = ensure_near_tramp_page(target);
    if (!page) return NULL;

    uint8_t *relay = page + g_tramp_used;
    uint8_t *tramp = relay + 16;
    size_t block_sz = ((16 + stolen + 14) + 15) & ~(size_t)15;
    if (g_tramp_used + block_sz > 4096) return NULL;

    int64_t rel64 = (int64_t)(uintptr_t)relay - (int64_t)((uintptr_t)target + 5);
    if (rel64 < INT32_MIN || rel64 > INT32_MAX) return NULL;

    if (vm_protect(mach_task_self(), (vm_address_t)(uintptr_t)page, 4096, FALSE,
                   VM_PROT_READ | VM_PROT_WRITE) != KERN_SUCCESS) {
        return NULL;
    }

    /* Relay: jmp qword ptr [rip + 0]; .quad detour */
    relay[0] = 0xFF; relay[1] = 0x25;
    relay[2] = 0x00; relay[3] = 0x00; relay[4] = 0x00; relay[5] = 0x00;
    uint64_t detour_addr = (uint64_t)(uintptr_t)detour;
    memcpy(relay + 6, &detour_addr, 8);

    /* Trampoline: stolen bytes + jmp qword ptr [rip + 0]; .quad (target + stolen) */
    memcpy(tramp, target, stolen);
    tramp[stolen + 0] = 0xFF; tramp[stolen + 1] = 0x25;
    tramp[stolen + 2] = 0x00; tramp[stolen + 3] = 0x00;
    tramp[stolen + 4] = 0x00; tramp[stolen + 5] = 0x00;
    uint64_t ret_addr = (uint64_t)((uintptr_t)target + stolen);
    memcpy(tramp + stolen + 6, &ret_addr, 8);

    sys_icache_invalidate(relay, block_sz);
    kern_return_t rx_kr = vm_protect(
        mach_task_self(), (vm_address_t)(uintptr_t)page, 4096, FALSE,
        VM_PROT_READ | VM_PROT_EXECUTE
    );
    if (rx_kr != KERN_SUCCESS) {
        char buf[160];
        snprintf(buf, sizeof(buf), "[psygraphics-macos] skip hook %s (trampoline RX blocked kr=%d)\n", name ? name : "?", (int)rx_kr);
        write_diag_log(buf, 0);
        return NULL;
    }

    uint8_t patch[16];
    patch[0] = 0xE9;
    int32_t rel32 = (int32_t)rel64;
    memcpy(patch + 1, &rel32, 4);
    for (size_t i = 5; i < stolen; i++) patch[i] = 0x90;

    if (!write_code_bytes(target, patch, stolen)) {
        char buf[160];
        snprintf(buf, sizeof(buf), "[psygraphics-macos] skip hook %s (code write blocked)\n", name ? name : "?");
        write_diag_log(buf, 0);
        return NULL;
    }

    g_tramp_used += block_sz;
    return (void *)tramp;
}

static int patch_x64_ret(void *target) {
    if (!target) return 0;
    const uint8_t *p = (const uint8_t *)target;
    if (p[0] != 0x55 || p[1] != 0x48 || p[2] != 0x89 || p[3] != 0xE5) return 0;
    uint8_t ret_op = 0xC3;
    return write_code_bytes(target, &ret_op, 1);
}
#else
static void *install_x64_hook(void *target, void *detour, const char *name) {
    (void)target; (void)detour; (void)name;
    return NULL;
}
static int patch_x64_ret(void *target) {
    (void)target;
    return 0;
}
#endif

static float effective_dist_factor(void) {
    float f = g_draw_dist_scale;
    if (g_lod_mode == LOD_MAX && f < 4.0f) f = 4.0f;
    else if (g_lod_mode == LOD_ULTRA && f < 3.0f) f = 3.0f;
    else if (g_lod_mode == LOD_EXTENDED && f < 2.0f) f = 2.0f;
    return f;
}

static int detect_scene_shift(const void *scene) {
    if (g_scene_shift >= 0) return g_scene_shift;
    /* EScene has nearClip (~10.0) at +0x08, farClip (~50000.0) at +0x0c, cullMax (<=1.0) at +0x50 */
    for (int cand = 0; cand <= 4; cand += 4) {
        float near_c = *(const float *)((const char *)scene + 0x08 + cand);
        float far_c  = *(const float *)((const char *)scene + 0x0c + cand);
        float cmax   = *(const float *)((const char *)scene + 0x50 + cand);
        float cmin   = *(const float *)((const char *)scene + 0x54 + cand);
        if (near_c >= 0.5f && near_c <= 500.0f &&
            far_c >= 500.0f && far_c <= 1000000.0f &&
            cmax >= 0.0005f && cmax <= 1.0f &&
            cmin >= 0.0f && cmin <= cmax) {
            g_scene_shift = cand;
            return cand;
        }
    }
    return -1;
}

static void apply_frame_enhancements(void *self_app) {
    if (!g_is_psychonauts || !is_valid_ptr(sym_gGameApp)) return;
    void *global_app = *sym_gGameApp;
    void *app = is_valid_ptr(self_app) ? self_app : global_app;
    if (!is_valid_ptr(app)) return;
    if (is_valid_ptr(self_app) && global_app != NULL && global_app != self_app) return;

    /* 1. Anisotropic Filtering */
    if (g_af_level > 0 && sym_SetAnisotropyLevel) {
        sym_SetAnisotropyLevel(app, (float)g_af_level / 4.0f);
    }

    /* 2. Texture Sharpness (OpenGL Mipmap LOD Bias) */
    if (fabsf(g_mip_bias) > 0.01f) {
        if (!real_glTexEnvf) {
            real_glTexEnvf = (fn_glTexEnvf)dlsym(RTLD_DEFAULT, "glTexEnvf");
        }
        if (real_glTexEnvf) {
            real_glTexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, g_mip_bias);
        }
    }

    /* 3. Camera Far Clip Plane (Draw Distance) and FOV */
    void *cam = sym_GetCurrentCamera ? sym_GetCurrentCamera(app) : NULL;
    if (!is_valid_ptr(cam) && sym_GetRenderCamera) cam = sym_GetRenderCamera(app);
    if (is_valid_ptr(cam)) {
        if (g_draw_dist_scale > 1.01f && sym_GetViewportFarZ && sym_SetViewportFarZ) {
            float cur_farz = sym_GetViewportFarZ(cam);
            if (cur_farz > 10.0f && cur_farz < 900000.0f) {
                if (cam != g_last_cam || fabsf(cur_farz - g_last_applied_farz) > 1.0f) {
                    float target = cur_farz * g_draw_dist_scale;
                    if (target > 1000000.0f) target = 1000000.0f;
                    g_in_our_farz_call = 1;
                    sym_SetViewportFarZ(cam, target);
                    g_in_our_farz_call = 0;
                    g_last_cam = cam;
                    g_last_applied_farz = target;
                }
            }
        }
        if (g_fov_override >= 75 && g_fov_override <= 120 && sym_GetFieldOfView && sym_SetFieldOfView) {
            float cur_fov = sym_GetFieldOfView(cam);
            if (fabsf(cur_fov - 104.0f) < 1.5f) {
                g_in_our_fov_call = 1;
                sym_SetFieldOfView(cam, (float)g_fov_override, 0.0f, 0.0f, 0.0f);
                g_in_our_fov_call = 0;
            }
        }
    }

    /* 4. EScene Detail Culling (grass/small object fade) and Distance Fog */
    void *scene = NULL;
    if (sym_GetSceneManager && sym_GetCurrentScene) {
        void *mgr = sym_GetSceneManager(app);
        if (is_valid_ptr(mgr)) scene = sym_GetCurrentScene(mgr);
    }
    if (is_valid_ptr(scene)) {
        int shift = detect_scene_shift(scene);
        if (shift >= 0) {
            float dist_factor = effective_dist_factor();
            if (dist_factor > 1.01f || g_lod_mode != LOD_DEFAULT) {
                float *cull_max = (float *)((char *)scene + 0x50 + shift);
                float *cull_min = (float *)((char *)scene + 0x54 + shift);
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
                        g_last_cull_max = new_max;
                        g_last_cull_min = new_min;
                    }
                }
            }

            if (g_fog_mode != FOG_DEFAULT) {
                uint8_t *fog_enable = (uint8_t *)((char *)scene + 0x1c + shift);
                float   *fog_near   = (float *)((char *)scene + 0x2c + shift);
                float   *fog_far    = (float *)((char *)scene + 0x30 + shift);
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
            "[psygraphics-macos] first frame active: cam=%p scene=%p shift=%d glWrap=%d blurTex=%d shadowTex=%d farZ=%.1f cull=(%.4f,%.4f) fog=(%.1f,%.1f) freezeSq=(%.1f,%.1f)\n",
            cam, scene, g_scene_shift, g_gl_dlsym_wrapped,
            g_blur_tex_upscaled, g_shadow_tex_upscaled,
            g_last_applied_farz, g_last_cull_max, g_last_cull_min,
            g_last_fog_near, g_last_fog_far,
            g_last_thaw_sq, g_last_freeze_sq
        );
        write_diag_log(buf, 0);
    }
}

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
    if (!pthread_main_np()) return;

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
        write_diag_log("[psygraphics-macos] tweaks turned off: the script did not run\n", 0);
    }
}

static void hook_RenderFrame(void *self) {
    apply_frame_enhancements(self);
    run_tweaks();
    if (orig_RenderFrame) {
        orig_RenderFrame(self);
    }
}

static uint32_t hook_CreateBitmapTexture(
    void *self, uint32_t fmt, uint32_t w, uint32_t h, uint32_t levels, uint32_t flags, uint32_t extra
) {
    if (!orig_CreateBitmapTexture) return 0;
    if (levels <= 1 && (flags & 0x8u) != 0) {
        if (g_shadow_res > 1 && flags == 0x8u &&
            ((w == 128 && h == 128) || (w == 64 && h == 64))) {
            uint32_t nw = w * (uint32_t)g_shadow_res;
            uint32_t nh = h * (uint32_t)g_shadow_res;
            if (nw > 2048) nw = 2048;
            if (nh > 2048) nh = 2048;
            g_shadow_tex_upscaled++;
            w = nw;
            h = nh;
        } else if (g_blur_quality > 1 && flags == 0xCu &&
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
            g_blur_tex_upscaled++;
            w = nw;
            h = nh;
        }
    }
    return orig_CreateBitmapTexture(self, fmt, w, h, levels, flags, extra);
}

static uint8_t hook_GetLODForCamera(void *self, void *cam) {
    uint8_t lod = orig_GetLODForCamera ? orig_GetLODForCamera(self, cam) : 1;
    if (g_lod_mode == LOD_MAX && lod > 1) {
        return 1;
    }
    if (g_lod_mode == LOD_ULTRA && lod > 1) {
        return (uint8_t)(lod - 1);
    }
    return lod;
}

static void hook_SetDetailCullingAlpha(void *self, float alpha) {
    if (g_lod_mode == LOD_MAX) {
        alpha = 1.0f;
    } else if (g_lod_mode == LOD_ULTRA && alpha > 0.001f) {
        alpha = fminf(1.0f, alpha * 3.0f);
    } else if (g_lod_mode == LOD_EXTENDED && alpha > 0.001f) {
        alpha = fminf(1.0f, alpha * 2.0f);
    }
    if (orig_SetDetailCullingAlpha) {
        orig_SetDetailCullingAlpha(self, alpha);
    }
}

static void hook_FreezeProcessFrame(void *self, float dt) {
    float dist_factor = effective_dist_factor();
    if (is_valid_ptr(self) && dist_factor > 1.01f) {
        if (g_freeze_sq_offset < 0) {
            /* Locate (float thawSq, float freezeSq, uint32_t cur, uint32_t maxFreeze=100, uint32_t maxThaw=10) */
            for (int off = 0x30; off <= 0x160; off += 4) {
                uint32_t max_f = *(const uint32_t *)((const char *)self + off + 0x0c);
                uint32_t max_t = *(const uint32_t *)((const char *)self + off + 0x10);
                if (max_f == 100u && max_t == 10u) {
                    float tsq = *(const float *)((const char *)self + off);
                    float fsq = *(const float *)((const char *)self + off + 4);
                    if (tsq >= 100.0f && fsq >= tsq && fsq < 1.0e11f) {
                        g_freeze_sq_offset = off;
                        break;
                    }
                }
            }
        }
        if (g_freeze_sq_offset >= 0) {
            float *thaw_sq   = (float *)((char *)self + g_freeze_sq_offset);
            float *freeze_sq = (float *)((char *)self + g_freeze_sq_offset + 4);
            float cur_thaw   = *thaw_sq;
            float cur_freeze = *freeze_sq;
            if (cur_thaw > 1.0f && cur_freeze > 1.0f && cur_freeze < 1.0e11f) {
                if (self != g_last_freeze_mgr ||
                    fabsf(cur_thaw - g_last_thaw_sq) > 10.0f ||
                    fabsf(cur_freeze - g_last_freeze_sq) > 10.0f) {
                    float mult_sq = dist_factor * dist_factor;
                    float new_thaw   = cur_thaw * mult_sq;
                    float new_freeze = cur_freeze * mult_sq;
                    if (new_thaw > 1.0e11f) new_thaw = 1.0e11f;
                    if (new_freeze > 1.0e11f) new_freeze = 1.0e11f;
                    *thaw_sq   = new_thaw;
                    *freeze_sq = new_freeze;
                    g_last_freeze_mgr = self;
                    g_last_thaw_sq = new_thaw;
                    g_last_freeze_sq = new_freeze;
                }
            }
        }
    }
    if (orig_FreezeProcessFrame) {
        orig_FreezeProcessFrame(self, dt);
    }
}

static void hook_SetViewportFarZ(void *cam, float farz) {
    if (!g_in_our_farz_call && g_draw_dist_scale > 1.01f && farz > 10.0f && farz < 900000.0f) {
        farz *= g_draw_dist_scale;
        if (farz > 1000000.0f) farz = 1000000.0f;
        g_last_cam = cam;
        g_last_applied_farz = farz;
    }
    if (orig_SetViewportFarZ) {
        orig_SetViewportFarZ(cam, farz);
    }
}

static void hook_SetFieldOfView(void *cam, float fov, float secs, float a, float b) {
    if (!g_in_our_fov_call && g_fov_override >= 75 && g_fov_override <= 120 && fabsf(fov - 104.0f) < 1.5f) {
        fov = (float)g_fov_override;
    }
    if (orig_SetFieldOfView) {
        orig_SetFieldOfView(cam, fov, secs, a, b);
    }
}

/* Transparency-safe Alpha-to-Coverage state tracker */
static void sync_alpha_to_coverage(void) {
    if (!g_is_psychonauts || !g_alpha_to_cov || !real_glEnable || !real_glDisable) return;
    int want = (g_gl_alpha_test_on &&
                !g_gl_blend_on &&
                g_gl_depth_mask_on &&
                g_gl_draw_fbo == 0u &&
                (g_gl_alpha_func == GL_GREATER || g_gl_alpha_func == GL_GEQUAL) &&
                g_gl_alpha_ref >= 0.25f) ? 1 : 0;
    if (want != g_gl_a2c_active) {
        g_gl_a2c_active = want;
        if (want) real_glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        else      real_glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
}

static void wrap_glEnable(GLenum cap) {
    if (!real_glEnable) return;
    real_glEnable(cap);
    if (g_is_psychonauts && g_alpha_to_cov) {
        if (cap == GL_ALPHA_TEST) { g_gl_alpha_test_on = 1; sync_alpha_to_coverage(); }
        else if (cap == GL_BLEND) { g_gl_blend_on = 1; sync_alpha_to_coverage(); }
    }
}

static void wrap_glDisable(GLenum cap) {
    if (!real_glDisable) return;
    real_glDisable(cap);
    if (g_is_psychonauts && g_alpha_to_cov) {
        if (cap == GL_ALPHA_TEST) { g_gl_alpha_test_on = 0; sync_alpha_to_coverage(); }
        else if (cap == GL_BLEND) { g_gl_blend_on = 0; sync_alpha_to_coverage(); }
    }
}

static void wrap_glAlphaFunc(GLenum func, GLclampf ref) {
    if (!real_glAlphaFunc) return;
    real_glAlphaFunc(func, ref);
    if (g_is_psychonauts && g_alpha_to_cov) {
        g_gl_alpha_func = func;
        g_gl_alpha_ref = ref;
        sync_alpha_to_coverage();
    }
}

static void wrap_glDepthMask(GLboolean flag) {
    if (!real_glDepthMask) return;
    real_glDepthMask(flag);
    if (g_is_psychonauts && g_alpha_to_cov) {
        g_gl_depth_mask_on = (flag != 0) ? 1 : 0;
        sync_alpha_to_coverage();
    }
}

static void wrap_glBindFramebuffer(GLenum target, GLuint framebuffer) {
    if (!real_glBindFramebuffer) return;
    real_glBindFramebuffer(target, framebuffer);
    if (g_is_psychonauts && g_alpha_to_cov &&
        (target == GL_FRAMEBUFFER_EXT || target == GL_DRAW_FRAMEBUFFER_EXT)) {
        g_gl_draw_fbo = framebuffer;
        sync_alpha_to_coverage();
    }
}

static void wrap_glTexParameteri(GLenum target, GLenum pname, GLint param) {
    if (!real_glTexParameteri) return;
    if (g_is_psychonauts && g_trilinear &&
        pname == GL_TEXTURE_MIN_FILTER && param == GL_LINEAR_MIPMAP_NEAREST) {
        param = GL_LINEAR_MIPMAP_LINEAR;
    }
    real_glTexParameteri(target, pname, param);
    if (g_is_psychonauts && g_af_level > 0 && target == GL_TEXTURE_2D && pname == GL_TEXTURE_MIN_FILTER) {
        static void (*p_glTexParameterf)(GLenum, GLenum, GLfloat) = NULL;
        if (!p_glTexParameterf) p_glTexParameterf = (void (*)(GLenum, GLenum, GLfloat))dlsym(RTLD_DEFAULT, "glTexParameterf");
        if (p_glTexParameterf) {
            p_glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, (GLfloat)g_af_level);
        }
    }
}

static void wrap_glSamplerParameteri(GLuint sampler, GLenum pname, GLint param) {
    if (!real_glSamplerParameteri) return;
    if (g_is_psychonauts && g_trilinear &&
        pname == GL_TEXTURE_MIN_FILTER && param == GL_LINEAR_MIPMAP_NEAREST) {
        param = GL_LINEAR_MIPMAP_LINEAR;
    }
    real_glSamplerParameteri(sampler, pname, param);
    if (g_is_psychonauts && g_af_level > 0 && pname == GL_TEXTURE_MIN_FILTER) {
        if (!real_glSamplerParameterf) {
            real_glSamplerParameterf = (fn_glSamplerParameterf)dlsym(RTLD_DEFAULT, "glSamplerParameterf");
        }
        if (real_glSamplerParameterf) {
            real_glSamplerParameterf(sampler, GL_TEXTURE_MAX_ANISOTROPY_EXT, (GLfloat)g_af_level);
        }
    }
}

static void *psy_dlsym(void *handle, const char *symbol) {
    void *fn = dlsym(handle, symbol);
    if (!g_is_psychonauts || !fn || !symbol || symbol[0] != 'g' || symbol[1] != 'l') {
        return fn;
    }
    if (strcmp(symbol, "glTexEnvf") == 0) {
        real_glTexEnvf = (fn_glTexEnvf)fn;
        return fn;
    }
    if (strcmp(symbol, "glSamplerParameterf") == 0) {
        real_glSamplerParameterf = (fn_glSamplerParameterf)fn;
        return fn;
    }
    if ((g_trilinear || g_af_level > 0) && strcmp(symbol, "glTexParameteri") == 0) {
        real_glTexParameteri = (fn_glTexParameteri)fn;
        g_gl_dlsym_wrapped++;
        return (void *)wrap_glTexParameteri;
    }
    if ((g_trilinear || g_af_level > 0) && strcmp(symbol, "glSamplerParameteri") == 0) {
        real_glSamplerParameteri = (fn_glSamplerParameteri)fn;
        g_gl_dlsym_wrapped++;
        return (void *)wrap_glSamplerParameteri;
    }
    if (g_alpha_to_cov) {
        if (strcmp(symbol, "glEnable") == 0) {
            real_glEnable = (fn_glEnable)fn;
            g_gl_dlsym_wrapped++;
            return (void *)wrap_glEnable;
        }
        if (strcmp(symbol, "glDisable") == 0) {
            real_glDisable = (fn_glDisable)fn;
            g_gl_dlsym_wrapped++;
            return (void *)wrap_glDisable;
        }
        if (strcmp(symbol, "glAlphaFunc") == 0) {
            real_glAlphaFunc = (fn_glAlphaFunc)fn;
            g_gl_dlsym_wrapped++;
            return (void *)wrap_glAlphaFunc;
        }
        if (strcmp(symbol, "glDepthMask") == 0) {
            real_glDepthMask = (fn_glDepthMask)fn;
            g_gl_dlsym_wrapped++;
            return (void *)wrap_glDepthMask;
        }
        if (strcmp(symbol, "glBindFramebufferEXT") == 0 || strcmp(symbol, "glBindFramebuffer") == 0) {
            real_glBindFramebuffer = (fn_glBindFramebuffer)fn;
            g_gl_dlsym_wrapped++;
            return (void *)wrap_glBindFramebuffer;
        }
    }
    return fn;
}

__attribute__((constructor))
static void psygraphics_init(void) {
    if (g_initialized) return;
    g_initialized = 1;

    const char *v;
    v = getenv("PSY_GFX_LOD");
    if (v) {
        if (strcmp(v, "max") == 0) g_lod_mode = LOD_MAX;
        else if (strcmp(v, "ultra") == 0) g_lod_mode = LOD_ULTRA;
        else if (strcmp(v, "extended") == 0) g_lod_mode = LOD_EXTENDED;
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
    }

    v = getenv("PSY_GFX_AF");
    if (v && *v) {
        int n = atoi(v);
        if (n == 2 || n == 4 || n == 8 || n == 16) g_af_level = n;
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

    psytweaks_configure(getenv("PSY_TWEAKS"));
    g_psy_saves_blocked = psysaves_blocked();

    sym_gGameApp = (void **)dlsym(RTLD_DEFAULT, "gGameApp");
    if (!sym_gGameApp && psytweaks_enabled()) sym_gGameApp = (void **)psy_find_symbol("gGameApp");
    if (!sym_gGameApp) {
        g_is_psychonauts = 0;
        return;
    }
    g_is_psychonauts = 1;
    write_diag_log("", 1);

    sym_GetRenderCamera    = (fn_GameApp_GetRenderCamera)dlsym(RTLD_DEFAULT, "_ZN7GameApp15GetRenderCameraEv");
    sym_GetCurrentCamera   = (fn_GameApp_GetCurrentCamera)dlsym(RTLD_DEFAULT, "_ZN7GameApp16GetCurrentCameraEv");
    sym_GetSceneManager    = (fn_GameApp_GetSceneManager)dlsym(RTLD_DEFAULT, "_ZN7GameApp15GetSceneManagerEv");
    sym_SetAnisotropyLevel = (fn_GameApp_SetAnisotropyLevel)dlsym(RTLD_DEFAULT, "_ZN7GameApp18SetAnisotropyLevelEf");
    sym_GetCurrentScene    = (fn_ESceneManager_GetCurrentScene)dlsym(RTLD_DEFAULT, "_ZN13ESceneManager15GetCurrentSceneEv");
    sym_GetViewportFarZ    = (fn_ECamera_GetViewportFarZ)dlsym(RTLD_DEFAULT, "_ZN7ECamera15GetViewportFarZEv");
    sym_SetViewportFarZ    = (fn_ECamera_SetViewportFarZ)dlsym(RTLD_DEFAULT, "_ZN7ECamera15SetViewportFarZEf");
    sym_GetFieldOfView     = (fn_ECamera_GetFieldOfView)dlsym(RTLD_DEFAULT, "_ZN7ECamera14GetFieldOfViewEv");
    sym_SetFieldOfView     = (fn_ECamera_SetFieldOfView)dlsym(RTLD_DEFAULT, "_ZN7ECamera14SetFieldOfViewEffff");

    resolve_tweaks();

    /* Install engine hooks */
    void *p_rf = dlsym(RTLD_DEFAULT, "_ZN7GameApp11RenderFrameEv");
    if (p_rf) {
        orig_RenderFrame = (fn_GameApp_RenderFrame)install_x64_hook(p_rf, (void *)hook_RenderFrame, "RenderFrame");
    }

    if (g_blur_quality > 1 || g_shadow_res > 1) {
        void *p_cbt = dlsym(RTLD_DEFAULT, "_ZN9ERenderer19CreateBitmapTextureE13TEXTUREFORMATjjjjj");
        if (p_cbt) {
            orig_CreateBitmapTexture = (fn_CreateBitmapTexture)install_x64_hook(
                p_cbt, (void *)hook_CreateBitmapTexture, "CreateBitmapTexture"
            );
        }
    }

    if (g_lod_mode != LOD_DEFAULT) {
        void *p_lod = dlsym(RTLD_DEFAULT, "_ZN5EMesh15GetLODForCameraEP7ECamera");
        if (p_lod) {
            orig_GetLODForCamera = (fn_EMesh_GetLODForCamera)install_x64_hook(
                p_lod, (void *)hook_GetLODForCamera, "GetLODForCamera"
            );
        }
        void *p_cull = dlsym(RTLD_DEFAULT, "_ZN11EMeshEntity21SetDetailCullingAlphaEf");
        if (p_cull) {
            orig_SetDetailCullingAlpha = (fn_EMeshEntity_SetDetailCullingAlpha)install_x64_hook(
                p_cull, (void *)hook_SetDetailCullingAlpha, "SetDetailCullingAlpha"
            );
        }
    }

    if (effective_dist_factor() > 1.01f) {
        void *p_frz = dlsym(RTLD_DEFAULT, "_ZN14EFreezeManager12ProcessFrameEf");
        if (p_frz) {
            orig_FreezeProcessFrame = (fn_EFreezeManager_ProcessFrame)install_x64_hook(
                p_frz, (void *)hook_FreezeProcessFrame, "FreezeProcessFrame"
            );
        }
    }

    if (g_draw_dist_scale > 1.01f && sym_SetViewportFarZ) {
        orig_SetViewportFarZ = (fn_ECamera_SetViewportFarZ)install_x64_hook(
            (void *)sym_SetViewportFarZ, (void *)hook_SetViewportFarZ, "SetViewportFarZ"
        );
        if (orig_SetViewportFarZ) sym_SetViewportFarZ = orig_SetViewportFarZ;
    }

    if (g_fov_override >= 75 && g_fov_override <= 120 && sym_SetFieldOfView) {
        orig_SetFieldOfView = (fn_ECamera_SetFieldOfView)install_x64_hook(
            (void *)sym_SetFieldOfView, (void *)hook_SetFieldOfView, "SetFieldOfView"
        );
        if (orig_SetFieldOfView) sym_SetFieldOfView = orig_SetFieldOfView;
    }

    /* Post-processing & low-VRAM texture reduction patches */
    if (patch_x64_ret(dlsym(RTLD_DEFAULT, "_ZN19EGameTextureManager18AutoReduceTexturesEj"))) {
        g_postfx_patched++;
    }
    if (g_no_bloom && patch_x64_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp19renderGlareToScreenEPK5EVec2S2_"))) {
        g_postfx_patched++;
    }
    if (g_no_motion_blur && patch_x64_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp24renderMotionBlurToScreenEv"))) {
        g_postfx_patched++;
    }
    if (g_no_distortion) {
        if (patch_x64_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp25renderPsychedelicToScreenEv"))) g_postfx_patched++;
        if (patch_x64_ret(dlsym(RTLD_DEFAULT, "_ZN7GameApp23ApplyDistortionToScreenEjfRK5EVec3P5ERect"))) g_postfx_patched++;
    }

#if defined(__x86_64__)
    if (g_cam_no_auto_level) {
        void *fn = dlsym(RTLD_DEFAULT, "_ZN7ECamera17UpdateChaseCameraEPK5Inputf");
        if (fn) {
            /* Match andb $0xfb, 0x...(%reg) clearing bit 2 (m_bPreserveUserAltitude) */
            const uint8_t *code = (const uint8_t *)fn;
            for (size_t i = 0; i < 0x2500; i++) {
                if (code[i] == 0x80 && (code[i + 1] >= 0xA0 && code[i + 1] <= 0xA7) &&
                    code[i + 4] == 0x00 && code[i + 5] == 0x00 && code[i + 6] == 0xFB) {
                    uint16_t disp = (uint16_t)(code[i + 2] | ((uint16_t)code[i + 3] << 8));
                    if (disp >= 0x0900 && disp <= 0x0D00) {
                        uint8_t ff = 0xFF;
                        if (write_code_bytes((void *)(code + i + 6), &ff, 1)) {
                            g_cam_no_auto_level_patched = 1;
                        }
                        break;
                    }
                }
            }
        }
    }
#endif

    char buf[1024];
    snprintf(
        buf, sizeof(buf),
        "[psygraphics-macos] loaded pid=%d lod=%d draw_dist=%.2f fog=%d af=%d mip_bias=%.2f fov=%d blur=%dx shadow_res=%dx a2c=%d trilin=%d no_bloom=%d no_mblur=%d no_distort=%d cam_no_autolevel=%d(%d) hooks[rf=%d cbt=%d lod=%d cull=%d frz=%d farz=%d fov=%d pfx=%d] tweaks=%s lua=%d\n",
        (int)getpid(), g_lod_mode, g_draw_dist_scale, g_fog_mode, g_af_level, g_mip_bias,
        g_fov_override, g_blur_quality, g_shadow_res, g_alpha_to_cov, g_trilinear,
        g_no_bloom, g_no_motion_blur, g_no_distortion,
        g_cam_no_auto_level, g_cam_no_auto_level_patched,
        orig_RenderFrame != NULL ? 1 : 0,
        orig_CreateBitmapTexture != NULL ? 1 : 0,
        orig_GetLODForCamera != NULL ? 1 : 0,
        orig_SetDetailCullingAlpha != NULL ? 1 : 0,
        orig_FreezeProcessFrame != NULL ? 1 : 0,
        orig_SetViewportFarZ != NULL ? 1 : 0,
        orig_SetFieldOfView != NULL ? 1 : 0,
        g_postfx_patched,
        psytweaks_enabled() ? g_psy_tweaks : "off", (g_lua.dostring && sym_ScriptVM) ? 1 : 0
    );
    write_diag_log(buf, 0);
}

static CGLError psy_CGLFlushDrawable(CGLContextObj ctx) {
    if (g_is_psychonauts) {
        g_flush_count++;
        /* Fallback when inline RenderFrame hook is unavailable (e.g. Hardened Runtime RX restriction) */
        if (orig_RenderFrame == NULL && g_flush_count >= 5) {
            apply_frame_enhancements(NULL);
            run_tweaks();
        }
    }
    return CGLFlushDrawable(ctx);
}

DYLD_INTERPOSE(psy_dlsym, dlsym)
DYLD_INTERPOSE(psy_CGLFlushDrawable, CGLFlushDrawable)
DYLD_INTERPOSE(psysaves_fopen, fopen)
DYLD_INTERPOSE(psysaves_open, open)
DYLD_INTERPOSE(psysaves_creat, creat)
DYLD_INTERPOSE(psysaves_unlink, unlink)
DYLD_INTERPOSE(psysaves_remove, remove)
DYLD_INTERPOSE(psysaves_rename, rename)
