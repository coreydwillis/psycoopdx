/* Stands in for Psychonauts, so the installed app can be tested without the game.
   Writes its arguments, settings and loaded libraries to fake-game.txt in the working folder,
   and whether it could write a save. */
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <direct.h>
#define make_folder(name) _mkdir(name)
#define environment _environ
#include <stdlib.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <unistd.h>
extern char **environ;
#define environment environ

/* Names that the Mac libraries look up in the game. They aren't exported, so finding them needs the
   symbol table. No game object exists, so both libraries stay idle. */
#define HIDDEN __attribute__((visibility("hidden"), used))
HIDDEN void *gGameApp;
HIDDEN void *_ZN9EScriptVM12m_spScriptVME;
HIDDEN void *_ZN7GameApp11GetScriptVMEv(void) { return 0; }
HIDDEN void *_ZN9EScriptVM14GetGlobalStateEv(void) { return 0; }
HIDDEN int _ZN9EScriptVM10InCutsceneEv(void) { return 0; }
HIDDEN int lua_dostring(void) { return 0; }
HIDDEN void lua_getglobal(void) {}
HIDDEN int lua_gettop(void) { return 0; }
HIDDEN void lua_settop(void) {}
HIDDEN float lua_tonumber(void) { return 0; }
HIDDEN const char *lua_tostring(void) { return 0; }
HIDDEN int lua_type(void) { return 0; }
#else
#include <unistd.h>
extern char **environ;
#define environment environ
#endif

#ifndef _WIN32
#include <sys/stat.h>
#define make_folder(name) mkdir(name, 0755)
#endif

static void write_libraries(FILE *out)
{
#ifdef _WIN32
    MODULEENTRY32 module = {sizeof module};
    HANDLE list;
    /* The game loads these two. The mod and the graphics library go in beside it under their names. */
    LoadLibraryA("dinput8.dll");
    LoadLibraryA("d3d9.dll");
    list = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (Module32First(list, &module))
        do fprintf(out, "library %s\n", module.szExePath); while (Module32Next(list, &module));
    CloseHandle(list);
#elif defined(__APPLE__)
    for (uint32_t i = 0; i < _dyld_image_count(); i++) fprintf(out, "library %s\n", _dyld_get_image_name(i));
#else
    char line[4096], last[4096] = "";
    FILE *maps = fopen("/proc/self/maps", "r");
    while (maps && fgets(line, sizeof line, maps)) {
        char *path = strchr(line, '/');
        if (path && strcmp(path, last)) fprintf(out, "library %s", strcpy(last, path));
    }
    if (maps) fclose(maps);
#endif
}

/* The same kind of path as the game uses, from its own folder */
static void try_to_save(FILE *out)
{
    const char *path = "Profiles/Stand-in/save";
    FILE *save;
    make_folder("Profiles");
    make_folder("Profiles/Stand-in");
    save = fopen(path, "w");
    if (save) {
        fputs("save", save);
        fclose(save);
    }
    save = fopen(path, "r");
    fprintf(out, save ? "save written\n" : "save kept out\n");
    if (save) fclose(save);
    remove(path);
}

int main(int argc, char **argv)
{
    FILE *out = fopen("fake-game.tmp", "w");
    if (!out) return 1;
    for (int i = 1; i < argc; i++) fprintf(out, "argument %s\n", argv[i]);
    for (char **item = environment; *item; item++)
        if (!strncmp(*item, "PSY", 3) || !strncmp(*item, "BRAIN_TUMBLER_", 14)) fprintf(out, "setting %s\n", *item);
#ifdef __APPLE__
    char folder[4096];
    if (getcwd(folder, sizeof folder)) fprintf(out, "folder %s\n", folder);
#endif
    write_libraries(out);
    try_to_save(out);
    /* Give a library that breaks the game after loading time to do it. */
#ifdef _WIN32
    Sleep(4000);
#else
    sleep(4);
#endif
    fprintf(out, "finished\n");
    fclose(out);
    return rename("fake-game.tmp", "fake-game.txt") != 0;
}
