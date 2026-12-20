// SPDX-License-Identifier: GPL-3.0-or-later
// Enhancements (native additions, not in the original; the Outpost 2 port's model,
// docs/HANDOFF.md "ENHANCEMENTS MENU MODEL"). Every setting is off by default: with
// the defaults (and with the ORIGINAL preset) the app looks and behaves as before (iOS: Pinch zoom
// starts on, default_value below)
// (tests/enhancements_frames.py proves the frames identical). Settings live in the
// native app's own settings file (main.cpp, key=value lines beside RA2.INI's folder),
// never in RA2.INI; RA2_NATIVE_ENHANCEMENTS="key=value,..." sets them for one run
// (tests; not saved). The page itself is a native dialog reached from the shell
// Options dialog (link/native_enhancements.cpp; port/src/native_dialogs.cpp).
//
// Rows appear only when something backs them: map zoom and interface size come with
// their own work item, not as dead controls.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <map>
#include <vector>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

void ra2_host_set_picture_scaling(int mode);
void ra2_host_set_vsync(bool on);
void ra2_host_set_menu_fill(int mode);
void ra2_host_set_fullscreen(bool on);
bool ra2_host_is_fullscreen();
bool ra2_host_touch();
void ra2_host_set_touch_hold(int ms);
void ra2_host_set_touch_oneshot(bool on);

// The host's fullscreen shortcut (host.cpp): Alt+Return on Windows, the Command key's on the Mac.
// Linux (lane L7) names Alt+Return too: host.cpp takes it everywhere, and the desktop keeps the
// Super key (SDL's GUI modifier, the Command key's place) for itself.
#if defined(_WIN32) || defined(__linux__)
#define RA2_FULLSCREEN_KEYS "Alt+Return"
#else
#define RA2_FULLSCREEN_KEYS "Cmd+Return or Cmd+F"
#endif

namespace {

struct Row {
    const char *key;
    const char *label;
    const char *help;
    std::vector<std::string> values;   // the first is the default (the original look)
    std::vector<std::string> names;    // shown on the page
    bool preset;                       // set by the presets (fullscreen is a choice they leave alone)
};

const std::vector<Row> &rows()
{
    static const std::vector<Row> r = {
        {"fullscreen", "Fullscreen", "Fill the screen (also " RA2_FULLSCREEN_KEYS ").",
         {"off", "on"}, {"Off", "On"}, false},
        {"vsync", "Vertical sync", "Draw in step with the display to avoid tearing.",
         {"off", "on"}, {"Off", "On"}, true},
        {"uisize", "Game interface size", "The sidebar in play, larger than the map. From the next game.",
         {"1", "1.25", "1.5", "2"}, {"1x", "1.25x", "1.5x", "2x"}, true},
        {"mapzoom", "Map zoom", "The map in play shown larger. From the next game. Below 1x: the zoom row.",
         {"1", "1.25", "1.5", "2"}, {"1x", "1.25x", "1.5x", "2x"}, true},
        {"scaling", "Picture scaling", "Sharp keeps pixel edges, Nearest is blocky, Smooth softens.",
         {"sharp", "nearest", "smooth"}, {"Sharp", "Nearest", "Smooth"}, true},
        // Lane C12 (from the C11 prototype; the user's "no black bars"): in the menus the
        // 800x600 panel is centred and the rest of the screen is black on a wider or taller
        // screen; Blurred backdrop fills it with the panel itself, enlarged, blurred and
        // darkened (host.cpp fill_menu_bands). Menus only: play and movies draw as before.
        // Lane Y11b (user decision 2026-11-17): Scale to fit shows the 800x600 menu panel as large as
        // the screen holds, keeping its aspect (host.cpp update_layout), in both games.
        {"menufill", "Menu fill", "Menus on large screens: the bands show the menu blurred, or the menu is scaled to fit.",
         {"off", "backdrop", "fit"}, {"Off", "Blurred backdrop", "Scale to fit"}, true},
        // Lane A3 (user, 2026-12-17, a Mi 9: the in-game menus' buttons hard to tap on a phone): Larger lays the
        // menus in play out at 640x480 (the art's smallest layout, BKGDSM) and shows them as large as the screen holds,
        // so their buttons are a quarter larger; play keeps its resolution (ra2/glue/zoom_native.inc dialog_box,
        // yr/glue/yr_map_zoom.cpp Yr_Dialog_Screen, host.cpp update_layout). On by default on touch screens (default_value).
        {"menusize", "In-game menu size", "The menus during play: Larger lays them out smaller and fills the screen's height, for bigger buttons.",
         {"original", "large"}, {"Original", "Larger"}, true},
        // Lane A3 (user, 2026-12-18, the Mi 9: the sidebar's tabs, Repair and Sell about 3 mm even at 1.5x): Button
        // strip, large buttons beside the game's sidebar for its tabs, Repair, Sell, Power and paging (host.cpp
        // strip_rect; the games' ra2_native_sidebar_state and _command); Native touch (2026-12-19), a sidebar and
        // command bar of our own (host.cpp layout_native). Native touch by default on a touch phone (default_value).
        // Touch screens only (touch_only).
        {"phonebar", "Phone sidebar", "On a phone: large buttons beside the game's sidebar, or Native touch, a sidebar and command bar made for touch.",
         {"off", "strip", "native"}, {"Off", "Button strip", "Native touch"}, true},
        // Lane A3 (the user 2026-12-19, "more modern"): Native touch's panels solid graphite, or glass (the command bar
        // over the map see-through). host.cpp nt::style.
        {"nativestyle", "Native touch style", "With Phone sidebar on Native touch: its panels solid graphite, or glass (the bar over the map see-through).",
         {"solid", "glass"}, {"Solid", "Glass"}, true},
        // Lane C16 (user, 2026-11-14): Shift with a click on a build icon in the sidebar queues
        // five of it, Shift with a right click removes five (link/native_queue_five.cpp). Only
        // the clicks' own events repeat: the game's production events, so no simulation change.
        {"queuefive", "Queue five with Shift", "Shift-click a build icon: five of it; Shift-right-click: five fewer.",
         {"off", "on"}, {"Off", "On"}, true},
        // Lane C16 (user, 2026-11-14): Modern: left click selects, right click orders
        // (link/native_modern_controls.cpp). Only local input decisions change: the orders are
        // the original's events. The Enhanced preset leaves it alone (a change of habit, not a look).
        {"controls", "Controls", "Modern: left click selects, right click orders, right drag scrolls.",
         {"classic", "modern"}, {"Classic", "Modern"}, true},
        // Touch only (issue 15, a tester on the iPhone Duo): shown on a touch host (touch_only), each off by
        // default and in the Original preset. Clear selection after order: a tap that orders the selection
        // leaves nothing selected, so the next tap selects afresh (ra2/glue/controls_native.inc,
        // yr/glue/yr_enhancements.cpp). Long press time: the touch hold (platform/sdl/touch.cpp).
        {"tapclear", "Clear selection after order", "After a tap orders the selection (move, attack, enter), it is unselected.",
         {"off", "on"}, {"Off", "On"}, true},
        {"holdtime", "Long press time", "How long a finger is held for the selection box, a right click or a cameo's.",
         {"400", "300", "250", "200"}, {"400 ms", "300 ms", "250 ms", "200 ms"}, true},
        // One-shot orders (PR 11 review): the toolbar's Fire, Move and A-Move turn off after one touch on the
        // map (platform/sdl/host.cpp release_modes). Off by default (the owner, 2026-12-19: every row's default is
        // the original behaviour) and in the Original preset, so they stay on until tapped again, as the original
        // toggles did. Add is never one-shot: it stays on so several units can be added one tap at a time.
        {"oneshot", "One-shot orders", "Fire, Move and A-Move turn off after one tap on the map. Add stays on.",
         {"off", "on"}, {"Off", "On"}, true},
        // Lane C16 (user, 2026-11-14): voxel vehicles and their shadows drawn at 2x the picture's
        // resolution (link/native_hd_vehicles.cpp); the game's own drawing is unchanged.
        // Lane C16 (user, 2026-11-14): the map zoom follows the wheel and a trackpad pinch (Mac,
        // Windows) or a two-finger pinch (touch) in play; Map zoom above is the zoom a game starts at.
        {"zoomgestures", "Trackpad and wheel zoom", "The wheel or a trackpad pinch over the map zooms it in play, 0.5x to 3x (Map zoom is where it starts).",
         {"off", "on"}, {"Off", "On"}, true},
        // Lane C17 (user, 2026-11-15): 3x as well, aircraft and voxel building parts with them; at 3x
        // a game whose 3x work runs over the frame budget drops to 2x (the Enhanced preset keeps 2x).
        {"hdvehicles", "HD vehicles", "Vehicles, aircraft and voxel building parts at two or three times the detail. From the next game.",
         {"off", "2", "3"}, {"Off", "2x", "3x"}, true},
        // Bug fixes (the owner's review of PR 39, 2026-12-19): fixes of the original games' own bugs that
        // change how they behave (not crash fixes, which are always on). Off by default (the original
        // behaviour) and in the Original preset; the Enhanced preset turns it on. First row: the skirmish status line keeps typing while a drop
        // list is open (ra2/fixups.json, yr/fixups.json: src/ownrdraw.cpp, ra2_enh_bug_fixes).
        {"bugfixes", "Bug fixes", "Fixes of the original's own bugs, such as the skirmish status line that stops typing.",
         {"off", "on"}, {"Off", "On"}, true},
    };
    return r;
}

const std::map<std::string, std::string> &preset_values(bool enhanced)
{
    static const std::map<std::string, std::string> original = {{"vsync", "off"}, {"scaling", "sharp"}, {"uisize", "1"}, {"mapzoom", "1"},
                                                                         {"menufill", "off"}, {"queuefive", "off"},
                                                                         {"controls", "classic"}, {"hdvehicles", "off"},
                                                                         {"zoomgestures", "off"}, {"menusize", "original"},
                                                                         {"phonebar", "off"},
                                                                         {"tapclear", "off"}, {"holdtime", "400"}, {"oneshot", "off"},
                                                                         {"bugfixes", "off"}};
    static const std::map<std::string, std::string> better = {{"vsync", "on"}, {"scaling", "smooth"}, {"menufill", "backdrop"},
                                                                       {"queuefive", "on"}, {"hdvehicles", "2"}, {"bugfixes", "on"}};
    return enhanced ? better : original;
}

std::map<std::string, std::string> current, pending;
std::string (*store_get)(const char *key) = nullptr;
// Mods (lane C16, level 2): the last row, "Mod", lists None and the mod folders the app found
// (main.cpp: Mods/<name> in the app's folder and the game folder). The mod running is the one the
// game started with; a different one chosen is used from a fresh start (mod_switch: main.cpp saves
// it and starts the app again, or on iOS says it is used at the next start). Not a preset row.
std::vector<std::string> (*mod_list)() = nullptr;
void (*mod_switch)(const char *name) = nullptr;
std::string mod_running;
std::vector<std::string> mod_names;     // the row's values after None (taken when the page opens)
// Level 3 (lane C16): a mod's mod.ini names it on the row and describes it under the page.
bool (*mod_info)(const char *folder, std::string *name, std::string *description) = nullptr;
std::vector<std::string> mod_titles, mod_descriptions;   // beside mod_names
bool mod_restarts = true;               // the app starts again for a new mod (not on iOS: at the next start)
bool mod_row() { return mod_list != nullptr; }
void (*store_set)(const char *key, const char *value) = nullptr;
bool loaded = false;

const Row *find_row(const std::string &key)
{
    for (const Row &r : rows()) if (key == r.key) return &r;
    return nullptr;
}

// A setting's value before the player chooses one: the row's first value (the original look), except
// Pinch zoom on the iPhone/iPad app, which starts on (the user, 2026-11-24, via the owner: the played
// app is used with it on, and zooming the map out below 1x, to 0.5x, needs it: render scale 2,
// ra2/glue/zoom_native.inc). The Original preset still turns it off; the Mac and Windows keep off.
bool phone_sized = false;   // ra2_enh_phone_sized
const std::string &default_value(const Row &r)
{
#if defined(TARGET_OS_IOS) && TARGET_OS_IOS
    static const std::string on = "on";
    if (std::string(r.key) == "zoomgestures") return on;
#endif
    // Touch screens (lane A3, the user 2026-12-17: Android, iOS, any touch screen): the in-game menus larger, for
    // fingers (the Original preset turns it off; mouse-only desktops keep the original).
    static const std::string large = "large";
    if (std::string(r.key) == "menusize" && ra2_host_touch()) return large;
    // A phone (lane A3, the user's Mi 9): the Phone sidebar's button strip for the sidebar's small buttons; the sidebar
    // itself stays 1x, its cameos two across and six down at 600 rows (the user: "at least a 2x6"; 1.5x showed 2x2).
    static const std::string strip = "strip";
    if (std::string(r.key) == "phonebar" && phone_sized && ra2_host_touch()) return strip;
    return r.values[0];
}

bool valid(const Row &r, const std::string &v)
{
    for (const std::string &x : r.values) if (x == v) return true;
    return false;
}

void set_value(std::map<std::string, std::string> &s, const std::string &key, const std::string &value)
{
    if (key == "preset") {
        if (value == "original" || value == "enhanced")
            for (auto &kv : preset_values(value == "enhanced")) s[kv.first] = kv.second;
        return;
    }
    const Row *r = find_row(key);
    // The early Touch sidebar (a panel of the game's own sidebar pieces) became Native touch.
    if (key == "phonebar" && value == "panel") {
        s[key] = "native";
        return;
    }
    if (r && valid(*r, value)) s[key] = value;
}

void apply()
{
    const std::string &scaling = current["scaling"];
    ra2_host_set_picture_scaling(scaling == "nearest" ? 1 : scaling == "smooth" ? 2 : 0);
    ra2_host_set_vsync(current["vsync"] == "on");
    ra2_host_set_menu_fill(current["menufill"] == "backdrop" ? 1 : current["menufill"] == "fit" ? 2 : 0);
    ra2_host_set_touch_hold(atoi(current["holdtime"].c_str()));
    ra2_host_set_touch_oneshot(current["oneshot"] == "on");
}

void load()
{
    if (loaded) return;
    loaded = true;
    for (const Row &r : rows()) current[r.key] = default_value(r);
    if (store_get)
        for (const Row &r : rows())
            if (r.preset) set_value(current, r.key, store_get((std::string("enh_") + r.key).c_str()));
    if (const char *env = getenv("RA2_NATIVE_ENHANCEMENTS")) {    // tests: one run, not saved
        std::string s = env;
        size_t at = 0;
        while (at <= s.size()) {
            size_t end = s.find(',', at);
            if (end == std::string::npos) end = s.size();
            std::string item = s.substr(at, end - at);
            size_t eq = item.find('=');
            if (eq != std::string::npos) set_value(current, item.substr(0, eq), item.substr(eq + 1));
            at = end + 1;
        }
        store_set = nullptr;
    }
    fprintf(stderr, "enhancements: vsync %s, scaling %s, interface %sx, map zoom %sx, menu fill %s, queue five %s, controls %s, hd vehicles %s, in-game menus %s\n",
            current["vsync"].c_str(), current["scaling"].c_str(), current["uisize"].c_str(), current["mapzoom"].c_str(),
            current["menufill"].c_str(), current["queuefive"].c_str(), current["controls"].c_str(), current["hdvehicles"].c_str(),
            current["menusize"].c_str());
    fprintf(stderr, "enhancements: touch settings: one-shot orders %s, clear selection after order %s, long press %s ms, phone sidebar %s\n",
            current["oneshot"].c_str(), current["tapclear"].c_str(), current["holdtime"].c_str(), current["phonebar"].c_str());
    fprintf(stderr, "enhancements: bug fixes %s\n", current["bugfixes"].c_str());
}

bool automatic(const Row &r) { return std::string(r.key) == "fullscreen" && ra2_host_touch(); }

// The rows a touch screen alone uses (issue 15): shown on a touch host only. A touch host leaves
// Fullscreen off the page instead (it follows the display there: Automatic), so the page's rows fit.
bool touch_only(const Row &r)
{
    std::string key = r.key;
    return key == "tapclear" || key == "holdtime" || key == "oneshot" || key == "phonebar" || key == "nativestyle";
}
// The rows the page shows, in order (the page's row i is shown()[i]; the Mod row follows them).
const std::vector<const Row *> &shown()
{
    static std::vector<const Row *> list;
    list.clear();
    bool touch = ra2_host_touch();
    for (const Row &r : rows()) {
        if (touch_only(r) && !touch) continue;
        if (touch && std::string(r.key) == "fullscreen") continue;
        list.push_back(&r);
    }
    return list;
}
const Row &row_at(int i) { return *shown()[i]; }

// The rows that name an input name the input of the platform the page runs on (user report,
// 2026-11-16: the page spoke of gestures on the Mac and Windows): a touch screen's taps and
// pinches (iOS; RA2_NATIVE_TOUCH_UI on the Mac), the Mac's trackpad and mouse, Windows' mouse.
// The table above holds the Mac's words. Linux (lane L7) takes the Mac's: SDL turns a Wayland or
// X11 (XInput2) trackpad pinch into SDL_EVENT_PINCH_UPDATE as it does the Mac's.
enum class Input { touch, mac, windows };
Input platform_input()
{
    if (ra2_host_touch()) return Input::touch;
#if defined(_WIN32)
    return Input::windows;
#else
    return Input::mac;
#endif
}
const char *platform_label(const Row &r)
{
    if (std::string(r.key) == "zoomgestures") {
        switch (platform_input()) {
        case Input::touch: return "Pinch zoom";
        case Input::windows: return "Wheel zoom";
        case Input::mac: return "Trackpad and wheel zoom";
        }
    }
    return r.label;
}
const char *platform_help(const Row &r)
{
    std::string key = r.key;
    Input in = platform_input();
    if (key == "zoomgestures")
        // Lane P102 (a player asked for zooming out below 1x, which this row gives): the range said.
        return in == Input::touch ? "Two fingers pinching over the map zoom it in play, 0.5x to 3x (Map zoom is where it starts)."
             : in == Input::windows ? "The mouse wheel over the map zooms it in play, 0.5x to 3x (Map zoom is where it starts)."
             : "The wheel or a trackpad pinch over the map zooms it in play, 0.5x to 3x (Map zoom is where it starts).";
    if (in == Input::touch && key == "controls")
        return "Modern: a tap selects, a two-finger tap or a held tap orders, a swipe scrolls.";
    if (in == Input::touch && key == "queuefive")
        return "With the toolbar's Add on, a tap on a build icon queues five, a held tap removes five.";
    return r.help;
}

std::string value_of(const std::map<std::string, std::string> &s, const Row &r)
{
    if (std::string(r.key) == "fullscreen") {
        auto it = s.find("fullscreen");
        return it == s.end() ? (ra2_host_is_fullscreen() ? "on" : "off") : it->second;
    }
    auto it = s.find(r.key);
    return it == s.end() ? default_value(r) : it->second;
}

std::string preset_of(const std::map<std::string, std::string> &s)
{
    for (int e = 0; e < 2; ++e) {
        bool all = true;
        for (auto &kv : preset_values(e == 1)) {
            // A mouse host's page has no touch rows: they do not decide its preset (One-shot orders
            // starts on, and the Original preset turns it off).
            const Row *r = find_row(kv.first);
            if (r && touch_only(*r) && !ra2_host_touch()) continue;
            auto it = s.find(kv.first);
            if (it == s.end() || it->second != kv.second) all = false;
        }
        if (all) return e ? "Enhanced" : "Original";
    }
    return "Custom";
}

}  // namespace

// The app's start (main.cpp, before the game's resolution is picked): a phone-sized screen. Its defaults change
// for the rows the player has not set (lane A3: Game interface size 1.5x on a touch phone).
extern "C" void ra2_enh_phone_sized(int phone)
{
    load();
    phone_sized = phone != 0;
    if (!phone_sized || !ra2_host_touch() || getenv("RA2_NATIVE_ENHANCEMENTS")) return;
    for (const char *key : {"phonebar"}) {
        if (store_get && !store_get((std::string("enh_") + key).c_str()).empty()) continue;
        for (const Row &r : rows())
            if (std::string(r.key) == key) current[key] = default_value(r);
        fprintf(stderr, "enhancements: a phone: %s %s (not set by the player)\n", key, current[key].c_str());
    }
}
// The Phone sidebar (lane A3, host.cpp): 0 off, 1 the button strip, 3 Native touch.
extern "C" int ra2_enh_phone_bar(void)
{
    load();
    return current["phonebar"] == "strip" ? 1 : current["phonebar"] == "native" ? 3 : 0;
}
// Native touch's sidebar width in points (lane A3, host.cpp layout_native; main.cpp narrows the game by it): 0 without.
extern "C" int ra2_enh_panel_points(void) { return ra2_enh_phone_bar() == 3 ? 172 : 0; }
// Native touch's style (host.cpp nt::style): 0 solid, 1 glass.
extern "C" int ra2_enh_native_style(void)
{
    load();
    return current["nativestyle"] == "glass" ? 1 : 0;
}
// Native touch's command bar height in points (host.cpp layout_native_bar; main.cpp leaves the map that much less tall).
// Glass (Native touch style): the bar lies over the map, which keeps the whole height.
extern "C" int ra2_enh_bar_points(void) { return ra2_enh_phone_bar() == 3 && current["nativestyle"] != "glass" ? 40 : 0; }
// Native touch (lane A3, the user 2026-12-19: "the menu ... as close to original as possible, just the changes to make
// it more touch friendly"): the original sidebar in its own order, larger, in the panel (host.cpp layout_native). The
// cameo rows the panel shows (host.cpp, 0 for the game's own count): both games' SidebarClass::Max_Visible keep to it
// (yr/fixups.json, ra2/fixups.json), so the strip scrolls through every cameo with the rows shown.
int native_cameo_rows = 0;
extern "C" int ra2_enh_cameo_rows_cap(void) { return ra2_enh_phone_bar() == 3 ? native_cameo_rows : 0; }
extern "C" void ra2_enh_set_cameo_rows(int rows)
{
    if (rows != native_cameo_rows) fprintf(stderr, "enhancements: native touch sidebar: %d cameo rows\n", rows);
    native_cameo_rows = rows;
}

// Where the app keeps its settings (main.cpp, app mode); without it nothing is saved.
void ra2_enhancements_store(std::string (*get)(const char *), void (*set)(const char *, const char *))
{
    store_get = get;
    store_set = set;
}
// At the host's start (create_window): the saved (or RA2_NATIVE_ENHANCEMENTS) settings.
void ra2_enhancements_start()
{
    load();
    apply();
}

// Mods (lane C16): the folders to list, the mod the game runs ("" for none) and what a different
// choice does (main.cpp).
void ra2_enhancements_mods(std::vector<std::string> (*list)(), const char *running, void (*switch_to)(const char *),
                           bool restarts)
{
    mod_restarts = restarts;
    mod_list = list;
    mod_running = running ? running : "";
    mod_switch = switch_to;
}

void ra2_enhancements_mod_info(bool (*info)(const char *folder, std::string *name, std::string *description))
{
    mod_info = info;
}

// The page (link/native_enhancements.cpp) works on a pending copy: the dropdowns and the
// presets edit it, ACCEPT applies and saves it, CANCEL drops it.
extern "C" {
int ra2_enh_rows(void) { return (int)shown().size() + (mod_row() ? 1 : 0); }
static bool is_mod_row(int i) { return mod_row() && i == (int)shown().size(); }
const char *ra2_enh_label(int i)
{
    if (is_mod_row(i)) return "Mod";
    return i >= 0 && i < (int)shown().size() ? platform_label(row_at(i)) : "";
}
const char *ra2_enh_help(int i)
{
    if (is_mod_row(i)) {
        static std::string text;
        for (size_t k = 0; k < mod_names.size(); ++k)
            if (mod_names[k] == pending["mod"] && !mod_descriptions[k].empty()) return (text = mod_descriptions[k]).c_str();
    }
    if (is_mod_row(i))
        return mod_names.empty() ? (mod_restarts ? "No mods: put a mod's folder in a Mods folder. Restarts the game."
                                                 : "No mods: put a mod's folder in a Mods folder. From the next start.")
                                 : (mod_restarts ? "Game files from a folder in Mods; saves kept per mod. Restarts the game."
                                                 : "Game files from a folder in Mods; saves kept per mod. From the next start.");
    if (i < 0 || i >= ra2_enh_rows())
        return "Native additions, not in the original. Each is off in the Original preset.";
    if (automatic(row_at(i))) return "Fullscreen follows the display here.";
    return platform_help(row_at(i));
}
int ra2_enh_automatic(int i) { return i >= 0 && i < (int)shown().size() && automatic(row_at(i)); }
const char *ra2_enh_preset(void)
{
    static std::string text;
    return (text = "Preset: " + preset_of(pending)).c_str();
}
void ra2_enh_begin(void)
{
    load();
    pending = current;
    pending["fullscreen"] = ra2_host_is_fullscreen() ? "on" : "off";
    if (mod_row()) {
        mod_names = mod_list();
        // The mod running stays listed even when its folder has gone.
        bool listed = mod_running.empty();
        for (const std::string &n : mod_names) listed = listed || n == mod_running;
        if (!listed) mod_names.insert(mod_names.begin(), mod_running);
        mod_titles.assign(mod_names.size(), std::string());
        mod_descriptions.assign(mod_names.size(), std::string());
        for (size_t k = 0; k < mod_names.size(); ++k) {
            std::string name, description;
            if (mod_info) mod_info(mod_names[k].c_str(), &name, &description);
            mod_titles[k] = name.empty() ? mod_names[k] : name;
            mod_descriptions[k] = description;
        }
        std::string names = "None";
        for (const std::string &t : mod_titles) names += ", " + t;
        fprintf(stderr, "enhancements: Mod row: %s\n", names.c_str());
        pending["mod"] = mod_running;
    }
}
// Each row's dropdown (link/native_enhancements.cpp): its values' names, the one chosen,
// and a choice. An Automatic row has its one name and takes no choice.
int ra2_enh_value_count(int i)
{
    if (is_mod_row(i)) return 1 + (int)mod_names.size();
    if (i < 0 || i >= ra2_enh_rows()) return 0;
    return automatic(row_at(i)) ? 1 : (int)row_at(i).values.size();
}
const char *ra2_enh_value_name(int i, int k)
{
    if (is_mod_row(i)) return k <= 0 ? "None" : k <= (int)mod_titles.size() ? mod_titles[k - 1].c_str() : "";
    if (i < 0 || i >= ra2_enh_rows() || k < 0 || k >= ra2_enh_value_count(i)) return "";
    if (automatic(row_at(i))) return "Automatic";
    return row_at(i).names[k].c_str();
}
int ra2_enh_value_index(int i)
{
    if (is_mod_row(i)) {
        for (size_t k = 0; k < mod_names.size(); ++k) if (mod_names[k] == pending["mod"]) return (int)k + 1;
        return 0;
    }
    if (i < 0 || i >= ra2_enh_rows() || automatic(row_at(i))) return 0;
    const Row &r = row_at(i);
    std::string v = value_of(pending, r);
    for (size_t k = 0; k < r.values.size(); ++k) if (r.values[k] == v) return (int)k;
    return 0;
}
void ra2_enh_set_value(int i, int k)
{
    if (is_mod_row(i)) {
        if (k >= 0 && k <= (int)mod_names.size()) pending["mod"] = k == 0 ? "" : mod_names[k - 1];
        return;
    }
    if (i < 0 || i >= ra2_enh_rows() || automatic(row_at(i))) return;
    const Row &r = row_at(i);
    if (k >= 0 && k < (int)r.values.size()) pending[r.key] = r.values[k];
}
void ra2_enh_set_preset(int enhanced) { set_value(pending, "preset", enhanced ? "enhanced" : "original"); }
void ra2_enh_accept(void)
{
    bool full = pending["fullscreen"] == "on";
    pending.erase("fullscreen");
    std::string mod = pending["mod"];
    pending.erase("mod");
    current = pending;
    apply();
    if (!ra2_host_touch() && full != ra2_host_is_fullscreen()) ra2_host_set_fullscreen(full);
    if (store_set)
        for (const Row &r : rows())
            if (r.preset) store_set((std::string("enh_") + r.key).c_str(), current[r.key].c_str());
    fprintf(stderr, "enhancements: accepted vsync %s, scaling %s, interface %sx, map zoom %sx, menu fill %s, queue five %s, controls %s, fullscreen %s\n",
            current["vsync"].c_str(), current["scaling"].c_str(), current["uisize"].c_str(), current["mapzoom"].c_str(),
            current["menufill"].c_str(), current["queuefive"].c_str(), current["controls"].c_str(), full ? "on" : "off");
    // Its own prefix: tests read the last line starting "enhancements: accepted" (yr/tests/yr_controls.py).
    fprintf(stderr, "enhancements: touch settings: accepted one-shot orders %s, clear selection after order %s, long press %s ms\n",
            current["oneshot"].c_str(), current["tapclear"].c_str(), current["holdtime"].c_str());
    if (mod_row() && mod != mod_running) {
        fprintf(stderr, "enhancements: mod %s chosen (running %s)\n", mod.empty() ? "none" : mod.c_str(),
                mod_running.empty() ? "none" : mod_running.c_str());
        if (mod_switch) mod_switch(mod.c_str());
    }
}
// Bug fixes (PR 39 review): the original games' own bugs, fixed where a fixup asks (src/ownrdraw.cpp's
// WM_TIMER). Off by default and in the Original preset; on in the Enhanced preset.
int ra2_enh_bug_fixes(void)
{
    load();
    return current["bugfixes"] == "on";
}
// Queue five with Shift (lane C16): the game's sidebar asks at each production click
// (link/native_queue_five.cpp). Off by default and in the Original preset.
int ra2_enh_queue_five(void)
{
    load();
    return current["queuefive"] == "on";
}
// Controls: Classic / Modern (lane C16): the map's and the radar's mouse clicks ask at each
// click (link/native_modern_controls.cpp). Classic by default and in the Original preset.
int ra2_enh_modern_controls(void)
{
    load();
    return current["controls"] == "modern";
}
// Clear selection after order (issue 15; touch only): the map's left release asks at each touch tap
// (ra2/glue/controls_native.inc, yr/glue/yr_enhancements.cpp). Off by default and in the Original preset.
int ra2_enh_tap_clear(void)
{
    load();
    return current["tapclear"] == "on";
}
// HD vehicles (lane C16): 0 off, 2 for 2x; a game takes it when it starts or loads
// (link/native_hd_vehicles.cpp).
// Zoom gestures (lane C16): the host's wheel, trackpad pinch and two-finger pinch zoom the map in play.
int ra2_enh_zoom_gestures(void)
{
    load();
    return current["zoomgestures"] == "on";
}
// The render scale (Zoom gestures' zoom out below 1x, the game's screen twice the window's): not with Native touch
// (Phone sidebar), whose layout takes the game's screen at the window's size (host.cpp update_layout;
// the user's iPhone 2026-12-19: Native touch showed nothing with Zoom gestures on). Pinching in still zooms.
extern "C" int ra2_enh_render_scale_on(void)
{
    load();
    return ra2_enh_zoom_gestures() && ra2_enh_panel_points() == 0;
}
int ra2_enh_hd_vehicles(void)
{
    load();
    return current["hdvehicles"] == "3" ? 3 : current["hdvehicles"] == "2" ? 2 : 0;
}
}

// ---- Game interface size (v2 part 1, C3): the sidebar larger than the map ------------
// The game draws the sidebar on its own surface (Allocate_Surfaces' callers, the sidebar
// layout 0x006F4C90). Natively that surface may be shorter than the screen (native
// fixups ask ra2_enh_sidebar_height), and the host shows the sidebar column that many
// times larger than the picture's base scale (host.cpp, the split layout), so it fills the
// height again. The map's own scale is the separate Map zoom below (v2 part 2): the two
// are independent, each relative to the picture's base scale.
namespace {
constexpr int kSidebarMinHeight = 360;     // three cameo rows below the radar and tabs (tried at 384: plays)
int sidebar_for = 0, sidebar_rows = 0;     // the last screen height asked about and the answer
}
// Whether the sidebar's bottom buttons (the two cameo scroll buttons, 27 rows tall) lie inside
// a sidebar this many rows tall. SidebarClass::Unknown_0067B910 (0x0067B910) gives the cameo
// strips the rows below y 158 less the bottom piece (18 rows, 26 in the other side's art) and
// 76 more, in whole cameo rows of 50, and puts the scroll buttons 0xEA below that (C7: at
// 1.5x they once sat at y 734 of a 512-row sidebar, and the native layout now takes the
// sidebar's height: link/native_map_zoom.cpp Native_Sidebar_Bottom). Some heights leave the
// buttons up to 9 rows past the bottom (the original's own 960-row screen among them); the
// interface sizes avoid those.
extern "C" int ra2_enh_sidebar_buttons_inside(int rows)
{
    for (int piece : {18, 26}) {
        int strips = (rows - 158 - piece - 76) / 50 * 50;
        if (strips + 0xEA + 27 > rows) return 0;
    }
    return 1;
}
// The render scale (lane C16, zooming out below 1x): with Zoom gestures on, the game's screen in
// play is this many times the window's (link/native_map_zoom.cpp Native_Render_Size, taken when the
// game sets its display mode): the map column and its height less the command bar, so the map can show
// more than the window at the art's own pixels. The sidebar and the command bar are shown this many
// times larger (with the interface size), the menus and dialogs are shown from the screen's centre at
// the window's scale (host.cpp). 1 without it (the original's screen).
namespace {
int render_scale = 1;
constexpr int kCommandBar = 32;    // the command bar's rows below the tactical area (1024x768: 856x736)
}
extern "C" void ra2_enh_set_render_scale(int scale) { render_scale = scale > 1 ? scale : 1; }
extern "C" int ra2_enh_render_scale(void) { return render_scale; }
// The in-play dialogs laid out at the window's size at the screen's top left (lane C16,
// link/native_map_zoom.cpp Native_Dialog_Screen).
int dialog_screen = 0;
extern "C" void ra2_enh_set_dialog_screen(int on) { dialog_screen = on; }
extern "C" int ra2_enh_dialog_screen(void) { return dialog_screen; }
// The in-play dialogs' box (lane P100, user report 2026-12-03 from the Mac: the in-game menu at a widescreen mode had its
// backdrop at the screen's top left and its column at the right edge, black between): the in-play dialogs' art (the
// backdrop, the column, the command bar's pieces) fits 1024x768, 800x600 and 640x480 exactly, so on a screen where they would stand apart the
// game lays them out at the largest of those the screen holds, at its top left (ra2/glue/zoom_native.inc RB_Dialog_Screen,
// yr/glue/yr_map_zoom.cpp Yr_Dialog_Screen), and the host shows that box centred (host.cpp update_layout), as the menus'
// 800x600. 0x0: no box (the dialogs fill the screen, as in the original at its own modes).
int dialog_box_w = 0, dialog_box_h = 0;
extern "C" void ra2_enh_set_dialog_box(int w, int h)
{
    dialog_box_w = w > 0 && h > 0 ? w : 0;
    dialog_box_h = w > 0 && h > 0 ? h : 0;
}
// In-game menu size (lane A3): the in-play dialogs at 640x480, shown as large as the window holds.
extern "C" int ra2_enh_large_dialogs(void)
{
    load();
    return current["menusize"] == "large" ? 1 : 0;
}
bool ra2_enh_dialog_box(int *w, int *h)
{
    *w = dialog_box_w;
    *h = dialog_box_h;
    return dialog_box_w > 0;
}
// The rows alone, nothing noted (lane P100: the Mac's widescreen asks it for every listed mode at each shell idle step,
// host.cpp widescreen_mode; through ra2_enh_sidebar_height that logged a line per mode per step, some 300,000 lines a
// minute in the menus, and left the noted height at the last listed mode's).
extern "C" int ra2_enh_sidebar_rows_for(int screen_height)
{
    load();
    double ratio = atof(current["uisize"].c_str());
    if (current["phonebar"] == "native") ratio = 1.0;   // Native touch shows the pieces larger itself (lane A3)
    int h = screen_height;
    if (render_scale > 1) {
        // The sidebar's rows shown render_scale (times the interface size) larger fill the map column's
        // height on the window: the tactical area and the command bar shown render_scale larger.
        ratio = (ratio > 1.0 ? ratio : 1.0) * render_scale;
        h = (int)((screen_height + kCommandBar * (render_scale - 1)) / ratio + 0.5) & ~1;
        if (h < kSidebarMinHeight) h = kSidebarMinHeight;
        while (h < screen_height && !ra2_enh_sidebar_buttons_inside(h)) h += 2;
        if (h > screen_height) h = screen_height;
    } else if (ratio > 1.0) {
        h = (int)(screen_height / ratio + 0.5) & ~1;
        if (h < kSidebarMinHeight) h = kSidebarMinHeight;
        while (h < screen_height && !ra2_enh_sidebar_buttons_inside(h)) h += 2;   // a few rows less enlarged
        if (h > screen_height) h = screen_height;
    }
    return h;
}
extern "C" int ra2_enh_sidebar_height(int screen_height)
{
    int h = ra2_enh_sidebar_rows_for(screen_height);
    if (h != sidebar_rows || screen_height != sidebar_for)
        fprintf(stderr, "enhancements: sidebar %d of %d screen rows (interface %sx)\n", h, screen_height, current["uisize"].c_str());
    sidebar_for = screen_height;
    sidebar_rows = h;
    return h;
}
// The host's question (host.cpp): for a picture this tall, is the sidebar column shorter
// than the screen, and by what ratio is it shown larger? False when it fills the height.
bool ra2_enh_sidebar_split(int picture_height, double *ratio)
{
    if (sidebar_for != picture_height || sidebar_rows <= 0 || sidebar_rows >= picture_height) return false;
    *ratio = (double)(picture_height + kCommandBar * (render_scale - 1)) / sidebar_rows;
    return true;
}

// ---- Map zoom (v2 part 2, C4): the map larger than the interface ------------------------
// The game's screen keeps its size (so every dialog, the menus and the sidebar work as in
// the original); only the tactical view is made smaller: Set_View_Dimensions 0x00498C80
// (native fixup) keeps the view rectangle divided by the zoom (link/native_enhancements.cpp
// Native_Map_View), and the host shows that smaller view over the whole map area, the zoom
// times larger (host.cpp, the zoom layout). The zoom a game uses is taken when it starts
// (Start_Scenario, a load); with 1x nothing changes.
namespace {
int view_rect[4] = {0, 0, 0, 0}, full_rect[4] = {0, 0, 0, 0};   // the view and the tactical rectangle it stands for
double show_rect[4] = {0, 0, 0, 0};    // the part of the view shown (continuous zoom: fractional; lane C16)
int show_generation = 0;               // counts the changes of view and shown part (the host's layout follows)
bool in_play = false;          // a game frame ran since the last scenario start or load, and the game goes on
bool loading = false;          // a scenario started or a game was loaded, and no game frame has run since (lane P100)
}
// The zoom for the game that starts now (the setting; 1 without one).
extern "C" double ra2_enh_map_zoom(void)
{
    load();
    double z = atof(current["mapzoom"].c_str());
    return z >= 1.0 && z <= 4.0 ? z : 1.0;
}
// The game's view rectangle as Set_View_Dimensions keeps it, and the tactical rectangle it
// was asked for (equal at 1x).
extern "C" void ra2_enh_map_view(int x, int y, int w, int h, int full_x, int full_y, int full_w, int full_h)
{
    int v[4] = {x, y, w, h}, f[4] = {full_x, full_y, full_w, full_h};
    if (memcmp(v, view_rect, sizeof v) || memcmp(f, full_rect, sizeof f))
        fprintf(stderr, "enhancements: map view %dx%d at %d,%d for %dx%d (map zoom %.2fx)\n", w, h, x, y, full_w, full_h,
                w > 0 ? (double)full_w / w : 1.0);
    if (memcmp(v, view_rect, sizeof v) || memcmp(f, full_rect, sizeof f)) ++show_generation;
    memcpy(view_rect, v, sizeof v);
    memcpy(full_rect, f, sizeof f);
}
// The part of the view the host shows (link/native_map_zoom.cpp; lane C16): game pixels, a fraction
// of a pixel in and the tactical rectangle divided by the zoom.
extern "C" void ra2_enh_map_show(double x, double y, double w, double h)
{
    double s[4] = {x, y, w, h};
    if (memcmp(s, show_rect, sizeof s)) ++show_generation;
    memcpy(show_rect, s, sizeof s);
}
int ra2_enh_map_generation() { return show_generation; }
// The host's question with the shown part (lane C16): is the map shown zoomed, and which part of
// the view (game pixels, fractional) stands for the tactical rectangle (full)?
bool ra2_enh_map_shown(int picture_width, int picture_height, double show[4], int full[4])
{
    if (!in_play || show_rect[2] <= 0 || show_rect[3] <= 0) return false;
    if (show_rect[2] >= full_rect[2] && show_rect[3] >= full_rect[3]) return false;
    if (full_rect[0] < 0 || full_rect[1] < 0 || full_rect[0] + full_rect[2] > picture_width || full_rect[1] + full_rect[3] > picture_height)
        return false;
    memcpy(show, show_rect, sizeof show_rect);
    memcpy(full, full_rect, sizeof full_rect);
    return true;
}
// The tactical rectangle (game pixels) of the game in play, zoomed or not: false before a game.
bool ra2_enh_tactical_rect(int full[4])
{
    if (!in_play || full_rect[2] <= 0) return false;
    memcpy(full, full_rect, sizeof full_rect);
    return true;
}
// In play (a game frame ran) or not (a scenario starting or loading: its loading screen
// and movies are shown whole).
extern "C" void ra2_enh_in_play(int on)
{
    in_play = on != 0;
    if (in_play) loading = false;
}
// A scenario starts or a game is loaded (lane P100, user report 2026-12-03: the loading screen ignored Menu fill's Scale
// to fit): its loading screen (LoadProgressManager, an 800x600 picture centred on the screen as the menus' panel) is
// shown as the menus are until the game's first frame (host.cpp menu_like).
extern "C" void ra2_enh_loading(void) { loading = true; }
bool ra2_enh_loading_shown() { return loading && !in_play; }
// The host's question (the touch controls, lane C10; the split layout, C11): has a game frame
// run since the last scenario start or load, and is the game still on? Cleared when Main_Loop
// reports the game over (the score screen, the next mission's movies and the menus).
bool ra2_enh_game_in_play() { return in_play; }
// The host's question: is the map shown zoomed now, for a picture this size? view and full
// get the two rectangles (game pixels).
bool ra2_enh_map_zoomed(int picture_width, int picture_height, int view[4], int full[4])
{
    if (!in_play || view_rect[2] <= 0 || view_rect[3] <= 0) return false;
    if (view_rect[2] >= full_rect[2] && view_rect[3] >= full_rect[3]) return false;
    if (full_rect[0] < 0 || full_rect[1] < 0 || full_rect[0] + full_rect[2] > picture_width || full_rect[1] + full_rect[3] > picture_height)
        return false;
    memcpy(view, view_rect, sizeof view_rect);
    memcpy(full, full_rect, sizeof full_rect);
    return true;
}
