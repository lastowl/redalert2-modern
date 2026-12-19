// SPDX-License-Identifier: GPL-3.0-or-later
// One game (lane Y5; yr/README.md "One game"): the combined app's thin host. It owns the
// process, SDL and the window, and runs one engine at a time: ra2-engine (Red Alert 2, built
// from src/recovered) or yr-engine (Yuri's Revenge, from the pinned ra2-decomp tree), each a
// bundle with the whole game and its own copy of the platform layer, exporting only
// ra2_engine_main (engine_api.h). The main menu's toggle ends the running game through its own
// Exit Game; this host then starts the other engine on the same window, without its start-up
// movies. The game chosen last is kept in the settings ("game=ra2|yr") and starts next time,
// with its movies.
//
// Each start of an engine maps a fresh copy of its bundle (a temporary file, unlinked once
// mapped): the game's globals start as the original's did, with its static initialisers. The
// ended engine's exit handlers run when it ends (its static destructors, Prog_End, the
// settings save); its image stays mapped (its threads may still be parked in it), never called.
//
// ra2yr-one (RA2_NATIVE_ONE_EXECUTABLE, lane Y8): the same host with both engines linked in (the
// design for iOS, where no bundle can be loaded): a start resets the game's own __data/__bss to
// the bytes they held before its first start and runs its initialisers again; an end runs the exit
// handlers registered by its code (its __text, bounded by the engine markers).
//
//   ra2yr-native [--game=ra2|yr] [--launcher] [--engine-dir=<dir>] [--engine-scripts=<s0>,<s1>,...] <the game's options...>
//
// The launcher (lane P106, issue #9; platform/sdl/launcher.cpp): started as the app (the Mac's
// RA2YR.app, Windows' RA2.exe, the iOS app) without --game, a screen comes first: Red Alert 2 or
// Yuri's Revenge, the game folder, "start the game directly next time" (launcher=0 in the settings,
// then the game chosen last starts at once while its files are there). --launcher shows it always;
// --game=, a test run (--run-to, --engine-scripts, --smoke-test, --play) and RA2_NATIVE_LAUNCHER=0
// skip it; RA2_NATIVE_LAUNCHER=1 treats a start from a terminal as the app's (tests/launcher.py).
//
// Windows (lane Y16): the engines are DLLs (ra2-engine.dll, yr-engine.dll) exporting only
// ra2_engine_main, beside RA2.exe (target RA2YRNative) and the one SDL3.dll all three share. Each start loads
// a fresh copy of the engine's DLL (copied to %TEMP%: the loader maps a file once per process),
// so the game starts from its static initialisers; an ended engine's exit handlers run through its
// DLL entry point with DLL_PROCESS_DETACH (what FreeLibrary would run: the C runtime's atexit table
// of that DLL, the static destructors), and its image stays loaded, never called again. Copies of
// earlier runs left in %TEMP% are deleted at the next start.
//
// x86_64 Linux (lane L8): the engines are shared objects (ra2-engine.so, yr-engine.so) beside
// ra2yr-native, each exporting only ra2_engine_main (a version script), linked against the one
// system libSDL3.so all three share. Each start dlopens a fresh copy (in an anonymous memory
// file, memfd_create: glibc's loader, as dyld, maps a file once per process); an ended engine's
// exit handlers run through its DT_FINI_ARRAY (what dlclose would run: crtbegin's
// __do_global_dtors_aux, which calls __cxa_finalize with the engine's own __dso_handle: its atexit
// table and static destructors), and its image stays mapped, never called again. ra2yr-one (the
// iOS form) is not built on Linux: glibc has no __cxa_finalize_ranges to end one game's handlers
// inside one image.
#if RA2_NATIVE_ONE_EXECUTABLE && defined(__linux__)
#error "ra2yr-one is not built on Linux (yr/combined.cmake): the engines are shared objects there"
#endif
#ifdef _WIN32
#define SDL_MAIN_HANDLED 1
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>      // iOS: SDL's UIKit start-up calls this file's main (ra2yr-one)
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <fcntl.h>
#include <link.h>
#include <sys/mman.h>
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include <android/dlext.h>
#include <sys/syscall.h>
#endif
#else
#if !RA2_NATIVE_ONE_EXECUTABLE
#include <copyfile.h>
#endif
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <TargetConditionals.h>
#endif
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <sys/stat.h>
#include <map>
#include <string>
#include <vector>

#include "../../platform/sdl/engine_api.h"
#include "../../platform/sdl/launcher.hpp"
#if RA2_NATIVE_ONE_EXECUTABLE
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#endif

#if !defined(_WIN32) && !defined(__linux__)
extern "C" {
// libSystem: the exit handlers registered by code in the given ranges (what dlclose runs).
struct __cxa_range_t { const void *addr; size_t length; };
void __cxa_finalize_ranges(const struct __cxa_range_t ranges[], unsigned int count);
}
#endif

namespace {

#ifdef _WIN32
// The UCRT's environment, which the engine DLLs read too (one ucrtbase.dll per process).
int setenv(const char *name, const char *value, int) { return _putenv_s(name, value); }
int unsetenv(const char *name) { return _putenv_s(name, ""); }
#endif

const char *game_key(int game) { return game == RA2_ENGINE_YR ? "yr" : "ra2"; }
const char *game_name(int game) { return game == RA2_ENGINE_YR ? "Yuri's Revenge" : "Red Alert 2"; }

// The settings file the engines' app mode uses (platform/sdl/app_mode.hpp settings_path).
std::string settings_path()
{
    const char *s = getenv("RA2_NATIVE_SETTINGS");
    if (s && *s) return s;
#ifdef _WIN32
    const char *appdata = getenv("APPDATA");     // host_win.cpp settings_dir: %APPDATA%\RA2Native
    return std::string(appdata ? appdata : ".") + "\\RA2Native\\settings";
#elif defined(__ANDROID__)
    // host_android.cpp settings_dir: the app's internal files, RA2Native (lane A1).
    const char *internal = SDL_GetAndroidInternalStoragePath();
    return std::string(internal && *internal ? internal : ".") + "/RA2Native/settings";
#elif defined(__linux__)
    // host_linux.cpp settings_dir: $XDG_CONFIG_HOME/RA2Native (an absolute one), else ~/.config/RA2Native.
    const char *config = getenv("XDG_CONFIG_HOME");
    if (config && *config == '/') return std::string(config) + "/RA2Native/settings";
    const char *home = getenv("HOME");
    return std::string(home && *home ? home : ".") + "/.config/RA2Native/settings";
#else
    const char *home = getenv("HOME");
    return std::string(home ? home : "") + "/Library/Application Support/RA2Native/settings";
#endif
}
void make_dir(std::string const &dir)
{
#ifdef _WIN32
    _mkdir(dir.c_str());
#else
    mkdir(dir.c_str(), 0755);
#endif
}
// A "key=value" line (spaces around '=' allowed, as app_mode.hpp's Settings reads it); false for a
// comment or another line.
bool split_setting(std::string line, std::string &key, std::string &value)
{
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
    size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || eq == std::string::npos) return false;
    auto trim = [](std::string t) {
        size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
        return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
    };
    key = trim(line.substr(0, eq));
    value = trim(line.substr(eq + 1));
    return true;
}
std::string read_setting(const char *key)
{
    FILE *f = fopen(settings_path().c_str(), "r");
    if (!f) return "";
    char line[4096];
    std::string found;
    while (fgets(line, sizeof line, f)) {
        std::string k, v;
        if (split_setting(line, k, v) && k == key) found = v;
    }
    fclose(f);
    return found;
}
// key=value, the file's other lines kept (the engines own them).
void write_setting(const char *key, const char *value)
{
    std::string path = settings_path();
    std::vector<std::string> lines;
    bool replaced = false;
    if (FILE *f = fopen(path.c_str(), "r")) {
        char line[4096];
        while (fgets(line, sizeof line, f)) {
            std::string l = line;
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            std::string k, v;
            if (split_setting(l, k, v) && k == key) {
                l = std::string(key) + "=" + value;
                replaced = true;
            }
            lines.push_back(l);
        }
        fclose(f);
    } else {
        lines.push_back("# RA2 settings: key=value lines (docs/PLAYING.md, \"The settings file\"). Edit with the app closed.");
    }
    if (!replaced) lines.push_back(std::string(key) + "=" + value);
    size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos) {
        std::string dir = path.substr(0, slash);
        for (size_t i = 1; i <= dir.size(); ++i)
            if (i == dir.size() || dir[i] == '/' || dir[i] == '\\') make_dir(dir.substr(0, i));
    }
    std::string tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "w");
    if (!f) return;
    for (auto const &l : lines) fprintf(f, "%s\n", l.c_str());
    fclose(f);
#ifdef _WIN32
    MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
#else
    rename(tmp.c_str(), path.c_str());
#endif
}

std::string executable_dir()
{
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, sizeof buf);
    std::string path(buf, n);
    size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? "." : path.substr(0, slash);
#endif
#if defined(__ANDROID__)
    // Android (lane A1): the app's native library folder, where this libmain.so and the engines are (the app's
    // libraries are extracted there: android/app/build.gradle, useLegacyPackaging).
    Dl_info info = {};
    if (!dladdr((const void *)&executable_dir, &info) || !info.dli_fname) return ".";
    std::string path = info.dli_fname;
    size_t slash = path.rfind('/');
    return slash == std::string::npos ? "." : path.substr(0, slash);
#elif defined(__linux__)
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return ".";
    std::string path(buf, (size_t)n);
    size_t slash = path.rfind('/');
    return slash == std::string::npos ? "." : path.substr(0, slash);
#elif !defined(_WIN32)
    char buf[4096];
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) != 0) return ".";
    char real[PATH_MAX];
    std::string path = realpath(buf, real) ? real : buf;
    size_t slash = path.rfind('/');
    return slash == std::string::npos ? "." : path.substr(0, slash);
#endif
}

// Started as the app, not from a terminal or a test (as hostos::launched_as_app): the Mac's
// executable inside an .app, Windows' GUI RA2.exe (no console), always on iOS.
bool launched_as_app()
{
#if defined(_WIN32)
    return GetConsoleWindow() == nullptr;
#elif RA2_NATIVE_ONE_EXECUTABLE && defined(__APPLE__) && TARGET_OS_IPHONE
    return true;
#elif defined(__ANDROID__)
    return true;    // always the app (lane A1)
#elif defined(__linux__)
    return false;   // no app bundle to tell by on Linux: --launcher or RA2_NATIVE_LAUNCHER=1 shows the launcher
#else
    char buf[4096];
    uint32_t size = sizeof buf;
    return _NSGetExecutablePath(buf, &size) == 0 && strstr(buf, ".app/Contents/MacOS/") != nullptr;
#endif
}
std::string launcher_get(const char *key) { return read_setting(key); }
void launcher_set(const char *key, const char *value) { write_setting(key, value); }

struct Engine {
    void *handle = nullptr;
    ra2_engine_main_fn main = nullptr;
    const void *base = nullptr;     // its Mach-O header (Windows: its module; Linux: its link_map)
};

#ifdef _WIN32
std::string temp_dir()
{
    char buf[MAX_PATH];
    DWORD n = GetTempPathA(sizeof buf, buf);
    std::string dir = n ? std::string(buf, n) : std::string(".\\");
    if (dir.back() != '\\' && dir.back() != '/') dir += '\\';
    return dir;
}
// Copies of the engines left by earlier runs (a loaded DLL cannot be deleted): those no process
// has loaded any more go now.
void delete_stale_copies()
{
    std::string dir = temp_dir();
    WIN32_FIND_DATAA found;
    HANDLE h = FindFirstFileA((dir + "ra2yr-*.dll").c_str(), &found);
    if (h == INVALID_HANDLE_VALUE) return;
    do DeleteFileA((dir + found.cFileName).c_str());
    while (FindNextFileA(h, &found));
    FindClose(h);
}
// A fresh image of the engine's DLL: a copy under a new name per start.
bool load_engine(std::string const &dir, int game, int serial, Engine &out)
{
    std::string dll = dir + "\\" + (game == RA2_ENGINE_YR ? "yr-engine.dll" : "ra2-engine.dll");
    char copy[MAX_PATH];
    snprintf(copy, sizeof copy, "%sra2yr-%lu-%d-%s.dll", temp_dir().c_str(), (unsigned long)GetCurrentProcessId(), serial, game_key(game));
    if (!CopyFileA(dll.c_str(), copy, FALSE)) {
        fprintf(stderr, "one-game: cannot copy %s: error %lu\n", dll.c_str(), (unsigned long)GetLastError());
        return false;
    }
    HMODULE module = LoadLibraryA(copy);
    if (!module) {
        fprintf(stderr, "one-game: %s: LoadLibrary error %lu\n", dll.c_str(), (unsigned long)GetLastError());
        DeleteFileA(copy);
        return false;
    }
    auto entry = (ra2_engine_main_fn)(void *)GetProcAddress(module, "ra2_engine_main");
    if (!entry) {
        fprintf(stderr, "one-game: %s has no ra2_engine_main\n", dll.c_str());
        return false;
    }
    out.handle = module;
    out.main = entry;
    out.base = module;
    return true;
}

// The ended engine's exit handlers: its DLL entry point (the C runtime's DllMainCRTStartup) with
// DLL_PROCESS_DETACH, as FreeLibrary would call it, but the image stays loaded (a thread of it may
// still be parked there). The runtime runs the DLL's own atexit table: the static destructors,
// Prog_End, the app settings' save. At the process's exit the loader's own detach finds it done.
void finalize_engine(Engine const &e)
{
    const unsigned char *base = (const unsigned char *)e.base;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    DWORD rva = nt->OptionalHeader.AddressOfEntryPoint;
    if (!rva) return;
    typedef BOOL (WINAPI *DllEntry)(HINSTANCE, DWORD, LPVOID);
    ((DllEntry)(void *)(base + rva))((HINSTANCE)e.handle, DLL_PROCESS_DETACH, nullptr);
}
#elif defined(__linux__)
// The engine's shared object copied into <out> (an open, empty file): plain reads and writes.
bool copy_engine(std::string const &from, int out)
{
    int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return false;
    std::vector<char> buf(1 << 20);
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buf.data(), buf.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = n == 0;
            break;
        }
        for (ssize_t done = 0; ok && done < n;) {
            ssize_t w = write(out, buf.data() + done, (size_t)(n - done));
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) ok = false;
            else done += w;
        }
        if (!ok) break;
    }
    int saved = errno;
    close(in);
    errno = saved;
    return ok;
}

// A fresh image of the engine: glibc's loader maps a file once per process (by its device and
// inode), so each start copies it, into an anonymous memory file (memfd_create): nothing on disk,
// no name another user could plant a link at or swap between the copy and the load. Its fd stays
// open for the process's life (the image stays mapped too, finalize_engine): the loader also knows
// a loaded object by the name it was opened with, so a later start given a reused
// /proc/self/fd/<n> would get the ended engine's handle back instead of a fresh image. Only where
// the kernel has no memfd_create (ENOSYS): a private 0700 folder from mkdtemp, the copy made
// there with O_EXCL | O_NOFOLLOW, both removed once loaded. RTLD_LOCAL: the two engines never see
// each other's names.
#ifdef __ANDROID__
// Android (lane A1): the engines are the app's libraries libra2-engine.so and libyr-engine.so, in its native library
// folder. Each start loads a fresh copy as on Linux (an anonymous memory file), given to the loader as a descriptor
// (android_dlopen_ext): the app's linker namespace would refuse the /proc/self/fd path. bionic's memfd_create
// wrapper is API 30's: the system call itself is older.
bool load_engine(std::string const &dir, int game, int serial, Engine &out)
{
    std::string engine = dir + "/" + (game == RA2_ENGINE_YR ? "libyr-engine.so" : "libra2-engine.so");
    std::string name = std::string("ra2yr-") + game_key(game) + "-" + std::to_string(serial) + ".so";
    int fd = (int)syscall(__NR_memfd_create, name.c_str(), MFD_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "one-game: no memory file for a copy of %s: %s\n", engine.c_str(), strerror(errno));
        return false;
    }
    if (!copy_engine(engine, fd)) {
        fprintf(stderr, "one-game: cannot copy %s: %s\n", engine.c_str(), strerror(errno));
        close(fd);
        return false;
    }
    android_dlextinfo ext = {};
    ext.flags = ANDROID_DLEXT_USE_LIBRARY_FD;
    ext.library_fd = fd;
    void *handle = android_dlopen_ext(name.c_str(), RTLD_NOW | RTLD_LOCAL, &ext);
    if (!handle) {
        fprintf(stderr, "one-game: %s: %s\n", engine.c_str(), dlerror());
        close(fd);
        return false;
    }
    auto entry = (ra2_engine_main_fn)dlsym(handle, "ra2_engine_main");
    Dl_info info = {};
    if (!entry || !dladdr((const void *)entry, &info)) {
        fprintf(stderr, "one-game: %s has no ra2_engine_main\n", engine.c_str());
        return false;
    }
    out.handle = handle;
    out.main = entry;
    out.base = info.dli_fbase;
    // Phone-test diagnostics (the stuck Skirmish Score, 2026-12-19; not for upstream): where the engine lies, for a
    // profile's addresses (simpleperf sees the memory file's mapping as unknown).
    fprintf(stderr, "one-game: %s loaded at %p\n", engine.c_str(), info.dli_fbase);
    return true;
}

// The ended engine's exit handlers, as dlclose would run them (Linux's below; bionic has no dlinfo link map: the
// engine's dynamic section is found among the loaded images by its load address).
void finalize_engine(Engine const &e)
{
    struct Found { const void *base; ElfW(Addr) bias; const ElfW(Dyn) *dynamic; } found = {e.base, 0, nullptr};
    dl_iterate_phdr([](struct dl_phdr_info *info, size_t, void *data) {
        Found *f = (Found *)data;
        for (int i = 0; i < info->dlpi_phnum; ++i) {
            const ElfW(Phdr) &ph = info->dlpi_phdr[i];
            if (ph.p_type == PT_LOAD && ph.p_offset == 0 && (const void *)(info->dlpi_addr + ph.p_vaddr) == f->base) {
                for (int j = 0; j < info->dlpi_phnum; ++j)
                    if (info->dlpi_phdr[j].p_type == PT_DYNAMIC)
                        f->dynamic = (const ElfW(Dyn) *)(info->dlpi_addr + info->dlpi_phdr[j].p_vaddr);
                f->bias = info->dlpi_addr;
                return 1;
            }
        }
        return 0;
    }, &found);
    if (!found.dynamic) {
        fprintf(stderr, "one-game: the ended engine's image was not found: its exit handlers not run\n");
        return;
    }
    ElfW(Addr) fini_array = 0, fini = 0;
    size_t fini_array_size = 0;
    for (const ElfW(Dyn) *d = found.dynamic; d->d_tag != DT_NULL; ++d) {
        if (d->d_tag == DT_FINI_ARRAY) fini_array = d->d_un.d_ptr;
        else if (d->d_tag == DT_FINI_ARRAYSZ) fini_array_size = d->d_un.d_val;
        else if (d->d_tag == DT_FINI) fini = d->d_un.d_ptr;
    }
    typedef void (*Finaliser)(void);
    if (fini_array && fini_array_size) {
        Finaliser *list = (Finaliser *)(found.bias + fini_array);
        for (size_t i = fini_array_size / sizeof(Finaliser); i-- > 0;)
            if (list[i]) list[i]();
    }
    if (fini) ((Finaliser)(found.bias + fini))();
}
#else
bool load_engine(std::string const &dir, int game, int serial, Engine &out)
{
    (void)serial;
    std::string engine = dir + "/" + (game == RA2_ENGINE_YR ? "yr-engine.so" : "ra2-engine.so");
    std::string name = std::string("ra2yr-") + game_key(game);
    std::string path, private_dir;
    int fd = memfd_create(name.c_str(), MFD_CLOEXEC);
    if (fd < 0 && errno == ENOSYS) {
        const char *tmpdir = getenv("TMPDIR");
        std::string tmpl = std::string(tmpdir && *tmpdir == '/' ? tmpdir : "/tmp") + "/ra2yr-XXXXXX";
        std::vector<char> folder(tmpl.begin(), tmpl.end());
        folder.push_back(0);
        if (mkdtemp(folder.data())) {   // mode 0700
            private_dir = folder.data();
            path = private_dir + "/" + name + ".so";
            fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0700);
        }
    }
    if (fd < 0) {
        fprintf(stderr, "one-game: no file for a copy of %s: %s\n", engine.c_str(), strerror(errno));
        if (!private_dir.empty()) rmdir(private_dir.c_str());
        return false;
    }
    bool copied = copy_engine(engine, fd);
    int copy_error = errno;
    if (private_dir.empty()) path = "/proc/self/fd/" + std::to_string(fd);
    else if (close(fd) != 0 && copied) copied = false, copy_error = errno;
    void *handle = copied ? dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL) : nullptr;
    const char *load_error = copied && !handle ? dlerror() : nullptr;
    if (!private_dir.empty()) {
        unlink(path.c_str());
        rmdir(private_dir.c_str());
    } else if (!handle) {
        close(fd);
    }
    if (!copied) {
        fprintf(stderr, "one-game: cannot copy %s: %s\n", engine.c_str(), strerror(copy_error));
        return false;
    }
    if (!handle) {
        fprintf(stderr, "one-game: %s: %s\n", engine.c_str(), load_error ? load_error : "dlopen failed");
        return false;
    }
    auto entry = (ra2_engine_main_fn)dlsym(handle, "ra2_engine_main");
    struct link_map *map = nullptr;
    if (!entry || dlinfo(handle, RTLD_DI_LINKMAP, &map) != 0 || !map) {
        fprintf(stderr, "one-game: %s has no ra2_engine_main\n", engine.c_str());
        return false;
    }
    out.handle = handle;
    out.main = entry;
    out.base = map;
    return true;
}

// The ended engine's exit handlers, as dlclose would run them (glibc's _dl_fini order: the
// DT_FINI_ARRAY entries last to first, then DT_FINI), now rather than at the process's exit over
// another game; the image stays mapped (a thread of it may still be parked there). Its
// __do_global_dtors_aux runs __cxa_finalize for the engine's __dso_handle (the handlers its code
// registered, each marked done) and then stays done, so the loader's own pass at the process's
// exit finds nothing left to run.
void finalize_engine(Engine const &e)
{
    const struct link_map *map = (const struct link_map *)e.base;
    ElfW(Addr) base = map->l_addr;
    ElfW(Addr) fini_array = 0, fini = 0;
    size_t fini_array_size = 0;
    for (const ElfW(Dyn) *d = map->l_ld; d->d_tag != DT_NULL; ++d) {
        if (d->d_tag == DT_FINI_ARRAY) fini_array = d->d_un.d_ptr;
        else if (d->d_tag == DT_FINI_ARRAYSZ) fini_array_size = d->d_un.d_val;
        else if (d->d_tag == DT_FINI) fini = d->d_un.d_ptr;
    }
    // The loader leaves these tags as the file has them (not relocated: _dl_fini adds l_addr).
    typedef void (*Finaliser)(void);
    if (fini_array && fini_array_size) {
        Finaliser *list = (Finaliser *)(base + fini_array);
        for (size_t i = fini_array_size / sizeof(Finaliser); i-- > 0;)
            if (list[i]) list[i]();
    }
    if (fini) ((Finaliser)(base + fini))();
}
#endif  // __ANDROID__
#elif !RA2_NATIVE_ONE_EXECUTABLE
// A fresh image of the bundle: dyld maps a file once per process, so each start copies it.
bool load_engine(std::string const &dir, int game, int serial, Engine &out)
{
    std::string bundle = dir + "/" + (game == RA2_ENGINE_YR ? "yr-engine.so" : "ra2-engine.so");
    const char *tmpdir = getenv("TMPDIR");
    char copy[1024];
    snprintf(copy, sizeof copy, "%s/ra2yr-%d-%d-%s.so", tmpdir && *tmpdir ? tmpdir : "/tmp", (int)getpid(), serial, game_key(game));
    if (copyfile(bundle.c_str(), copy, nullptr, COPYFILE_DATA | COPYFILE_STAT) != 0) {
        fprintf(stderr, "one-game: cannot copy %s: %s\n", bundle.c_str(), strerror(errno));
        return false;
    }
    void *handle = dlopen(copy, RTLD_NOW | RTLD_LOCAL);
    unlink(copy);
    if (!handle) {
        fprintf(stderr, "one-game: %s: %s\n", bundle.c_str(), dlerror());
        return false;
    }
    auto entry = (ra2_engine_main_fn)dlsym(handle, "ra2_engine_main");
    Dl_info info = {};
    if (!entry || !dladdr((const void *)entry, &info)) {
        fprintf(stderr, "one-game: %s has no ra2_engine_main\n", bundle.c_str());
        return false;
    }
    out.handle = handle;
    out.main = entry;
    out.base = info.dli_fbase;
    return true;
}

// The ended engine's exit handlers (atexit and C++ static destructors registered by its code),
// as dlclose or exit would run them, now rather than at the process's exit over another game.
void finalize_engine(Engine const &e)
{
    const struct mach_header_64 *h = (const struct mach_header_64 *)e.base;
    std::vector<__cxa_range_t> ranges;
    const uint8_t *c = (const uint8_t *)(h + 1);
    intptr_t slide = 0;
    for (int pass = 0; pass < 2; ++pass) {
        c = (const uint8_t *)(h + 1);
        for (uint32_t i = 0; i < h->ncmds; ++i) {
            const struct load_command *lc = (const struct load_command *)c;
            if (lc->cmd == LC_SEGMENT_64) {
                const struct segment_command_64 *s = (const struct segment_command_64 *)c;
                if (pass == 0 && !strcmp(s->segname, "__TEXT")) slide = (intptr_t)((uintptr_t)h - s->vmaddr);
                if (pass == 1 && s->vmsize && strcmp(s->segname, "__LINKEDIT") && strcmp(s->segname, "__PAGEZERO"))
                    ranges.push_back({(const void *)(s->vmaddr + slide), (size_t)s->vmsize});
            }
            c += lc->cmdsize;
        }
    }
    __cxa_finalize_ranges(ranges.data(), (unsigned)ranges.size());
}
#endif


#if RA2_NATIVE_ONE_EXECUTABLE
// The engines linked in (yr/combined.cmake): their entries and their section markers.
extern "C" {
int ra2_engine_main_ra2(int, char **, struct ra2_engine_host *);
int ra2_engine_main_yr(int, char **, struct ra2_engine_host *);
extern int ra2_data_begin, ra2_data_end, ra2_bss_begin, ra2_bss_end, ra2_common_begin, ra2_common_end;
extern int yr_data_begin, yr_data_end, yr_bss_begin, yr_bss_end, yr_common_begin, yr_common_end;
void ra2_text_begin(void); void ra2_text_end(void);
void yr_text_begin(void); void yr_text_end(void);
}
struct Span { uint8_t *begin; uint8_t *end; std::vector<uint8_t> pristine; };
struct Linked {
    ra2_engine_main_fn main;
    const char *init_section;
    Span data, bss, common;
    const void *text_begin, *text_end;
    bool started = false;
};
Linked linked[2] = {
    {ra2_engine_main_ra2, "__ra2e_init", {(uint8_t *)&ra2_data_begin, (uint8_t *)(&ra2_data_end + 1), {}},
     {(uint8_t *)&ra2_bss_begin, (uint8_t *)(&ra2_bss_end + 1), {}},
     {(uint8_t *)&ra2_common_begin, (uint8_t *)(&ra2_common_end + 1), {}}, (const void *)ra2_text_begin, (const void *)ra2_text_end},
    {ra2_engine_main_yr, "__yre_init", {(uint8_t *)&yr_data_begin, (uint8_t *)(&yr_data_end + 1), {}},
     {(uint8_t *)&yr_bss_begin, (uint8_t *)(&yr_bss_end + 1), {}},
     {(uint8_t *)&yr_common_begin, (uint8_t *)(&yr_common_end + 1), {}}, (const void *)yr_text_begin, (const void *)yr_text_end},
};
// Before the game's first start its spans are as the image has them (dyld has bound them, no
// initialiser of the game has run): kept; each later start copies them back. Then its initialisers.
void start_linked(int game)
{
    Linked &l = linked[game];
    for (Span *s : {&l.data, &l.bss, &l.common}) {
        if (s->end <= s->begin) { fprintf(stderr, "one-game: %s: bad engine span\n", game_key(game)); abort(); }
        if (!l.started) s->pristine.assign(s->begin, s->end);
        else memcpy(s->begin, s->pristine.data(), s->pristine.size());
    }
    unsigned long size = 0;
    uint8_t *start = getsectiondata(&_mh_execute_header, "__DATA", l.init_section, &size);
    typedef void (*Initialiser)(void);
    for (unsigned long i = 0; i < size / sizeof(Initialiser); ++i) ((Initialiser *)start)[i]();
    fprintf(stderr, "one-game: %s engine %s: data %zu + bss %zu + common %zu bytes, %lu initialisers\n", game_key(game),
            l.started ? "reset" : "first start", l.data.pristine.size(), l.bss.pristine.size(), l.common.pristine.size(),
            size / sizeof(Initialiser));
    l.started = true;
}
void finalize_linked(int game)
{
    Linked const &l = linked[game];
    uintptr_t a = (uintptr_t)l.text_begin, b = (uintptr_t)l.text_end;
    __cxa_range_t range = {(const void *)(a < b ? a : b), (size_t)(a < b ? b - a : a - b) + 16};
    __cxa_finalize_ranges(&range, 1);
}
#endif
}  // namespace

int main(int argc, char **argv)
{
    int game = -1;
    std::string engine_dir = executable_dir();
    bool test_run = false;
    bool launcher_forced = false;
    long run_seconds = 0;
    std::vector<std::string> scripts;
    std::vector<char *> args;
    args.push_back(argv[0]);
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--game=ra2")) game = RA2_ENGINE_RA2;
        else if (!strcmp(argv[i], "--game=yr")) game = RA2_ENGINE_YR;
        else if (!strncmp(argv[i], "--engine-dir=", 13)) engine_dir = argv[i] + 13;
        else if (!strcmp(argv[i], "--launcher")) launcher_forced = true;
        // Test runs: one input script per engine start, in order (the host reads its script
        // afresh in each engine: its lines count that engine's dialogs and frames).
        else if (!strncmp(argv[i], "--engine-scripts=", 17)) {
            std::string list = argv[i] + 17;
            for (size_t at = 0; at <= list.size();) {
                size_t comma = list.find(',', at);
                if (comma == std::string::npos) comma = list.size();
                scripts.push_back(list.substr(at, comma - at));
                at = comma + 1;
            }
        }
        else {
            if (!strncmp(argv[i], "--run-to=", 9)) test_run = true;
            if (!strncmp(argv[i], "--run-seconds=", 14)) run_seconds = atol(argv[i] + 14);
            if (!strcmp(argv[i], "--smoke-test") || !strncmp(argv[i], "--play=", 7)) test_run = true;
            args.push_back(argv[i]);
        }
    }
    args.push_back(nullptr);
    // The settings are the app's; a test run keeps its hands off the user's unless it names a file.
    bool persist = !test_run || (getenv("RA2_NATIVE_SETTINGS") && *getenv("RA2_NATIVE_SETTINGS"));
    // The launcher (lane P106): the game folder the engines would use (--data-dir, RA2_DATA_DIR, the
    // settings' data_dir).
    std::string data_dir;
    if (const char *d = getenv("RA2_DATA_DIR")) data_dir = d;
    for (size_t i = 1; i + 1 < args.size(); ++i)
        if (args[i] && !strcmp(args[i], "--data-dir") && args[i + 1]) data_dir = args[i + 1];
    if (data_dir.empty() && persist) data_dir = read_setting("data_dir");
    const char *launcher_env = getenv("RA2_NATIVE_LAUNCHER");
    const char *input_script = getenv("RA2_NATIVE_INPUT_SCRIPT");     // a harness's
    bool show_launcher = launcher_forced ||
        (game < 0 && !test_run && scripts.empty() && !(input_script && *input_script) && !(launcher_env && !strcmp(launcher_env, "0")) &&
         (launched_as_app() || (launcher_env && !strcmp(launcher_env, "1"))));
    if (show_launcher && !launcher_forced && persist && read_setting("launcher") == "0") {
        // "Start the game directly next time": the game chosen last, while its files are there.
        std::string saved = read_setting("game");
        int last = saved == "yr" ? RA2_ENGINE_YR : RA2_ENGINE_RA2;
        if (launcher::game_ready(last, data_dir)) {
            fprintf(stderr, "one-game: launcher skipped (launcher=0 in the settings)\n");
            show_launcher = false;
        } else {
            fprintf(stderr, "one-game: launcher=0, but %s's files are not there: the launcher\n", game_name(last));
        }
    }
    if (game < 0 && !show_launcher) {
        std::string saved = persist ? read_setting("game") : "";
        game = saved == "yr" ? RA2_ENGINE_YR : RA2_ENGINE_RA2;
        fprintf(stderr, "one-game: starting %s (%s)\n", game_name(game), saved.empty() ? "default" : "the game chosen last");
    } else if (game >= 0) {
        fprintf(stderr, "one-game: starting %s (--game)\n", game_name(game));
    }
    if (persist && game >= 0) write_setting("game", game_key(game));
#ifdef _WIN32
    SDL_SetMainReady();
    delete_stale_copies();
#endif
#ifdef __ANDROID__
    // Landscape only (lane A3): without the hint SDL picks the orientation from the window's size, and a start behind
    // the lock screen (an upright window) locked the app upright, over the manifest's landscape.
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    const char *dump = getenv("RA2_NATIVE_WINDOW_DUMP");
    std::string dump_prefix = dump ? dump : "";
    void *window = nullptr;
    // The launcher (lane P106): false when the player quit (or a dry test run ended).
    auto run_launcher = [&](SDL_Window *existing) {
        std::string saved = persist ? read_setting("game") : "";
        int preferred = game >= 0 ? game : saved == "yr" ? RA2_ENGINE_YR : RA2_ENGINE_RA2;
        launcher::Settings store = {launcher_get, launcher_set};
        launcher::Choice choice = launcher::run(preferred, data_dir, store, settings_path(), existing);
        if (choice.game < 0) {
            if (choice.window) SDL_DestroyWindow(choice.window);
            return false;
        }
        game = choice.game;
        window = choice.window;
        fprintf(stderr, "one-game: starting %s (the launcher)\n", game_name(game));
        if (choice.folder_changed) {
            // The folder chosen in the launcher wins over the one the command line named.
            data_dir = choice.data_dir;
            setenv("RA2_DATA_DIR", choice.data_dir.c_str(), 1);
            for (size_t i = 1; i + 1 < args.size();) {
                if (args[i] && !strcmp(args[i], "--data-dir") && args[i + 1]) args.erase(args.begin() + i, args.begin() + i + 2);
                else ++i;
            }
        }
        return true;
    };
    if (show_launcher && !run_launcher(nullptr)) {
        SDL_Quit();
        return 0;
    }
    // Tests (RA2_NATIVE_LAUNCHER_DRY=1, tests/launcher.py): the game chosen (by the launcher, --game
    // or the settings) is logged and none started.
    if (getenv("RA2_NATIVE_LAUNCHER_DRY") && *getenv("RA2_NATIVE_LAUNCHER_DRY") == '1') {
        fprintf(stderr, "one-game: dry run: %s not started\n", game_name(game));
        if (window) SDL_DestroyWindow((SDL_Window *)window);
        SDL_Quit();
        return 0;
    }
    bool first = true;
#if (RA2_NATIVE_ONE_EXECUTABLE && defined(__APPLE__) && TARGET_OS_IPHONE) || defined(__ANDROID__)
    bool return_to_launcher = true;     // (an app does not end itself on iOS or Android)
#else
    const char *launcher_return = getenv("RA2_NATIVE_LAUNCHER_RETURN");
    bool return_to_launcher = launcher_return && !strcmp(launcher_return, "1");
#endif
    Uint64 started_ms = SDL_GetTicks();
    for (int serial = 0;; ++serial) {
        Engine e;
#if RA2_NATIVE_ONE_EXECUTABLE
        (void)engine_dir;
        e.main = linked[game].main;     // (its reset and initialisers: below, once its environment is set)
#else
        if (!load_engine(engine_dir, game, serial, e)) return 71;
#endif
        ra2_engine_host host = {};
        host.version = RA2_ENGINE_API_VERSION;
        host.game = game;
        host.window = window;
        host.skip_intro = first ? 0 : 1;
        host.toggle_label = game == RA2_ENGINE_YR ? "Play Red Alert 2" : "Play Yuri's Revenge";
        if (!scripts.empty()) {
            std::string script = serial < (int)scripts.size() ? scripts[serial] : "";
            if (script.empty()) unsetenv("RA2_NATIVE_INPUT_SCRIPT");
            else setenv("RA2_NATIVE_INPUT_SCRIPT", script.c_str(), 1);
        }
        // Test runs' window dumps (RA2_NATIVE_WINDOW_DUMP=<prefix>): each engine numbers its own
        // from 0, so each start writes under <prefix>-e<n>.
        if (!dump_prefix.empty()) setenv("RA2_NATIVE_WINDOW_DUMP", (dump_prefix + "-e" + std::to_string(serial)).c_str(), 1);
        fprintf(stderr, "one-game: engine %d: %s%s\n", serial, game_name(game), first ? "" : " (after a swap: no start-up movies)");
        fflush(stderr);
        // A test run's time limit (--run-seconds) is the whole run's: each engine gets what is left.
        std::vector<char *> engine_args = args;
        char seconds_arg[64];
        if (run_seconds > 0) {
            long left = run_seconds - (long)((SDL_GetTicks() - started_ms) / 1000);
            snprintf(seconds_arg, sizeof seconds_arg, "--run-seconds=%ld", left < 1 ? 1 : left);
            for (char *&a : engine_args)
                if (a && !strncmp(a, "--run-seconds=", 14)) a = seconds_arg;
        }
#if RA2_NATIVE_ONE_EXECUTABLE
        // The game's data reset and initialisers run now, after this start's environment (input
        // script, window dump prefix) is set: initialisers read it, as at a process start.
        start_linked(game);
#endif
        int code = e.main((int)engine_args.size() - 1, engine_args.data(), &host);
        // iOS (lane P106): Exit Game goes back to the launcher (an iOS app does not end itself, and
        // returning from main left a black screen, Scout1281): the engine ends as after a toggle.
        // RA2_NATIVE_LAUNCHER_RETURN=1 does the same on the Mac and Windows (tests; there Exit Game ends
        // the app).
        if (!host.swap && return_to_launcher) {
            fprintf(stderr, "one-game: %s ended (%d): back to the launcher\n", game_name(game), code);
            window = host.window;
#if RA2_NATIVE_ONE_EXECUTABLE
            finalize_linked(game);
#else
            finalize_engine(e);
#endif
            if (host.stop_threads) host.stop_threads();
            if (!run_launcher((SDL_Window *)window)) {
                SDL_Quit();
                return 0;
            }
            first = false;
            continue;
        }
        if (!host.swap) {
            fprintf(stderr, "one-game: %s ended (%d)\n", game_name(game), code);
#ifdef _WIN32
            // Its exit handlers now, while its threads still run (ExitProcess would run them in the
            // DLL's detach after ending every other thread), then its threads.
            finalize_engine(e);
            if (host.stop_threads) host.stop_threads();
#endif
            SDL_Quit();
            return code;
        }
        window = host.window;
#if RA2_NATIVE_ONE_EXECUTABLE
        finalize_linked(game);
#else
        finalize_engine(e);
#endif
        // Then its threads (lane Y9): the exit handlers have asked its own to end (Prog_End's
        // Kill_Mouse_Thread); the timers and the port's threads it left are ended here, so none
        // runs into the game's next start (a reset of its data in place, ra2yr-one).
        if (host.stop_threads) {
            int left = host.stop_threads();
            if (left) fprintf(stderr, "one-game: %s left %d thread(s) running\n", game_name(game), left);
        }
        if (host.swap != 2) game = game == RA2_ENGINE_YR ? RA2_ENGINE_RA2 : RA2_ENGINE_YR;   // 2: the same again (Mods)
        if (persist) write_setting("game", game_key(game));
        fprintf(stderr, "one-game: swap: %s next\n", game_name(game));
        first = false;
    }
}
