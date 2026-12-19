// SPDX-License-Identifier: GPL-3.0-or-later
// Linux implementations of the host's operating-system services (platform/sdl/host_os.hpp;
// platform/sdl/host_apple.mm is the macOS/iOS file, platform/win/host_win.cpp the Windows one). Native x86_64
// Linux spike (docs/linux-port-notes.md): XDG folders, fork/exec, xdg-open.
#include "../sdl/host_os.hpp"

#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/ucontext.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace {

std::string xdg(const char *variable, const char *home_fallback)
{
    const char *v = getenv(variable);
    if (v && *v == '/') return v;
    const char *home = getenv("HOME");
    return std::string(home && *home ? home : ".") + "/" + home_fallback;
}

// Starts SELF with ARGS in a new process (no shell). Not async-signal-safe beyond fork/execv.
bool spawn(const char *self, const std::vector<std::string> &args)
{
    std::vector<char *> argv;
    argv.push_back(const_cast<char *>(self));
    for (const std::string &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        execv(self, argv.data());
        _exit(127);
    }
    return true;
}

}  // namespace

namespace hostos {

std::string executable_path()
{
    char path[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    return n > 0 ? std::string(path, (size_t)n) : std::string();
}

// Started from a desktop launcher rather than a terminal: no terminal on standard input.
bool launched_as_app() { return !isatty(0) && getenv("RA2_NATIVE_FROM_TERMINAL") == nullptr; }

std::string settings_dir() { return xdg("XDG_CONFIG_HOME", ".config") + "/RA2Native"; }
std::string game_write_dir() { return xdg("XDG_DATA_HOME", ".local/share") + "/RA2Native/Game"; }
std::string log_dir() { return xdg("XDG_STATE_HOME", ".local/state") + "/RA2Native/Logs"; }

// Called from the fault handler: fork and execv only.
bool start_crash_report(const char *self, const char *log)
{
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        char flag[] = "--crash-report";
        char dash[] = "-";
        char *argv[] = {const_cast<char *>(self), flag, const_cast<char *>(log && *log ? log : dash), nullptr};
        execv(self, argv);
        _exit(127);
    }
    return true;
}
bool crash_report_at_next_start() { return false; }

bool relaunch(const char *self, const std::vector<std::string> &args)
{
    std::vector<std::string> all;
    all.push_back("--after-pid=" + std::to_string((long)getpid()));
    all.insert(all.end(), args.begin(), args.end());
    return spawn(self, all);
}
bool relaunch_supported() { return true; }

void wait_for_process(long pid)
{
    if (pid <= 0) return;
    for (int i = 0; i < 1000 && kill((pid_t)pid, 0) == 0; ++i) {
        struct timespec ts = {0, 10 * 1000 * 1000};
        nanosleep(&ts, nullptr);
    }
}

// The folder holding the file, in the desktop's file manager.
void reveal_file(const char *path)
{
    std::string dir = path;
    size_t slash = dir.rfind('/');
    if (slash != std::string::npos && slash > 0) dir.resize(slash);
    pid_t pid = fork();
    if (pid == 0) {
        execlp("xdg-open", "xdg-open", dir.c_str(), (char *)nullptr);
        _exit(127);
    }
}

bool fault_pc(void *context, uintptr_t *pc)
{
#if defined(__x86_64__)
    if (!context) return false;
    *pc = (uintptr_t)((const ucontext_t *)context)->uc_mcontext.gregs[REG_RIP];
    return true;
#else
    (void)context; (void)pc;
    return false;
#endif
}

bool post_system_click(void *, double, double) { return false; }
bool post_system_keys(void *, const char *) { return false; }

bool imports_game_files() { return false; }
bool pick_import_folder(void *, void (*)(void *, const char *), void *) { return false; }
bool usable_rect(void *, Rect *) { return false; }
void watch_audio_interruptions(void (*)(bool)) {}
bool toolbar_create(void *, ToolbarItem const *, int, void (*)(int)) { return false; }
void toolbar_set(int, bool, const char *) {}
void toolbar_place(Rect) {}
bool toolbar_hit(double, double) { return false; }
void toolbar_show(bool) {}
void skip_button_create(void *, void (*)()) {}
void skip_button_show(bool) {}
void keys_button_create(void *, void (*)()) {}
void pencil_squeeze_watch(void *, void (*)(int, bool, double, double)) {}
void keys_button_show(bool) {}
void keys_button_set(bool) {}
void keys_button_place(Rect) {}
void haptic(Haptic) {}
bool app_active() { return false; }
bool background_task_begin(const char *) { return false; }
void background_task_end() {}
bool background_task_expired() { return false; }
double background_time_remaining() { return -1; }
std::string device_report() { return ""; }
void exclude_from_backup(const char *) {}

}  // namespace hostos
