// SPDX-License-Identifier: GPL-3.0-or-later
// The host's Android services (host_os.hpp; lane A1): the counterpart of host_apple.mm's iOS side and
// host_linux.cpp, and the only host file with Android calls. Android is, like iOS, an app that cannot read a
// folder in place from one start to the next, so it imports the game files into its own storage
// (app_mode.hpp setup_imported) from the system folder picker (android/app: RA2Activity.pickFolder copies
// the chosen folder's game files into a staging folder, then calls nativeFolderChosen).
//
// Where things are (each created by the caller):
//   settings_dir:   <internal files>/RA2Native            the settings file and GameData (the imported files)
//   game_write_dir: <external app files>/Game            RA2.INI and saved games
//   log_dir:        <external app files>/Logs
//   Mods:           <external app files>/Mods             (main.cpp mod_roots: game_write_dir's parent)
// The external app files folder (Android/data/<package>/files) is the one a computer sees over USB, as iOS's
// Documents is the one the Files app shows: saves, logs and mods can be copied in and out. Neither needs a
// storage permission.
//
// Parts from shietgrupe-cpu13's Android port (github.com/shietgrupe-cpu13/redalert2-modern, GPL-3.0-or-later):
// the arm64 fault address and the folder picker's JNI bridge.
#include "../sdl/host_os.hpp"
#include "host_android.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

#include <android/log.h>
#include <jni.h>
#include <pthread.h>

#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <unistd.h>

#include <atomic>

namespace {

// The game's messages (stderr: every "host:", "touch:", "app:" line) into the system log, tag RA2 (lane A3: on
// Android stderr goes nowhere; `adb logcat -s RA2` reads them). Once per process: the two-game app links this file
// into its host and both engines, and the first copy loaded takes fd 2 for all of them (the environment marks it).
void *pump_stderr(void *arg)
{
    int fd = (int)(intptr_t)arg;
    char buf[2048];
    size_t used = 0;
    for (;;) {
        ssize_t n = read(fd, buf + used, sizeof buf - 1 - used);
        if (n <= 0) break;
        used += (size_t)n;
        size_t start = 0;
        for (size_t i = 0; i < used; ++i) {
            if (buf[i] != '\n') continue;
            buf[i] = 0;
            if (i > start) __android_log_write(ANDROID_LOG_INFO, "RA2", buf + start);
            start = i + 1;
        }
        if (start == 0 && used == sizeof buf - 1) {   // a line longer than the buffer: out in pieces
            buf[used] = 0;
            __android_log_write(ANDROID_LOG_INFO, "RA2", buf);
            used = 0;
        } else {
            memmove(buf, buf + start, used - start);
            used -= start;
        }
    }
    return nullptr;
}
__attribute__((constructor)) void stderr_to_logcat()
{
    if (getenv("RA2_STDERR_LOGCAT")) return;
    setenv("RA2_STDERR_LOGCAT", "1", 1);
    int p[2];
    if (pipe(p) != 0) return;
    setvbuf(stderr, nullptr, _IOLBF, 0);
    dup2(p[1], 2);
    close(p[1]);
    pthread_t t;
    if (pthread_create(&t, nullptr, pump_stderr, (void *)(intptr_t)p[0]) == 0) pthread_detach(t);
}

std::string or_cwd(const char *path) { return path && *path ? std::string(path) : std::string("."); }

// SDL reports these once its Java side has started (always before the game's main runs).
std::string internal_root() { return or_cwd(SDL_GetAndroidInternalStoragePath()) + "/RA2Native"; }
std::string external_root()
{
    // The external app folder can be missing (no shared storage mounted): the internal one then.
    const char *external = SDL_GetAndroidExternalStoragePath();
    return external && *external ? std::string(external) : internal_root();
}

// The folder picker's callback, until RA2Activity reports the copy. The pick and its finisher travel through Java
// as numbers (RA2Activity.pickFolder, nativeFolderChosen): the two-game app has this file in its host and in each
// engine, and the JNI call lands in whichever copy the activity loaded (the host's), so the copy that started the
// pick is the one that finishes it.
struct PendingPick {
    void (*done)(void *, const char *) = nullptr;
    void *user = nullptr;
    std::string path;
};
std::atomic<bool> pick_running{false};

// On SDL's thread (SDL_RunOnMainThread, run by the event loop setup_imported keeps pumping): the callback
// runs where the iOS picker's does.
void SDLCALL finish_pick(void *data)
{
    PendingPick *pick = (PendingPick *)data;
    pick_running = false;
    if (pick->done) pick->done(pick->user, pick->path.c_str());
    delete pick;
}

// RA2Activity's static methods (android/app/src/main/java/.../RA2Activity.java).
jmethodID activity_method(JNIEnv *env, jclass *cls, const char *name, const char *signature)
{
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (!env || !activity) return nullptr;
    *cls = env->GetObjectClass(activity);
    env->DeleteLocalRef(activity);
    if (!*cls) return nullptr;
    jmethodID m = env->GetStaticMethodID(*cls, name, signature);
    if (!m) {
        env->ExceptionClear();
        env->DeleteLocalRef(*cls);
        *cls = nullptr;
    }
    return m;
}

// A picker of RA2Activity's (pickFolder, pickModArchives): its answer comes back through nativeFolderChosen.
bool start_pick(const char *method, std::string const &destination_path, void (*done)(void *, const char *), void *user)
{
    if (pick_running.exchange(true)) return false;
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jclass cls = nullptr;
    jmethodID pick = activity_method(env, &cls, method, "(Ljava/lang/String;JJ)Z");
    if (!pick) {
        pick_running = false;
        return false;
    }
    PendingPick *p = new PendingPick;
    p->done = done;
    p->user = user;
    jstring destination = env->NewStringUTF(destination_path.c_str());
    bool started = destination && env->CallStaticBooleanMethod(cls, pick, destination, (jlong)(intptr_t)p,
                                                               (jlong)(intptr_t)&finish_pick);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        started = false;
    }
    if (destination) env->DeleteLocalRef(destination);
    env->DeleteLocalRef(cls);
    if (!started) {
        delete p;
        pick_running = false;
    }
    return started;
}

}  // namespace

namespace android_host {
std::string mods_dir() { return external_root() + "/Mods"; }
bool pick_mod_archives(void (*done)(void *, const char *), void *user)
{
    return start_pick("pickModArchives", mods_dir(), done, user);
}
}  // namespace android_host

// RA2Activity.nativeFolderChosen (on the activity's copy thread): the staging folder the chosen folder's game
// files were copied to, or null (cancelled, or the copy failed).
extern "C" JNIEXPORT void JNICALL Java_io_github_ra2native_RA2Activity_nativeFolderChosen(JNIEnv *env, jclass,
                                                                                            jstring path, jlong pick,
                                                                                            jlong finisher)
{
    PendingPick *p = (PendingPick *)(intptr_t)pick;
    if (!p || !finisher) return;
    if (path) {
        const char *utf = env->GetStringUTFChars(path, nullptr);
        if (utf) {
            p->path = utf;
            env->ReleaseStringUTFChars(path, utf);
        }
    }
    SDL_RunOnMainThread((SDL_MainThreadCallback)(intptr_t)finisher, p, false);
}

namespace hostos {

std::string executable_path()
{
    // The app's libmain.so (no executable of its own: the process is the system's app_process).
    Dl_info info = {};
    if (dladdr((const void *)&executable_path, &info) && info.dli_fname) return info.dli_fname;
    return std::string();
}

bool launched_as_app() { return true; }

std::string settings_dir() { return internal_root(); }
std::string game_write_dir() { return external_root() + "/Game"; }
std::string log_dir() { return external_root() + "/Logs"; }

// One activity, no second process: the report is shown at the next start, as on iOS.
bool start_crash_report(const char *, const char *) { return false; }
bool crash_report_at_next_start() { return true; }
bool relaunch(const char *, const std::vector<std::string> &) { return false; }
void wait_for_process(long) {}
bool relaunch_supported() { return false; }
void reveal_file(const char *) {}

bool fault_pc(void *context, uintptr_t *pc)
{
#if defined(__aarch64__)
    if (!context) return false;
    *pc = (uintptr_t)((const ucontext_t *)context)->uc_mcontext.pc;
    return true;
#else
    (void)context; (void)pc;
    return false;
#endif
}

bool post_system_click(void *, double, double) { return false; }
bool post_system_keys(void *, const char *) { return false; }

bool imports_game_files() { return true; }

bool pick_import_folder(void *, void (*done)(void *, const char *), void *user)
{
    // Beside GameData, so the import moves the files instead of copying them twice (game_files.hpp).
    return start_pick("pickFolder", settings_dir() + "/ImportSource", done, user);
}

// The window less the edges a phone hides (lane A3, the user's Mi 9 report: the rounded corners cut the touch controls
// and Skip, the camera cut-out covered part of the picture): RA2Activity.screenInsets, the cut-out's safe insets and
// the corners' radii at the sides, in the window's pixels (SDL's window coordinates on Android). The game's resolution
// (main.cpp) and the picture (host.cpp update_layout) fit what is left; the bars are black. native_window is the
// SDL_Window. RA2_NATIVE_SCREEN_EDGES=full: the whole window, as before.
bool usable_rect(void *native_window, Rect *out)
{
    SDL_Window *window = (SDL_Window *)native_window;
    int ww = 0, wh = 0;
    if (!window || !SDL_GetWindowSize(window, &ww, &wh) || ww <= 0 || wh <= 0) return false;
    int in[4] = {0, 0, 0, 0};
    const char *edges = getenv("RA2_NATIVE_SCREEN_EDGES");
    if (!(edges && !strcmp(edges, "full"))) {
        JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
        jclass cls = nullptr;
        jmethodID m = activity_method(env, &cls, "screenInsets", "()[I");
        if (m) {
            jintArray a = (jintArray)env->CallStaticObjectMethod(cls, m);
            if (env->ExceptionCheck()) env->ExceptionClear();
            else if (a && env->GetArrayLength(a) == 4) env->GetIntArrayRegion(a, 0, 4, (jint *)in);
            if (a) env->DeleteLocalRef(a);
            env->DeleteLocalRef(cls);
        }
    }
    for (int &v : in) v = v < 0 ? 0 : v;
    if (in[0] + in[2] >= ww / 2 || in[1] + in[3] >= wh / 2) in[0] = in[1] = in[2] = in[3] = 0;   // nonsense: the whole window
    static int logged[6] = {-1, -1, -1, -1, -1, -1};
    int now[6] = {in[0], in[1], in[2], in[3], ww, wh};
    if (memcmp(now, logged, sizeof now)) {
        memcpy(logged, now, sizeof now);
        fprintf(stderr, "host: screen edges kept clear %d/%d/%d/%d pixels (left/top/right/bottom) of %dx%d: the cut-out and rounded corners\n",
                in[0], in[1], in[2], in[3], ww, wh);
    }
    *out = Rect{(double)in[0], (double)in[1], (double)(ww - in[0] - in[2]), (double)(wh - in[1] - in[3])};
    return true;
}
// SDL pauses and resumes the audio device with the activity.
void watch_audio_interruptions(void (*)(bool)) {}

// The touch controls draw their own toolbar (host.cpp), as on Linux.
bool toolbar_create(void *, ToolbarItem const *, int, void (*)(int)) { return false; }
void toolbar_set(int, bool, const char *) {}
void toolbar_place(Rect) {}
bool toolbar_hit(double, double) { return false; }
void toolbar_show(bool) {}
void skip_button_create(void *, void (*)()) {}
void skip_button_show(bool) {}
void keys_button_create(void *, void (*)()) {}
void keys_button_show(bool) {}
void keys_button_set(bool) {}
void keys_button_place(Rect) {}

void haptic(Haptic kind)
{
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jclass cls = nullptr;
    jmethodID m = activity_method(env, &cls, "haptic", "(I)V");
    if (!m) return;
    env->CallStaticVoidMethod(cls, m, (jint)(kind == Haptic::hold ? 0 : 1));
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
}

// SDL's lifecycle events are the report on Android.
bool app_active() { return false; }
bool background_task_begin(const char *) { return false; }
void background_task_end() {}
bool background_task_expired() { return false; }
double background_time_remaining() { return -1; }

// The device's memory for the log (/proc/meminfo).
std::string device_report()
{
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return std::string();
    char line[256];
    std::string total, available;
    while (fgets(line, sizeof line, f)) {
        std::string *into = !strncmp(line, "MemTotal:", 9) ? &total : !strncmp(line, "MemAvailable:", 13) ? &available : nullptr;
        if (!into) continue;
        *into = line;
        while (!into->empty() && (into->back() == '\n' || into->back() == ' ')) into->pop_back();
    }
    fclose(f);
    return total.empty() ? std::string() : total + ", " + available;
}

// The imported files are excluded from Android's backup by the manifest's rules (android/app).
void exclude_from_backup(const char *) {}

}  // namespace hostos
