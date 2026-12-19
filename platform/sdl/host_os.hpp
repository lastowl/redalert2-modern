// SPDX-License-Identifier: GPL-3.0-or-later
// The host's operating-system services that are not SDL, standard C++ or POSIX
// (Scout1247, the Mac-port preparation for iOS; the standing portability rule:
// Apple-only calls live in one file per layer). host_apple.mm implements them on
// macOS and iOS; a Windows or other host supplies its own host_<platform> file
// with the same functions. Nothing here includes SDL: callers pass the native
// window handles SDL reports (SDL_PROP_WINDOW_COCOA_WINDOW_POINTER and
// SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER) as void *.
#pragma once
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

namespace hostos {

// This process's executable, resolved (empty when unknown).
std::string executable_path();
// Started as an app (macOS: the executable of an .app bundle, as Finder starts
// RA2.app; iOS: always), not as a plain program from a terminal.
bool launched_as_app();
// Where the app keeps things (each created on demand by the caller):
//   settings_dir: the settings file (macOS ~/Library/Application Support/RA2Native,
//                 iOS the container's Library/Application Support/RA2Native);
//   game_write_dir: the game's own writes, RA2.INI and saved games (macOS
//                 <settings_dir>/Game; iOS Documents/Game, visible in Files so
//                 saves can move between the Mac and the phone);
//   log_dir:      the log (macOS ~/Library/Logs/RA2Native; iOS Library/Logs/RA2Native).
std::string settings_dir();
std::string game_write_dir();
std::string log_dir();

// The crash dialog of the session that just faulted. Where the platform can
// start another process (macOS), start_crash_report starts this executable
// again with "--crash-report <log>" (async-signal-safe: called from the fault
// handler) and returns true; elsewhere (iOS: no fork/exec) it returns false and
// the app shows the report at its next start (crash_report_at_next_start).
bool start_crash_report(const char *self, const char *log);
bool crash_report_at_next_start();
// Starts this executable again with these arguments (lane C16: a new mod is used from a fresh
// start); false where the platform cannot (iOS), when the app applies it at its next start.
// The new process gets "--after-pid=<this process>" first and waits for it to end
// (wait_for_process) before it opens its window.
bool relaunch(const char *self, const std::vector<std::string> &args);
void wait_for_process(long pid);
bool relaunch_supported();
// Shows a file in the system's file manager (macOS Finder; nothing on iOS).
void reveal_file(const char *path);
// A fault handler's context: the faulting instruction's address (false when the
// layout is not known).
bool fault_pc(void *ucontext, uintptr_t *pc);

// Test input through the system's own event queue (macOS; RA2_NATIVE_NSEVENT_KEYS,
// packaging/README.md): a left click at a window point (points from the window's
// top left), and key presses for the characters a-z ('<' Backspace, '|' Return).
// False where not supported.
bool post_system_click(void *native_window, double x, double y);
bool post_system_keys(void *native_window, const char *text);

// The app copies the game files into its own storage once (iOS: an app cannot
// read a folder in place from one start to the next) instead of reading the
// installation where it is (macOS).
bool imports_game_files();
// iOS one-time import of the game files (README "iOS"): the folder picker. The
// callback receives the chosen folder's path (empty: cancelled) while the
// folder is readable (inside the picker's security scope), on the main thread.
// False when no picker can be shown (macOS uses SDL's dialogs).
bool pick_import_folder(void *native_window, void (*done)(void *user, const char *path), void *user);
// The Mod settings page's Add on iOS (Options > Enhancements > Mod > Settings...): the Files picker for a folder, a .zip
// or a .rar (a mod or a map pack), the callback as pick_import_folder's. False where there is none (the Mac uses SDL's
// dialogs).
bool pick_mod_source(void *native_window, void (*done)(void *user, const char *path), void *user);
// The part of the window the game may draw in and take touches from, in window
// points (Scout1248). iOS: the whole window (lane C13: the safe-area insets and
// reserved regions the Simulator reports are not the iPhone Duo's, which has no
// cutout or home indicator; they are logged, not used). Android (lane A3): the window
// less the camera cut-out and, at the sides, the rounded corners, in its pixels (native_window
// is the SDL_Window there). False where the whole window is usable without asking (macOS, Windows).
struct Rect { double x, y, w, h; };
bool usable_rect(void *native_window, Rect *out);
// Audio-session interruptions (iOS: a call, Siri, another app's audio session):
// the callback gets true when one begins and false when it ends, on the main
// thread. Nothing elsewhere.
void watch_audio_interruptions(void (*callback)(bool interrupted));
// The touch controls' toolbar (Scout1249, iOS): a Liquid Glass "…" button at the
// usable area's top left that slides a glass capsule of items in and out (the
// look of the user's duo-vnc toolbar: UIGlassEffect, capsule corners, dark glass,
// light SF Symbols). `tapped` gets an item's index on the main thread. False where
// there is no system toolbar (macOS: the host draws its own toggles for tests).
struct ToolbarItem { const char *symbol; const char *title; };
bool toolbar_create(void *native_window, ToolbarItem const *items, int count, void (*tapped)(int index));
// An item's state: on (accent tint) or off, and its title (nullptr: unchanged).
void toolbar_set(int index, bool on, const char *title);
// The toolbar ("…" and its items) shown or hidden: in play only (lane C10; the host decides).
void toolbar_show(bool show);
// The usable area moved (window points): the toolbar keeps to its top left, the Skip button
// to its top right (the Keys button is placed by keys_button_place).
void toolbar_place(Rect usable);
// The Skip button over a cutscene (lane I): a glass "Skip" capsule at the usable area's
// top right, shown and hidden by the host while ra2port::movie_playing(); `tapped` runs on
// the main thread (the host presses Escape). Made with the toolbar; toolbar_place keeps it
// in its corner. Nothing where there is no system toolbar (macOS has the Escape key).
// A Windows touch host would supply both from its own host_windows file (a toolbar and a
// button over the game window); the movie test and the Escape press are shared host code.
void skip_button_create(void *native_window, void (*tapped)());
// Apple Pencil Pro squeezes (iOS 17.5+, UIPencilInteraction on the game view): `squeezed` gets the
// phase (0 began, 1 changed, 2 ended, 3 cancelled) and, while the pencil hovers, its window point
// (points), on the main thread. A second call (the one-game app after a swap) replaces the callback.
// Nothing elsewhere.
void pencil_squeeze_watch(void *native_window, void (*squeezed)(int phase, bool hovering, double wx, double wy));
void skip_button_show(bool show);
// The Keys button in the menus (lane C10): a glass "Keys" capsule like Skip, placed by
// keys_button_place (lane C12: beside the menu panel, not over its art). `tapped` runs on the main thread (the host turns the on-screen keyboard on or
// off); keys_button_set tints it while the keyboard is up. Made with the toolbar.
void keys_button_create(void *native_window, void (*tapped)());
void keys_button_show(bool show);
void keys_button_set(bool on);
// The Keys button's place in window points (lane C12; the host decides it clear of the menu's
// art: host.cpp keys_rect). Narrower than the full capsule, it shows its symbol alone.
void keys_button_place(Rect r);
// A short vibration that confirms a touch gesture (lane A2): Haptic::hold when a held finger becomes a hold (a right
// click, or the pointer armed for one), Haptic::button for a touch control's button. iOS: UIImpactFeedbackGenerator;
// Android: the activity's view (performHapticFeedback, which follows the system's touch feedback setting). Nothing
// where there is no such motor (the Mac, Windows, Linux).
enum class Haptic { hold, button };
void haptic(Haptic kind);
// A window point (points) lies on one of the toolbar's controls (the "…" button, a shown
// item, the Skip or Keys button): a finger that lands there is the control's, never the game's
// (lane C8). False where there is no system toolbar.
bool toolbar_hit(double x, double y);
// Tests (iOS): RA2_NATIVE_TOOLBAR_TAPS="<ms>:<item>[;<ms>:<item>...]" sends the toolbar's
// own button actions that many milliseconds after the toolbar is made (item -1 is the
// "..." button, -2 the Skip button, -3 the Keys button, 0.. the items; a hidden control's
// tap does nothing), the path a tap's touch-up takes, for Simulator runs
// without the Simulator's pointer. Started by toolbar_create.

// iOS: the app is active (UIApplication applicationState, read on the main thread),
// so the host can tell a lifecycle pause whose end SDL never reported (Scout1274).
// macOS: false (the window focus events are the only report there).
bool app_active();
// iOS background execution (lane C22): asks the system for time to go on after the app has
// gone to the background (UIApplication beginBackgroundTaskWithName:expirationHandler:);
// background_task_expired() turns true when the system's expiration handler has run (the time is
// up: the app is about to be suspended), background_time_remaining() is the system's estimate in
// seconds (negative when unknown). background_task_end() gives the time back. Elsewhere: begin
// answers false, the others nothing.
bool background_task_begin(const char *name);
void background_task_end();
bool background_task_expired();
double background_time_remaining();
// The device's memory footprint and thermal state, for the log (iOS: phys_footprint,
// NSProcessInfo.thermalState); empty elsewhere.
std::string device_report();
// Excludes a file or folder from device backups (iOS: the imported game files,
// which the user can import again). Nothing elsewhere.
void exclude_from_backup(const char *path);

}  // namespace hostos
