// SPDX-License-Identifier: GPL-3.0-or-later
// Enhancements (native additions, not in the original; the Outpost 2 port's model,
// docs/HANDOFF.md "ENHANCEMENTS MENU MODEL"). Every setting is off by default: with
// the defaults (and with the ORIGINAL preset) the app looks and behaves as before (iOS: Pinch zoom
// starts on, default_value below; a phone or tablet's first start takes the BALANCED preset, load below)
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
#include <algorithm>
#include <chrono>
#include <strings.h>
#include "mod_settings.hpp"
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
        // The user, 2026-12-20 ("modern devices have that scaling so while its a large screen not all elements should
        // scale like that"): on a large screen the game sized as the system sizes its apps, its lines the screen's
        // points (the iPad mini's 756: 768 lines, everything the game draws at the size of the system's own), or
        // every pixel (1512 lines: more of the map, every piece half that size). Phones already take 720 lines or more.
        // main.cpp's pick; touch screens only (touch_only).
        {"screensize", "Screen size", "On a large screen: the game sized like the system's apps, or using every pixel (more map, smaller pieces). From the next start.",
         {"system", "pixels"}, {"Like the system", "Every pixel"}, true},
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
        // default and in the Original preset (One-shot orders, below, starts on). Clear selection after order: a tap that orders the selection
        // leaves nothing selected, so the next tap selects afresh (ra2/glue/controls_native.inc,
        // yr/glue/yr_enhancements.cpp). Long press time: the touch hold (platform/sdl/touch.cpp).
        {"tapclear", "Clear selection after order", "After a tap orders the selection (move, attack, enter), it is unselected.",
         {"off", "on"}, {"Off", "On"}, true},
        {"holdtime", "Long press time", "How long a finger is held for the selection box, a right click or a cameo's.",
         {"400", "300", "250", "200"}, {"400 ms", "300 ms", "250 ms", "200 ms"}, true},
        // One-shot orders (PR 11 review): the toolbar's Fire, Move and A-Move turn off after one touch on the
        // map (platform/sdl/host.cpp release_modes). On by default (the first value); the Original preset turns
        // it off, so they stay on until tapped again, as the original toggles did. Add is never one-shot: it
        // stays on so several units can be added one tap at a time.
        {"oneshot", "One-shot orders", "Fire, Move and A-Move turn off after one tap on the map. Add stays on.",
         {"on", "off"}, {"On", "Off"}, true},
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
    };
    return r;
}

// The presets (the page's buttons, in their order): Original (the original look), Balanced (the smoother
// look without HD vehicles, whose work is most of a frame's on a phone; on a touch screen also the larger
// in-game menus, pinch zoom and Native touch) and Enhanced. A preset sets only the keys it names; the page's "Preset:" line names the first
// whose keys all match.
enum Preset { kOriginal = 0, kBalanced = 1, kEnhanced = 2, kPresets = 3 };
const char *const kPresetKeys[kPresets] = {"original", "balanced", "enhanced"};
const char *const kPresetNames[kPresets] = {"Original", "Balanced", "Enhanced"};
const std::map<std::string, std::string> &preset_values(int preset)
{
    static const std::map<std::string, std::string> original = {{"vsync", "off"}, {"scaling", "sharp"}, {"uisize", "1"}, {"mapzoom", "1"},
                                                                         {"menufill", "off"}, {"queuefive", "off"},
                                                                         {"controls", "classic"}, {"hdvehicles", "off"},
                                                                         {"zoomgestures", "off"}, {"menusize", "original"},
                                                                         {"phonebar", "off"},
                                                                         {"tapclear", "off"}, {"holdtime", "400"}, {"oneshot", "off"}};
    static const std::map<std::string, std::string> better = {{"vsync", "on"}, {"scaling", "smooth"}, {"menufill", "backdrop"},
                                                                       {"queuefive", "on"}, {"hdvehicles", "2"}};
    // Balanced (the user 2026-12-20, "my ideal settings", from their iPhone): Enhanced's look without HD vehicles, the
    // original's Classic controls, one-shot orders and tap-clear off; on a touch screen also the larger in-game menus,
    // Zoom gestures and Native touch (solid). A mouse host keeps its original menus, wheel and sidebar.
    static const std::map<std::string, std::string> balanced = {{"vsync", "on"}, {"scaling", "smooth"}, {"uisize", "1"}, {"mapzoom", "1"},
                                                                         {"menufill", "backdrop"}, {"queuefive", "on"},
                                                                         {"controls", "classic"}, {"hdvehicles", "off"},
                                                                         {"tapclear", "off"}, {"holdtime", "400"}, {"oneshot", "off"}};
    static const std::map<std::string, std::string> balanced_touch = [] {
        std::map<std::string, std::string> m = balanced;
        m["menusize"] = "large";
        m["zoomgestures"] = "on";
        m["phonebar"] = "native";
        m["nativestyle"] = "solid";
        return m;
    }();
    return preset == kEnhanced ? better : preset == kBalanced ? (ra2_host_touch() ? balanced_touch : balanced) : original;
}

std::map<std::string, std::string> current, pending;
std::string (*store_get)(const char *key) = nullptr;
// Mods (lane C16): the last row, "Mod", lists None, the mod folders the app found (main.cpp: Mods/<name> in the
// app's folders and the game folder) and "Settings...", which opens the Mod settings page (the same page, filled with
// the mod, its Ares switch, its game mode and options, and the map packs; Add buttons where the app can copy a mod
// in). It is the app's one mod manager. The mod running is the one the game started with; a different mod, map pack
// list or Ares setting is used from a fresh start (the app starts again, or the game starts again in the same process
// at the main menu: iOS). A game mode is used from the next game. Not a preset row.
modsettings::Host mods_host;
std::string mods_notice;     // an Add's result on the Mod settings page (ra2_enhancements_mods_notice)
bool mods_on = false;
bool mod_row() { return mods_on; }
modsettings::Lists mods_found;                 // taken when the page opens (and after an Add)
std::vector<modsettings::Mod> mods_edit;       // the mods with their game modes and Ares as chosen on the page
std::vector<std::string> packs_edit;           // the packs on, as chosen
std::string mod_pending;                       // the mod chosen ("": none)
// The page shown (0: Enhancements, 1: Mod settings) and the Mod settings rows' view (more rows than fit are shown
// in views of kViewRows with a "More rows" row to change the view).
int page = 0;
int view = 0;
bool reopen = false;                           // the page's rows changed: the glue makes the page again
bool close_options = false;                    // the restart waits for the main menu: the Options dialog closes too
// The Mod settings page's rows at most (the template holds up to 16, port/src/native_dialogs.cpp; 14 is what the
// touch page's own rows use on the iPhone and iPad, so the rows keep a finger's room).
constexpr int kPageRows = 14;
// Mod settings as they were when the page opened (its Cancel puts them back).
std::vector<modsettings::Mod> saved_mods_edit;
std::vector<std::string> saved_packs_edit;
std::string saved_mod_pending;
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
    // Since 2026-12-20 (the user's Balanced, "my ideal settings"): Native touch, as Balanced has it.
    static const std::string native = "native";
    if (std::string(r.key) == "phonebar" && phone_sized && ra2_host_touch()) return native;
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
        for (int p = 0; p < kPresets; ++p)
            if (value == kPresetKeys[p])
                for (auto &kv : preset_values(p)) s[kv.first] = kv.second;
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

std::string preset_of(const std::map<std::string, std::string> &s);

// The platforms whose fresh install starts on the Balanced preset (load): Android and the iPhone/iPad
// app. RA2_NATIVE_TOUCH_FIRST=1|0 says so for a test run.
bool touch_first()
{
    if (const char *env = getenv("RA2_NATIVE_TOUCH_FIRST")) return atoi(env) != 0;
#if defined(__ANDROID__) || (defined(TARGET_OS_IOS) && TARGET_OS_IOS)
    return true;
#else
    return false;
#endif
}

void load()
{
    if (loaded) return;
    loaded = true;
    for (const Row &r : rows()) current[r.key] = default_value(r);
    bool saved = false;     // the player has accepted the page before (any of its settings saved)
    if (store_get)
        for (const Row &r : rows())
            if (r.preset) {
                std::string v = store_get((std::string("enh_") + r.key).c_str());
                if (!v.empty()) saved = true;
                set_value(current, r.key, v);
            }
    // A phone or tablet (Android, the iPhone/iPad app) starts on the Balanced preset until the player
    // accepts the page: the smoother look without HD vehicles' cost to the battery. A desktop starts on
    // each row's default (the original look). Saved settings are never changed.
    // A test run (--run-to: no settings store) keeps the defaults unless RA2_NATIVE_TOUCH_FIRST asks.
    bool fresh = !saved && touch_first() && (store_get || getenv("RA2_NATIVE_TOUCH_FIRST"));
    if (fresh) set_value(current, "preset", kPresetKeys[kBalanced]);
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
    fprintf(stderr, "enhancements: preset %s (%s)\n", preset_of(current).c_str(),
            saved ? "saved settings" : fresh ? "a phone or tablet's first start" : "the defaults");
    fprintf(stderr, "enhancements: touch settings: one-shot orders %s, clear selection after order %s, long press %s ms, phone sidebar %s\n",
            current["oneshot"].c_str(), current["tapclear"].c_str(), current["holdtime"].c_str(), current["phonebar"].c_str());
}

bool automatic(const Row &r) { return std::string(r.key) == "fullscreen" && ra2_host_touch(); }

// The rows a touch screen alone uses (issue 15): shown on a touch host only. A touch host leaves
// Fullscreen off the page instead (it follows the display there: Automatic), so the page's rows fit.
bool touch_only(const Row &r)
{
    std::string key = r.key;
    return key == "tapclear" || key == "holdtime" || key == "oneshot" || key == "phonebar" || key == "nativestyle" || key == "screensize";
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
    for (int e = 0; e < kPresets; ++e) {
        bool all = true;
        for (auto &kv : preset_values(e)) {
            // A mouse host's page has no touch rows: they do not decide its preset (One-shot orders
            // starts on, and the Original preset turns it off).
            const Row *r = find_row(kv.first);
            if (r && touch_only(*r) && !ra2_host_touch()) continue;
            auto it = s.find(kv.first);
            if (it == s.end() || it->second != kv.second) all = false;
        }
        if (all) return kPresetNames[e];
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
// Screen size (main.cpp's pick on a large screen): 1 like the system (the game's lines the screen's points), 0 every pixel.
extern "C" int ra2_enh_screen_points(void)
{
    load();
    return current["screensize"] != "pixels";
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

// Mods (lane C16): what the app found and what a choice does (main.cpp, platform/sdl/mod_settings.hpp).
void ra2_enhancements_mods(const modsettings::Host &host)
{
    mods_host = host;
    mods_on = host.load != nullptr;
}

namespace {
const modsettings::Mod *find_mod(const std::vector<modsettings::Mod> &list, const std::string &folder)
{
    for (const modsettings::Mod &m : list) if (m.folder == folder) return &m;
    return nullptr;
}
modsettings::Mod *pending_mod()
{
    for (modsettings::Mod &m : mods_edit) if (m.folder == mod_pending) return &m;
    return nullptr;
}
std::string title_of(const modsettings::Mod &m) { return m.title.empty() ? m.folder : m.title; }
// The lists read again (the page opening, an Add): edits kept for the mods still found; the running mod listed even
// when its folder has gone.
void read_mods()
{
    std::vector<modsettings::Mod> before = mods_edit;
    mods_found = mods_host.load();
    mods_edit = mods_found.mods;
    if (!mods_host.running.empty() && !find_mod(mods_edit, mods_host.running)) {
        modsettings::Mod gone;
        gone.folder = mods_host.running;
        mods_edit.insert(mods_edit.begin(), gone);
    }
    for (modsettings::Mod &m : mods_edit)
        if (const modsettings::Mod *was = find_mod(before, m.folder)) {
            if (was->options.size() == m.options.size()) m.option_values = was->option_values;
            for (const modsettings::Mode &md : m.modes) if (md.name == was->mode) m.mode = was->mode;
            m.ares = was->ares;
        }
    // A mod made for Ares runs with it (its row is locked On).
    for (modsettings::Mod &m : mods_edit)
        if (mods_host.ares && m.needs_ares) m.ares = true;
    // Packs on that have gone are left out.
    std::vector<std::string> on;
    for (const std::string &p : packs_edit)
        for (const modsettings::Pack &f : mods_found.packs) if (f.folder == p) on.push_back(p);
    packs_edit = on;
    std::string shown = "None";
    for (const modsettings::Mod &m : mods_edit) shown += ", " + title_of(m);
    fprintf(stderr, "enhancements: Mod row: %s\n", shown.c_str());
}

// The Mod settings page's rows.
enum class Kind { mod, ares, mode, option, pack, view };
struct Ref { Kind kind; int index; };
const modsettings::Mode *pending_mode(const modsettings::Mod &m)
{
    for (const modsettings::Mode &md : m.modes) if (md.name == m.mode) return &md;
    return m.modes.empty() ? nullptr : &m.modes[0];
}
// The value an option is forced to by the mode chosen, or null.
const std::string *forced_value(const modsettings::Mod &m, const modsettings::Option &o)
{
    const modsettings::Mode *md = pending_mode(m);
    if (!md) return nullptr;
    for (const auto &f : md->forced) if (f.first == o.name) return &f.second;
    return nullptr;
}
std::vector<Ref> all_mod_rows()
{
    std::vector<Ref> r = {{Kind::mod, 0}};
    const modsettings::Mod *m = pending_mod();
    if (m && mods_host.ares) r.push_back({Kind::ares, 0});
    if (m && mods_host.game_modes && !m->modes.empty()) {
        r.push_back({Kind::mode, 0});
        for (size_t i = 0; i < m->options.size(); ++i) r.push_back({Kind::option, (int)i});
    }
    for (size_t j = 0; j < mods_found.packs.size(); ++j) r.push_back({Kind::pack, (int)j});
    return r;
}
constexpr int kViewRows = kPageRows - 1;    // a view's rows when they do not all fit (the last row picks the view)
int view_count()
{
    int n = (int)all_mod_rows().size();
    return n <= kPageRows ? 1 : (n + kViewRows - 1) / kViewRows;
}
std::vector<Ref> shown_mod_rows()
{
    std::vector<Ref> all = all_mod_rows();
    if ((int)all.size() <= kPageRows) return all;
    if (view >= view_count()) view = 0;
    std::vector<Ref> r(all.begin() + view * kViewRows, all.begin() + std::min((int)all.size(), (view + 1) * kViewRows));
    r.push_back({Kind::view, 0});
    return r;
}
bool mod_page_row(int i, Ref *out)
{
    if (page != 1) return false;
    std::vector<Ref> r = shown_mod_rows();
    if (i < 0 || i >= (int)r.size()) return false;
    *out = r[(size_t)i];
    return true;
}
bool pack_on(const std::string &folder)
{
    for (const std::string &p : packs_edit) if (p == folder) return true;
    return false;
}
std::string option_value(const modsettings::Mod &m, size_t i)
{
    if (const std::string *f = forced_value(m, m.options[i])) return *f;
    return i < m.option_values.size() && !m.option_values[i].empty() ? m.option_values[i] : m.options[i].def;
}
const char *restart_note() { return mods_host.restarts ? " Restarts the game." : " From the next start."; }
// The Mod row's help: the mod's description, and whether it is made for (or runs with) Ares.
const char *mod_help(const std::string &folder)
{
    static std::string text;
    const modsettings::Mod *m = find_mod(mods_edit, folder);
    if (!m) {
        text = mods_edit.empty() ? std::string("No mods yet: Settings... adds one (a folder, .zip or .rar)")
                                 : std::string("The game as it shipped");
        text += mods_host.where.empty() ? std::string(".") : ", mods go to " + mods_host.where + ".";
    } else {
        text = m->description;
        std::string note;
        if (mods_host.ares && m->needs_ares) note = "Needs Ares; runs with it.";
        else if (mods_host.ares && m->ares) note = "Runs with Ares.";
        if (!note.empty()) text = note + (text.empty() ? "" : " " + text);
        if (text.empty()) text = "Game files from Mods/" + m->folder + "; saves kept per mod.";
    }
    text += restart_note();
    return text.c_str();
}
// The page's line under the rows on the Mod settings page: an Add's result, else what a change does and the mods not
// offered because they need Ares.
const char *mods_page_hint()
{
    static std::string text;
    if (!mods_notice.empty()) return mods_notice.c_str();
    // The mods left out first, with a shorter rest: the line holds about 70 characters.
    if (int n = mods_found.ares_left_out) {
        text = std::to_string(n) + (n == 1 ? " mod needs Ares and is" : " mods need Ares and are") + " not offered." +
               (mods_host.restarts ? " A new mod: the game restarts." : " A new mod: from the next start.");
        return text.c_str();
    }
    text = std::string("A new mod, map packs") + (mods_host.ares ? " or Ares" : "") +
           (mods_host.restarts ? ": the game restarts." : ": from the next start.");
    if (mods_host.game_modes) text += " A game mode: the next game.";
    return text.c_str();
}
// The Ares row of a mod made for Ares: On, not changeable (as a game mode's forced options).
bool ares_locked(const modsettings::Mod *m) { return m && mods_host.ares && m->needs_ares; }
void enter_mod_page()
{
    saved_mods_edit = mods_edit;
    saved_packs_edit = packs_edit;
    saved_mod_pending = mod_pending;
    page = 1;
    view = 0;
    mods_notice.clear();
    fprintf(stderr, "enhancements: Mod settings page (%zu mods, %zu map packs)\n", mods_edit.size(), mods_found.packs.size());
}
}  // namespace

void ra2_enhancements_mods_notice(const std::string &text)
{
    mods_notice = text;
    if (!text.empty()) fprintf(stderr, "enhancements: Mod settings page says: %s\n", text.c_str());
    reopen = true;
}
// An Add finished (main.cpp): the lists read again and the page made again.
void ra2_enhancements_mods_changed()
{
    if (!mods_on) return;
    read_mods();
    reopen = true;
}

// The page (link/native_enhancements.cpp, yr/glue/mainopt_native.inc) works on a pending copy: the dropdowns and the
// presets edit it, ACCEPT applies and saves it, CANCEL drops it. The Mod settings page (page 1) is the same dialog
// made again with its own rows (ra2_enh_take_reopen); its Ok and Cancel go back to the Enhancements page.
extern "C" {
static bool is_mod_row(int i) { return page == 0 && mod_row() && i == (int)shown().size(); }
static void ra2_enh_accept_page(void);
int ra2_enh_rows(void)
{
    if (page == 1) return (int)shown_mod_rows().size();
    return (int)shown().size() + (mod_row() ? 1 : 0);
}
int ra2_enh_page(void) { return page; }
int ra2_enh_take_reopen(void)
{
    bool r = reopen;
    reopen = false;
    return r;
}
const char *ra2_enh_title(void) { return page == 1 ? "Mods" : "Enhancements"; }
const char *ra2_enh_heading(void)
{
    return page == 1 ? "Mods and map packs (native additions, not in the original game)" : "Native additions (not in the original game)";
}
const char *ra2_enh_label(int i)
{
    Ref r;
    if (mod_page_row(i, &r)) {
        static std::string text;
        const modsettings::Mod *m = pending_mod();
        switch (r.kind) {
        case Kind::mod: return "Mod";
        case Kind::ares: return "Ares";
        case Kind::mode: return "Game mode";
        case Kind::option: return m ? (text = m->options[(size_t)r.index].label).c_str() : "";
        case Kind::pack: {
            const modsettings::Pack &p = mods_found.packs[(size_t)r.index];
            return (text = "Map pack: " + (p.title.empty() ? p.folder : p.title)).c_str();
        }
        case Kind::view: return "More rows";
        }
    }
    if (is_mod_row(i)) return "Mod";
    return page == 0 && i >= 0 && i < (int)shown().size() ? platform_label(row_at(i)) : "";
}
const char *ra2_enh_help(int i)
{
    Ref r;
    if (page == 1 && i < 0) return mods_page_hint();
    if (mod_page_row(i, &r)) {
        static std::string text;
        const modsettings::Mod *m = pending_mod();
        switch (r.kind) {
        case Kind::mod: return mod_help(mod_pending);
        case Kind::ares:
            if (ares_locked(m)) return "This mod needs Ares, Yuri's Revenge's engine extension: it always runs with it.";
            text = "Ares, Yuri's Revenge's engine extension (mods such as Mental Omega use it). Kept for each mod.";
            text += restart_note();
            return text.c_str();
        case Kind::mode: return "Merged into each skirmish or network map, as the mod's launcher does. From the next game.";
        case Kind::option: {
            const modsettings::Option &o = m->options[(size_t)r.index];
            if (forced_value(*m, o)) return "Set by the game mode chosen.";
            return (text = o.tooltip.empty() ? "One of the mod's game options." : o.tooltip).c_str();
        }
        case Kind::pack: {
            const modsettings::Pack &p = mods_found.packs[(size_t)r.index];
            text = p.description.empty() ? "Maps from MapPacks/" + p.folder + "." : p.description;
            text += " Its maps join the skirmish and network map lists.";
            text += restart_note();
            return text.c_str();
        }
        case Kind::view: return "The other rows of this page.";
        }
    }
    if (is_mod_row(i)) return mod_help(pending["mod"]);
    if (page == 1 || i < 0 || i >= ra2_enh_rows())
        return "Native additions, not in the original. Each is off in the Original preset; Balanced is Enhanced without HD vehicles, for battery.";
    if (automatic(row_at(i))) return "Fullscreen follows the display here.";
    return platform_help(row_at(i));
}
int ra2_enh_automatic(int i)
{
    Ref r;
    if (mod_page_row(i, &r)) {
        const modsettings::Mod *m = pending_mod();
        if (r.kind == Kind::ares) return ares_locked(m);
        return r.kind == Kind::option && m && forced_value(*m, m->options[(size_t)r.index]) != nullptr;
    }
    return page == 0 && i >= 0 && i < (int)shown().size() && automatic(row_at(i));
}
// The line under the rows: the preset, or on the Mod settings page the network game's warning.
const char *ra2_enh_preset(void)
{
    static std::string text;
    if (page == 1) {
        const modsettings::Mod *m = pending_mod();
        return m && mods_host.game_modes && !m->modes.empty() ? "In a network game every player must choose the same game mode." : "";
    }
    return (text = "Preset: " + preset_of(pending)).c_str();
}
void ra2_enh_begin(void)
{
    load();
    pending = current;
    pending["fullscreen"] = ra2_host_is_fullscreen() ? "on" : "off";
    page = 0;
    view = 0;
    reopen = false;
    close_options = false;
    if (mod_row()) {
        mods_edit.clear();
        packs_edit.clear();
        read_mods();
        pending["mod"] = mods_host.running;
        mod_pending = mods_host.running;
        // The packs on that are still found (a pack gone is left out when the choice is saved).
        for (const modsettings::Pack &p : mods_found.packs)
            for (const std::string &on : mods_found.packs_on)
                if (on == p.folder) packs_edit.push_back(p.folder);
        // Tests: RA2_NATIVE_TEST_OPEN_MODS=1 (or RA2_NATIVE_TEST_MOD_PAGE=1) opens the Mod settings page first, once.
        static bool test_opened = false;
        const char *test = getenv("RA2_NATIVE_TEST_OPEN_MODS");
        if (!test || *test != '1') test = getenv("RA2_NATIVE_TEST_MOD_PAGE");
        if (!test_opened && test && *test == '1') {
            test_opened = true;
            enter_mod_page();
        }
    }
}
// Each row's dropdown (link/native_enhancements.cpp): its values' names, the one chosen,
// and a choice. An Automatic row has its one name and takes no choice.
int ra2_enh_value_count(int i)
{
    Ref r;
    if (mod_page_row(i, &r)) {
        const modsettings::Mod *m = pending_mod();
        switch (r.kind) {
        case Kind::mod: return 1 + (int)mods_edit.size();
        case Kind::ares: return ares_locked(m) ? 1 : 2;
        case Kind::mode: return m ? (int)m->modes.size() : 0;
        case Kind::option: {
            const modsettings::Option &o = m->options[(size_t)r.index];
            if (forced_value(*m, o)) return 1;
            return o.checkbox ? 2 : (int)o.items.size();
        }
        case Kind::pack: return 2;
        case Kind::view: return view_count();
        }
    }
    if (is_mod_row(i)) return 2 + (int)mods_edit.size();     // None, the mods, Settings...
    if (page == 1 || i < 0 || i >= ra2_enh_rows()) return 0;
    return automatic(row_at(i)) ? 1 : (int)row_at(i).values.size();
}
const char *ra2_enh_value_name(int i, int k)
{
    Ref r;
    static std::string text;
    if (mod_page_row(i, &r)) {
        const modsettings::Mod *m = pending_mod();
        switch (r.kind) {
        case Kind::mod: return k <= 0 ? "None" : k <= (int)mods_edit.size() ? (text = title_of(mods_edit[(size_t)k - 1])).c_str() : "";
        case Kind::ares: return k == 1 || ares_locked(m) ? "On" : "Off";
        case Kind::mode: return m && k >= 0 && k < (int)m->modes.size() ? m->modes[(size_t)k].label.c_str() : "";
        case Kind::option: {
            const modsettings::Option &o = m->options[(size_t)r.index];
            std::string v = option_value(*m, (size_t)r.index);
            if (forced_value(*m, o)) k = o.checkbox ? (v == "true") : atoi(v.c_str());
            if (o.checkbox) return k == 1 ? "On" : "Off";
            return k >= 0 && k < (int)o.items.size() ? o.items[(size_t)k].c_str() : "";
        }
        case Kind::pack: return k == 1 ? "On" : "Off";
        case Kind::view: return (text = std::to_string(k + 1) + " of " + std::to_string(view_count())).c_str();
        }
    }
    if (is_mod_row(i)) {
        if (k <= 0) return "None";
        if (k <= (int)mods_edit.size()) return (text = title_of(mods_edit[(size_t)k - 1])).c_str();
        return "Settings...";
    }
    if (page == 1 || i < 0 || i >= ra2_enh_rows() || k < 0 || k >= ra2_enh_value_count(i)) return "";
    if (automatic(row_at(i))) return "Automatic";
    return row_at(i).names[k].c_str();
}
int ra2_enh_value_index(int i)
{
    Ref r;
    if (mod_page_row(i, &r)) {
        const modsettings::Mod *m = pending_mod();
        switch (r.kind) {
        case Kind::mod:
            for (size_t k = 0; k < mods_edit.size(); ++k) if (mods_edit[k].folder == mod_pending) return (int)k + 1;
            return 0;
        case Kind::ares: return ares_locked(m) ? 0 : m && m->ares;
        case Kind::mode:
            for (size_t k = 0; m && k < m->modes.size(); ++k) if (m->modes[k].name == m->mode) return (int)k;
            return 0;
        case Kind::option: {
            const modsettings::Option &o = m->options[(size_t)r.index];
            if (forced_value(*m, o)) return 0;
            std::string v = option_value(*m, (size_t)r.index);
            return o.checkbox ? (v == "true") : atoi(v.c_str());
        }
        case Kind::pack: return pack_on(mods_found.packs[(size_t)r.index].folder);
        case Kind::view: return view;
        }
    }
    if (is_mod_row(i)) {
        for (size_t k = 0; k < mods_edit.size(); ++k) if (mods_edit[k].folder == pending["mod"]) return (int)k + 1;
        return 0;
    }
    if (page == 1 || i < 0 || i >= ra2_enh_rows() || automatic(row_at(i))) return 0;
    const Row &r0 = row_at(i);
    std::string v = value_of(pending, r0);
    for (size_t k = 0; k < r0.values.size(); ++k) if (r0.values[k] == v) return (int)k;
    return 0;
}
void ra2_enh_set_value(int i, int k)
{
    Ref r;
    if (mod_page_row(i, &r)) {
        modsettings::Mod *m = pending_mod();
        switch (r.kind) {
        case Kind::mod:
            if (k >= 0 && k <= (int)mods_edit.size()) {
                std::string was = mod_pending;
                mod_pending = k == 0 ? "" : mods_edit[(size_t)k - 1].folder;
                pending["mod"] = mod_pending;
                // Another mod has other Ares and game mode rows.
                if (was != mod_pending) {
                    view = 0;
                    reopen = true;
                }
            }
            return;
        case Kind::ares:
            if (ares_locked(m)) return;
            if (m && (k == 1) != m->ares) {
                m->ares = k == 1;
                fprintf(stderr, "enhancements: Ares %s for %s\n", m->ares ? "on" : "off", m->folder.c_str());
            }
            return;
        case Kind::mode:
            if (m && k >= 0 && k < (int)m->modes.size() && m->mode != m->modes[(size_t)k].name) {
                m->mode = m->modes[(size_t)k].name;
                reopen = true;     // the forced options follow the mode
            }
            return;
        case Kind::option: {
            const modsettings::Option &o = m->options[(size_t)r.index];
            if (forced_value(*m, o)) return;
            m->option_values.resize(m->options.size());
            for (size_t x = 0; x < m->options.size(); ++x)
                if (m->option_values[x].empty()) m->option_values[x] = m->options[x].def;
            m->option_values[(size_t)r.index] = o.checkbox ? (k == 1 ? "true" : "false") : std::to_string(k);
            return;
        }
        case Kind::pack: {
            const std::string &folder = mods_found.packs[(size_t)r.index].folder;
            std::vector<std::string> on;
            for (const modsettings::Pack &p : mods_found.packs)
                if (p.folder == folder ? k == 1 : pack_on(p.folder)) on.push_back(p.folder);
            packs_edit = on;
            return;
        }
        case Kind::view:
            if (k >= 0 && k < view_count() && k != view) {
                view = k;
                reopen = true;
            }
            return;
        }
    }
    if (is_mod_row(i)) {
        if (k >= 0 && k <= (int)mods_edit.size()) {
            pending["mod"] = k == 0 ? "" : mods_edit[(size_t)k - 1].folder;
            mod_pending = pending["mod"];
        } else if (k == (int)mods_edit.size() + 1) {
            // Settings...: the Mod settings page (its Cancel comes back to these).
            enter_mod_page();
            reopen = true;
        }
        return;
    }
    if (page == 1 || i < 0 || i >= ra2_enh_rows() || automatic(row_at(i))) return;
    const Row &r0 = row_at(i);
    if (k >= 0 && k < (int)r0.values.size()) pending[r0.key] = r0.values[k];
}
// The three middle buttons of the column, top to bottom: Original, Balanced and Enhanced on the Enhancements page; the
// two Adds and none on the Mod settings page ("" hides one).
const char *ra2_enh_button_label(int slot)
{
    if (slot < 0 || slot >= kPresets) return "";
    if (page == 1) return mods_host.add && slot < 2 ? mods_host.add_label[slot].c_str() : "";
    return kPresetNames[slot];
}
void ra2_enh_button(int slot)
{
    if (slot < 0 || slot >= kPresets) return;
    if (page == 1) {
        if (slot < 2 && mods_host.add && !mods_host.add_label[slot].empty()) mods_host.add(slot);
        return;
    }
    set_value(pending, "preset", kPresetKeys[slot]);
}
// The page's preset buttons: 0 Original, 1 Balanced, 2 Enhanced.
void ra2_enh_set_preset(int preset)
{
    if (preset >= 0 && preset < kPresets) set_value(pending, "preset", kPresetKeys[preset]);
}
// Ok: the Enhancements page accepts (1: the page closes); the Mod settings page goes back to it (0).
int ra2_enh_ok(void)
{
    if (page == 1) {
        page = 0;
        mods_notice.clear();
        reopen = true;
        return 0;
    }
    ra2_enh_accept_page();
    return 1;
}
// Cancel: the Enhancements page closes (1); the Mod settings page's changes are dropped and it goes back (0).
int ra2_enh_cancel(void)
{
    if (page == 1) {
        mods_edit = saved_mods_edit;
        packs_edit = saved_packs_edit;
        mod_pending = saved_mod_pending;
        pending["mod"] = mod_pending;
        page = 0;
        mods_notice.clear();
        reopen = true;
        return 0;
    }
    return 1;
}
// After the page closed accepted: whether the Options dialog under it closes too (the game restarts from the main
// menu for the mod chosen: iOS, the combined app's in-process restart). Once.
int ra2_enh_take_close_options(void)
{
    bool c = close_options;
    close_options = false;
    return c;
}
void ra2_enh_accept(void) { ra2_enh_accept_page(); }
static void ra2_enh_accept_page(void)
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
    fprintf(stderr, "enhancements: preset on accepting: %s (hd vehicles %s)\n", preset_of(current).c_str(), current["hdvehicles"].c_str());
    // Its own prefix: tests read the last line starting "enhancements: accepted" (yr/tests/yr_controls.py).
    fprintf(stderr, "enhancements: touch settings: accepted one-shot orders %s, clear selection after order %s, long press %s ms\n",
            current["oneshot"].c_str(), current["tapclear"].c_str(), current["holdtime"].c_str());
    if (mod_row() && mods_host.apply) close_options = mods_host.apply(mod, packs_edit, mods_edit);
}

// Tests (the scripted runs of the old Mods screen, re-pointed at the Mod settings page), each timed from the page's
// first showing: RA2_NATIVE_TEST_MODS_IMPORT="<Mods|MapPacks>:<path>[;...]" adds those as Add would (0.5 s);
// RA2_NATIVE_TEST_MODS_MODE="<mode>[|<option>=<value>,...]" sets the chosen mod's game mode and options (1.5 s);
// RA2_NATIVE_TEST_MODS_PICK=<folder> (or "none") chooses that mod (the mode again for it) and presses Ok on both
// pages, so the choice is applied (3 s). RA2_NATIVE_TEST_MODS_ARES=0|1 sets the chosen mod's Ares switch and
// RA2_NATIVE_TEST_MODS_PACKS="<folder>|..." the map packs on (1.5 s).
static void test_mode(const std::string &spec)
{
    modsettings::Mod *m = pending_mod();
    if (!m) return;
    size_t bar = spec.find('|');
    std::string want = spec.substr(0, bar);
    for (const modsettings::Mode &md : m->modes)
        if (!strcasecmp(md.name.c_str(), want.c_str()) || !strcasecmp(md.label.c_str(), want.c_str())) m->mode = md.name;
    std::string opts = bar == std::string::npos ? std::string() : spec.substr(bar + 1);
    m->option_values.resize(m->options.size());
    for (size_t x = 0; x < m->options.size(); ++x)
        if (m->option_values[x].empty()) m->option_values[x] = m->options[x].def;
    for (size_t at = 0; at < opts.size();) {
        size_t comma = opts.find(',', at);
        std::string item = opts.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        at = comma == std::string::npos ? opts.size() : comma + 1;
        size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        for (size_t k = 0; k < m->options.size(); ++k)
            if (!strcasecmp(m->options[k].name.c_str(), item.substr(0, eq).c_str())) m->option_values[k] = item.substr(eq + 1);
    }
    fprintf(stderr, "mods: test game mode for %s: %s\n", m->folder.c_str(), m->mode.c_str());
}
static int test_step(void)
{
    static int step = 0;
    static std::chrono::steady_clock::time_point shown;
    if (page != 1 || step >= 4) return 0;
    auto now = std::chrono::steady_clock::now();
    if (step == 0) {
        shown = now;
        step = 1;
        fprintf(stderr, "mods: screen shown (%zu mods, %zu map packs)\n", mods_edit.size(), mods_found.packs.size());
    }
    double s = std::chrono::duration<double>(now - shown).count();
    if (step == 1 && s >= 0.5) {
        step = 2;
        if (const char *v = getenv("RA2_NATIVE_TEST_MODS_IMPORT")) {
            std::string spec = v;
            for (size_t at = 0; at < spec.size() && mods_host.add_path;) {
                size_t semi = spec.find(';', at);
                std::string item = spec.substr(at, semi == std::string::npos ? std::string::npos : semi - at);
                at = semi == std::string::npos ? spec.size() : semi + 1;
                size_t colon = item.find(':');
                if (colon == std::string::npos) continue;
                std::string kind = item.substr(0, colon);
                if (kind != "Mods" && kind != "MapPacks") continue;
                mods_host.add_path(item.substr(colon + 1), kind.c_str());
            }
            read_mods();
            reopen = true;
        }
    }
    if (step == 2 && s >= 1.5) {
        step = 3;
        if (const char *v = getenv("RA2_NATIVE_TEST_MODS_MODE")) {
            test_mode(v);
            reopen = true;
        }
        if (const char *v = getenv("RA2_NATIVE_TEST_MODS_PACKS")) {     // "<folder>|..." on, the others off ("" none)
            std::string list = std::string("|") + v + "|";
            packs_edit.clear();
            for (const modsettings::Pack &p : mods_found.packs)
                if (list.find("|" + p.folder + "|") != std::string::npos) packs_edit.push_back(p.folder);
            fprintf(stderr, "mods: test map packs: %zu on\n", packs_edit.size());
            reopen = true;
        }
        if (const char *v = getenv("RA2_NATIVE_TEST_MODS_ARES"))
            if (modsettings::Mod *m = pending_mod()) {
                m->ares = *v == '1' || ares_locked(m);     // a mod made for Ares: locked On
                fprintf(stderr, "mods: test Ares %s for %s%s\n", m->ares ? "on" : "off", m->folder.c_str(),
                        ares_locked(m) ? " (needs Ares: locked On)" : "");
                reopen = true;
            }
    }
    if (step == 3 && s >= 3.0) {
        step = 4;
        const char *v = getenv("RA2_NATIVE_TEST_MODS_PICK");
        if (!v) return 0;
        std::string pick = v;
        int row = -1;
        if (pick == "none") row = 0;
        for (size_t k = 0; k < mods_edit.size(); ++k)
            if (mods_edit[k].folder == pick) row = (int)k + 1;
        fprintf(stderr, "mods: test pick %s (row %d)\n", pick.c_str(), row);
        if (row >= 0) {
            mod_pending = row == 0 ? "" : mods_edit[(size_t)row - 1].folder;
            pending["mod"] = mod_pending;
        }
        if (const char *mode = getenv("RA2_NATIVE_TEST_MODS_MODE")) test_mode(mode);
        // Once a process: the game started again for the choice does not open the page again.
#ifdef _WIN32
        _putenv_s("RA2_NATIVE_TEST_OPEN_MODS", "0");
#else
        setenv("RA2_NATIVE_TEST_OPEN_MODS", "0", 1);
#endif
        page = 0;                  // the Mod settings page's Ok, then the Enhancements page's
        ra2_enh_accept_page();
        return 1;
    }
    return 0;
}
// The Options dialog asks when it opens (its Enhancements button's label is set): 1 once with
// RA2_NATIVE_TEST_OPEN_MODS=1, which presses that button (main.cpp presses the main menu's Options first).
int ra2_enh_test_open_options(void)
{
    static bool done = false;
    const char *test = getenv("RA2_NATIVE_TEST_OPEN_MODS");
    if (done || !test || *test != '1' || !mods_on) return 0;
    done = true;
    fprintf(stderr, "mods: test: Options > Enhancements\n");
    return 1;
}
// The page's loop asks between its idle steps (the glue): 1 the page closes accepted (a test's Ok), 2 its rows
// changed (an Add finished meanwhile, the iOS Files picker; a test step), 0 nothing.
int ra2_enh_poll(void)
{
    if (test_step() == 1) return 1;
    return ra2_enh_take_reopen() ? 2 : 0;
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
