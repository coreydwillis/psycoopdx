/*
 * Keeps a leftover level from changing the player's saves on Linux and macOS. While one runs,
 * anything the game writes to a save goes to /dev/null, and saves can't be removed or renamed.
 * Everything else goes straight to the system.
 */
#ifndef PSYSAVES_H
#define PSYSAVES_H

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <unistd.h>

/* Read from the environment each time it's unknown, because the game can open files before
 * this library has set itself up. */
static int psysaves_blocked(void) {
    static int blocked = -1;
    if (blocked < 0) {
        const char *list = getenv("PSY_TWEAKS");
        blocked = list && (strncmp(list, "cut_level_", 10) == 0 || strstr(list, ",cut_level_")) ? 1 : 0;
    }
    return blocked;
}

/* The game's own paths start in its folder, such as "Profiles/Profile 1/...". */
static int psysaves_is_save(const char *path) {
    return path && psysaves_blocked() &&
           (strcasestr(path, "SavedGame") || strcasestr(path, "Profiles/") || strcasestr(path, "Profiles\\"));
}

static const char *psysaves_path(const char *path, int writing) {
    return writing && psysaves_is_save(path) ? "/dev/null" : path;
}

static int psysaves_mode_writes(const char *mode) {
    return mode && strpbrk(mode, "wa+") != NULL;
}

static int psysaves_flags_write(int flags) {
    return (flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC));
}

#ifdef __APPLE__

#define PSYSAVES_NAME(name) psysaves_##name
#define PSYSAVES_NEXT(type, name) type next = name

#else

/* These take the place of the C library's functions, which the game finds through this library. */
#define PSYSAVES_NAME(name) psysaves_##name
#define PSYSAVES_NEXT(type, name) \
    static type next; \
    if (!next) next = (type)dlsym(RTLD_NEXT, #name)

FILE *psysaves_fopen(const char *path, const char *mode) __asm__("fopen");
FILE *psysaves_fopen64(const char *path, const char *mode) __asm__("fopen64");
int psysaves_open(const char *path, int flags, ...) __asm__("open");
int psysaves_open64(const char *path, int flags, ...) __asm__("open64");
int psysaves_creat(const char *path, mode_t mode) __asm__("creat");
int psysaves_unlink(const char *path) __asm__("unlink");
int psysaves_remove(const char *path) __asm__("remove");
int psysaves_rename(const char *from, const char *to) __asm__("rename");

#endif

typedef FILE *(*psysaves_fopen_fn)(const char *, const char *);
typedef int (*psysaves_open_fn)(const char *, int, ...);
typedef int (*psysaves_creat_fn)(const char *, mode_t);
typedef int (*psysaves_path_fn)(const char *);
typedef int (*psysaves_rename_fn)(const char *, const char *);

#define PSYSAVES_FOPEN(name) \
    FILE *PSYSAVES_NAME(name)(const char *path, const char *mode) { \
        PSYSAVES_NEXT(psysaves_fopen_fn, name); \
        return next(psysaves_path(path, psysaves_mode_writes(mode)), mode); \
    }

#define PSYSAVES_OPEN(name) \
    int PSYSAVES_NAME(name)(const char *path, int flags, ...) { \
        PSYSAVES_NEXT(psysaves_open_fn, name); \
        int mode = 0; \
        if (flags & O_CREAT) { \
            va_list args; \
            va_start(args, flags); \
            mode = va_arg(args, int); \
            va_end(args); \
        } \
        /* O_EXCL would refuse /dev/null, which already exists. */ \
        if (psysaves_flags_write(flags) && psysaves_is_save(path)) \
            return next("/dev/null", flags & ~(O_CREAT | O_EXCL | O_TRUNC)); \
        return next(path, flags, mode); \
    }

#define PSYSAVES_PATH(name) \
    int PSYSAVES_NAME(name)(const char *path) { \
        PSYSAVES_NEXT(psysaves_path_fn, name); \
        if (psysaves_is_save(path)) { \
            errno = EACCES; \
            return -1; \
        } \
        return next(path); \
    }

PSYSAVES_FOPEN(fopen)
PSYSAVES_OPEN(open)
PSYSAVES_PATH(unlink)
PSYSAVES_PATH(remove)
#ifndef __APPLE__
PSYSAVES_FOPEN(fopen64)
PSYSAVES_OPEN(open64)
#endif

int PSYSAVES_NAME(creat)(const char *path, mode_t mode) {
    PSYSAVES_NEXT(psysaves_creat_fn, creat);
    return next(psysaves_path(path, 1), mode);
}

int PSYSAVES_NAME(rename)(const char *from, const char *to) {
    PSYSAVES_NEXT(psysaves_rename_fn, rename);
    if (psysaves_is_save(from) || psysaves_is_save(to)) {
        errno = EACCES;
        return -1;
    }
    return next(from, to);
}

#endif
