// SPDX-License-Identifier: GPL-3.0-or-later
// The SDL3 side of the Win32 seam (ra2port::Host): the game's main window, the
// event pump that turns SDL input into the Win32 messages the recovered window
// procedure expects, and presentation of the DirectDraw primary surface.
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <algorithm>
#include "native_text.hpp"
#include <string>
#include <vector>
#include <atomic>

#include "ra2port/win32_port.hpp"
#include "host_os.hpp"
#include "touch.hpp"

namespace ra2port { void set_key_state(int vk, bool down); }
void ra2_enhancements_start();   // platform/sdl/enhancements.cpp
bool ra2_enh_sidebar_split(int picture_height, double *ratio);   // platform/sdl/enhancements.cpp
bool ra2_enh_map_shown(int picture_width, int picture_height, double show[4], int full[4]);   // platform/sdl/enhancements.cpp
int ra2_enh_map_generation();
bool ra2_enh_tactical_rect(int full[4]);
extern "C" int ra2_enh_zoom_gestures(void);
bool ra2_enh_game_in_play();   // platform/sdl/enhancements.cpp: a game frame ran since the scenario started
bool ra2_enh_loading_shown();  // platform/sdl/enhancements.cpp: a scenario's loading screen, before its first frame (P100)
bool ra2_enh_dialog_box(int *w, int *h);   // platform/sdl/enhancements.cpp: the in-play dialogs' box (P100)
extern "C" int ra2_enh_large_dialogs(void);   // platform/sdl/enhancements.cpp: In-game menu size, Larger (A3)
// A scripted point "@ID..." as game pixels (port/src/run_progress.cpp asks the
// skirmish harness); 0 when it has no answer.
extern "C" int ra2port_resolve_point(const char *spec, int *x, int *y);

// Trackpad scrolling over the tactical view pans the map (README "Mac app"):
// the game side answers through this hook, called at the start of a Main_Loop
// frame with the pixels the fingers moved since the last frame (dx right,
// dy down: the view moves that way) and the cursor's game pixel. The weak
// default answers 0 (not handled): the host then posts the vertical part as
// WM_MOUSEWHEEL (the sidebar scroll), as a mouse wheel does. A strong
// definition in the game tree (native/link) replaces it.
extern "C" __attribute__((weak)) int ra2_native_scroll_map(int, int, int, int) { return 0; }
// Quitting (Cmd+Q, the app menu's Quit, the window's close button) saves the
// game's settings (RA2.INI) as the main menu's Exit Game does, through this
// hook (weak default: nothing to save; native/link may define it).
extern "C" __attribute__((weak)) void ra2_native_save_settings(void) {}
// A network game runs (LAN lobby or game; native/link may define it): the host pause
// on focus loss would stall the other players, so the game goes on in the background
// there, as the original does on Windows. Weak default: no network game.
extern "C" __attribute__((weak)) int ra2_native_network_game(void) { return 0; }
// Leave the network game in play (link/harness_skirmish.cpp: Queue_Exit's EXIT event; lane C22),
// for an iOS background whose time runs out. Weak default: nothing to leave (0).
extern "C" __attribute__((weak)) int ra2_native_leave_network_game(void) { return 0; }
// The touch app hides the game's own cursor, each mouse the game makes once (Scout1249;
// link/native_touch_cursor.cpp). Weak default: nothing to hide.
extern "C" __attribute__((weak)) int ra2_native_hide_game_cursor(void) { return 1; }
extern "C" __attribute__((weak)) int ra2_native_show_game_cursor(void) { return 1; }
extern "C" int ra2port_last_frame(void);
extern "C" int ra2port_text_input_wanted(void);   // port/src/user32.cpp: an edit control has the focus
extern "C" int ra2port_focus_at(int x, int y);   // port/src/user32.cpp: the pixel is on the focused control
// The game's own text fields (lane C14; link/native_text_entry.cpp): a Westwood NewEdit control
// (the player-name fields) has the focus; the message list's edit line (chat, beacon text) is
// open. Weak defaults: never.
extern "C" __attribute__((weak)) int ra2_native_new_edit_focused(void) { return 0; }
extern "C" __attribute__((weak)) int ra2_native_message_edit_open(void) { return 0; }
// Text can be typed into a control with the focus: a Win32 edit control or a NewEdit.
bool text_field_focused() { return ra2port_text_input_wanted() || ra2_native_new_edit_focused(); }
extern "C" int ra2port_menu_shown(void);          // port/src/user32.cpp: a menu dialog is shown (no sidebar)
extern "C" void ra2port_coverage_dump(void);      // port/src/run_progress.cpp (lane C21)
extern "C" uintptr_t ra2port_top_dialog(void);    // port/src/user32.cpp: the topmost shown dialog (0: none)
extern "C" int ra2port_top_dialog_rect(int r[4]);   // its rectangle in game pixels (0: none; lane C16)
extern "C" int ra2port_top_dialog_controls(int (*r)[4], int max);   // its visible controls' rectangles (lane C16)
extern "C" __attribute__((weak)) bool ra2port_presents_held(void);   // port/src/user32.cpp

namespace {
SDL_Window *window = nullptr;
// The activation state the game was last told (USER32 activates it when its first window shows).
bool game_active = true;
// The window's focus as SDL last reported it, and when (the game hears of a change once it has
// held for kFocusSettleMs; see pump_events).
bool window_focused = true;
Uint64 window_focus_ms = 0;
constexpr Uint64 kFocusSettleMs = 150;
SDL_Renderer *renderer = nullptr;
SDL_Texture *texture = nullptr;
int tex_w = 0, tex_h = 0;
// The picture texture's format: RGB565, the game's, where the renderer takes it; else a 32-bit format
// the picture is widened into here (texture_wide). SDL's renderers on this port's systems (Metal,
// OpenGL ES, Direct3D 11) have no RGB565 textures: SDL made a 32-bit one and widened every picture
// itself, a table look-up per pixel; this loop does the same widening (each channel's bits repeated
// into its low bits, as SDL's tables do), which the compiler vectorises.
bool texture_wide = false;
SDL_PixelFormat picture_texture_format()
{
    const SDL_PixelFormat *formats = (const SDL_PixelFormat *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
                                                                                     SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, nullptr);
    bool argb = false, xrgb = false;
    for (const SDL_PixelFormat *f = formats; f && *f != SDL_PIXELFORMAT_UNKNOWN; ++f) {
        if (*f == SDL_PIXELFORMAT_RGB565) return SDL_PIXELFORMAT_RGB565;
        if (*f == SDL_PIXELFORMAT_XRGB8888) xrgb = true;
        if (*f == SDL_PIXELFORMAT_ARGB8888) argb = true;
    }
    return xrgb ? SDL_PIXELFORMAT_XRGB8888 : argb ? SDL_PIXELFORMAT_ARGB8888 : SDL_PIXELFORMAT_RGB565;
}
void widen_565(const uint16_t *src, uint32_t *dst, int n)
{
    for (int i = 0; i < n; ++i) {
        uint32_t c = src[i], r = c >> 11, g = (c >> 5) & 63, b = c & 31;
        dst[i] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
    }
}
// Only the part of the picture that changed goes up: the rows that differ from the picture last
// uploaded (kept in last_picture), from the first column that differs to the last. In play most of
// the picture stays as it was from one frame to the next (a unit moving, the radar, the cursor), and
// often none of it, so most of the copy (and on OpenGL ES the driver's copy) goes. The whole picture
// goes up when the texture is new or the renderer may have lost it (picture_upload_all).
std::vector<uint16_t> last_picture;
bool picture_upload_all = true;
bool picture_drawn = false;      // the window shows the textures as they are (false: draw the next picture)
bool hd_upload_all = true;       // the HD overlay's texture is new or may have lost its pixels
bool upload_picture(const void *pixels, int width, int height, int pitch)
{
    if (picture_upload_all || last_picture.size() != (size_t)width * height) {
        last_picture.resize((size_t)width * height);
        for (int y = 0; y < height; ++y)
            memcpy(&last_picture[(size_t)y * width], (const unsigned char *)pixels + (size_t)y * pitch, (size_t)width * 2);
        picture_upload_all = false;
        if (!texture_wide) {
            SDL_UpdateTexture(texture, nullptr, pixels, pitch);
            return true;
        }
        void *out = nullptr;
        int out_pitch = 0;
        if (!SDL_LockTexture(texture, nullptr, &out, &out_pitch)) return true;
        for (int y = 0; y < height; ++y)
            widen_565(&last_picture[(size_t)y * width], (uint32_t *)((unsigned char *)out + (size_t)y * out_pitch), width);
        SDL_UnlockTexture(texture);
        return true;
    }
    int y0 = -1, y1 = -1, x0 = width, x1 = -1;
    for (int y = 0; y < height; ++y) {
        const uint16_t *row = (const uint16_t *)((const unsigned char *)pixels + (size_t)y * pitch);
        uint16_t *kept = &last_picture[(size_t)y * width];
        if (!memcmp(row, kept, (size_t)width * 2)) continue;
        int a = 0, b = width - 1;
        while (row[a] == kept[a]) ++a;
        while (row[b] == kept[b]) --b;
        memcpy(kept + a, row + a, (size_t)(b - a + 1) * 2);
        if (y0 < 0) y0 = y;
        y1 = y;
        if (a < x0) x0 = a;
        if (b > x1) x1 = b;
    }
    if (y0 < 0) return false;     // the same picture
    SDL_Rect r = {x0, y0, x1 - x0 + 1, y1 - y0 + 1};
    if (!texture_wide) {
        SDL_UpdateTexture(texture, &r, &last_picture[(size_t)y0 * width + x0], width * 2);
        return true;
    }
    void *out = nullptr;
    int out_pitch = 0;
    if (!SDL_LockTexture(texture, &r, &out, &out_pitch)) return true;
    for (int y = 0; y < r.h; ++y)
        widen_565(&last_picture[(size_t)(y0 + y) * width + x0], (uint32_t *)((unsigned char *)out + (size_t)y * out_pitch), r.w);
    SDL_UnlockTexture(texture);
    return true;
}
// Enhancements (platform/sdl/enhancements.cpp; native additions, off by default): how the
// game picture is scaled to the window (the original look: SDL_SCALEMODE_PIXELART, sharp
// pixels at any scale) and whether presents wait for the display (off: the game paces itself).
SDL_ScaleMode picture_scale_mode = SDL_SCALEMODE_PIXELART;
bool picture_vsync = false;

// Mac app options (main.cpp, ra2_sdl_host_options): start in fullscreen; ask
// before quitting a game; what to save before a quit ends the process.
bool want_fullscreen = false;
bool app_mode = false;
// The host pause (ra2port::request_pause, Scout1247) when the window loses the focus:
// on in the app, off in test runs; RA2_NATIVE_FOCUS_PAUSE=1 or 0 overrides either.
bool pause_on_focus_loss = false;
// RA2_NATIVE_IGNORE_FOCUS=1 (test runs, C5): the system's focus reports are not passed on, so
// the game stays active whatever window is in front. Another game window starting on a busy
// machine (a second test, another lane's run) took the focus: the menu then redrew without its
// buttons and slid them in again, presents were held while it was inactive (no window dumps),
// and an inactive game stops (MSEngine::Check_Focus 0x005B3670), so a skirmish run waited for
// the focus until its time limit. The scripted blur/focus lines still apply.
bool ignore_system_focus = false;
constexpr Sint32 kScriptedFocus = 0x52413246;   // window.data1 of a scripted blur/focus ('RA2F')
// iOS: the app is in the background (nothing may be drawn there).
bool in_background = false;
// iOS in a network game (lane C22, the user's LAN report of 2026-11-16: the game held its clocks
// for an edge swipe, and the other players' games waited at the reconnect dialog). A resign
// active (Notification or Control Center, a system alert, the app switcher's first moment) only
// marks the app inactive: the game runs on and draws. In the background the game runs on (not
// drawn) on the background time the system gives (hostos::background_task_begin); when that is
// nearly up, or the system ends it, the game leaves the session (Queue_Exit's EXIT event,
// sent while it still runs) and only then holds, so the others drop it rather than stall.
bool net_inactive = false;        // resigned active in a network game, not paused
bool background_runs = false;     // in the background in a network game, running on
bool background_leaving = false;  // the EXIT was queued; the hold follows
Uint64 background_leave_ms = 0;
constexpr double kLeaveSeconds = 5.0;     // background time left when the game leaves
constexpr Uint64 kLeaveRunMs = 2500;      // the game runs on this long after the EXIT (sent, acknowledged)
// Why the host pause is wanted (Scout1248; update_pause): the window lost the focus
// (settled), the device is folded or turned so the usable part is too small, an
// audio-session interruption (a call).
bool focus_paused = false, folded = false, audio_interrupted = false;
// Checkpoint saves (ra2port::request_checkpoint): when the app goes to the background
// and every checkpoint_period_ms of play (0: never); on in the iOS app.
bool checkpoints = false;
Uint64 checkpoint_period_ms = 0, last_checkpoint_ms = 0;

// The layout (Scout1248): the usable part of the window in points (hostos::usable_rect:
// the whole window everywhere since lane C13; the touch controls keep a small margin in) and the game picture
// fitted into it, aspect kept, in points. Window coordinates convert to the game's
// pixels through it (the renderer draws in device pixels, no logical presentation).
hostos::Rect usable = {0, 0, 800, 600};
hostos::Rect picture = {0, 0, 800, 600};
int pic_w = 800, pic_h = 600;     // the game picture's size in game pixels
// The split layout (Game interface size above 1x, platform/sdl/enhancements.cpp): in play the
// game's sidebar surface is shorter than the screen, and the sidebar column (the picture's right
// kSidebarWidth pixels, its top pic_h / split_ratio rows) is shown split_ratio times larger than
// the map. picture is then the whole window area used; split_scale is the map's scale.
constexpr int kSidebarWidth = 168;
bool split_on = false;            // drawn and mapped split now (in play, no dialog up)
bool split_fitted = false;        // the window was sized for the split picture
double split_ratio = 1.0, split_scale = 1.0;
// The zoom layout (Map zoom above 1x, platform/sdl/enhancements.cpp; C4): in play the game's view
// rectangle (zoom_view, game pixels) is smaller than the tactical area it stands for (zoom_full),
// and is shown over that whole area, map_zoom times larger; the command bar below it and the
// sidebar column keep their own scales. Off with a dialog up, a movie playing or a scenario starting.
bool zoom_on = false;
double zoom_show[4] = {0, 0, 0, 0};   // the part of the view shown (fractional with a continuous zoom, lane C16)
int zoom_full[4] = {0, 0, 0, 0};
int zoom_generation = -1;
double map_zoom = 1.0;
// The picture's regions while split or zoomed (each a rectangle of game pixels shown at a
// rectangle of window points); none: the whole picture at one scale.
struct Region {
    double sx, sy, sw, sh; double dx, dy, dw, dh;
    int style = 0;   // Native touch's bar: 1 not drawn (taps only: the thumb under our handle), 2 added onto the bar (its icons' black falls away)
};
std::vector<Region> regions;
bool layout_dirty = true;
bool menu_fill_on = false;        // the Menu fill enhancement (fill_menu_bands)
bool menu_scale_fit = false;      // Menu fill: Scale to fit (update_layout)
bool menu_like();                 // a menu, or a scenario's loading screen, is shown (below)
bool dialog_box_shown(int *w, int *h);
// The game's sidebar pieces for Native touch's panel (lane A3, layout_native): regions of the picture.
extern "C" __attribute__((weak)) int ra2_native_sidebar_layout(int *, int) { return -1; }
extern "C" int ra2_enh_panel_points(void);   // platform/sdl/enhancements.cpp
bool panel_laid = false;   // Native touch's panel is laid out (layout_native)
// Native touch (Phone sidebar: Native touch; lane A3, the user 2026-12-19): a sidebar of our own for touch screens, in
// the original's order and its side's colours but drawn here, square and crisp at the screen's resolution
// (layout_native, draw_native_back, draw_native_front): the credits readout, the radar in a square well (the game's
// radar picture), the power bar, Repair, Sell and Power, the four tabs, and the game's cameo pictures in framed
// cells (regions of the picture: taps, holds and swipes there are the game's own). The touch controls that were the
// column at the map's left (Fire, Move, Add, Keys, Esc) sit at the end of the game's command bar, which is shown
// larger for fingers (its own buttons as they are).
struct NativePanel {
    hostos::Rect panel, credits, status, radar, power, buttons[3], tabs[4], cells[24], bar, ext, ext_buttons[8], scroll[2];
    hostos::Rect handle, game_cells[16], divider[2];
    int cells_shown = 0, game_count = 0;
    bool bar_open = false;
    int bar_buttons = -1;       // the command bar's buttons listed when laid out (open or closed changes it)
    size_t first_region = 0;    // the panel's regions (drawn sharp) from here
    int cell_region[16];        // the bar's cells' regions (index into regions, -1 none)
    int handle_region = -1;
};
NativePanel np;
bool native_laid = false;
int native_info[12];
extern "C" __attribute__((weak)) int ra2_native_sidebar_info(int *) { return 0; }
extern "C" __attribute__((weak)) int ra2_native_tab_art(int, int, unsigned *, int, int *, int *) { return 0; }
extern "C" int ra2_native_command_bar_buttons(int *, int);   // below (the games' glue)
extern "C" void ra2_enh_set_cameo_rows(int rows);   // platform/sdl/enhancements.cpp
extern "C" int ra2_enh_phone_bar(void);   // platform/sdl/enhancements.cpp
extern "C" int ra2_enh_native_style(void);   // platform/sdl/enhancements.cpp
bool nt_glass();   // below (Native touch style Glass)
void draw_native_bar_back(float density);   // below
double units_per_point();   // below: window units per point

// The touch controls (Scout1248): on where the screen is touched (iOS; Linux from its first touch,
// touch_at_first_touch), or with RA2_NATIVE_TOUCH_UI=1 (tests). A column of toggles at the usable part's left edge:
// force fire (Ctrl), force move (Alt), add to the selection (Shift) stay held while on;
// attack-move (Ctrl and Shift held together, the original's keyboard form:
// Unknown_Can_Force_Order 0x006F6670 reads 0x00A40BAC and 0x00A40BB4, Options +0x94
// KeyForceAttack (Ctrl) and +0x9C KeySelect (Shift)) stays on too, every tap an attack-move.
// Those four are modes, one at a time (lane C10, user): turning one on turns the others off,
// tapping the lit one turns it off. Guard (the G key, GuardObject's default); the keyboard;
// Escape (a key press). (Lane I: attack-move, Deploy, Guard, Escape; Deploy left with lane P108,
// the player's word: the command bar's own Deploy button, easier to tap now, covers it.)
// They are the game's commands, shown in play only (lane C10): in the
// menus a floating Keys button alone (the keyboard for names and save descriptions), during a
// cutscene the Skip button alone (Controls). The interface scale item is gone: Game interface
// size is on the Enhancements page.
bool touch_ui = false;
// Linux (lane L13): a touch screen there is mostly a laptop's or a convertible's, used with the
// mouse and keyboard as well. The touch controls come on at the first touch from a touch screen
// (SDL_TOUCH_DEVICE_DIRECT), not at start because one is present, so a player who never touches it
// keeps the desktop's window: no toolbar over the map, the game's cursor shown. Turned on that way
// (touch_auto) the mouse stays the pointer: the game's cursor is not hidden, the Keys controls are
// not shown (no SDL on-screen keyboard there: SDL_HasScreenKeyboardSupport is false, text input
// stays on for the keyboard), and the Enhancements page stays the desktop's. A Steam Deck (SDL's
// SteamDeck hint) or a Wayland seat with no keyboard has SDL's on-screen keyboard: the touch
// controls are on from the start there, as on iOS. RA2_NATIVE_TOUCH_UI=1/0 still decides alone.
#if defined(__linux__)
bool touch_at_first_touch = true;
#else
bool touch_at_first_touch = false;
#endif
bool touch_auto = false;
bool system_toolbar = false;   // the iOS glass toolbar holds the toggles (hostos::toolbar_create; Scout1249)
extern "C" int ra2_enh_phone_bar(void);   // platform/sdl/enhancements.cpp
// Phone sidebar on (any of its three) on iOS: in play the glass toolbar is hidden and our drawn controls (the strip,
// the touch sidebar, Native touch's bar) take its place, as on Android; menus and movies keep the system buttons.
bool phone_bar_over_system() { return system_toolbar && ra2_enh_phone_bar() != 0; }
struct Toggle { const char *label; int vk; bool on; };
Toggle toggles[] = {{"FIRE", 0x11, false}, {"MOVE", 0x12, false}, {"ADD", 0x10, false}, {"A-MOVE", 0, false},
                    {"GUARD", 0, false}, {"KEYS", 0, false}, {"ESC", 0, false},
                    {"STOP", 0, false}, {"SCATTER", 0, false}, {"BASE", 0, false},
                    {"SELECT", 0, false}, {"CLEAR", 0, false}, {"ALL", 0, false}};
// After Esc, so the input script's item numbers stay as they were: Stop, Scatter and Base
// (CenterBase), run as the game's own commands by name (ra2_native_command), whatever key they are
// bound to. Then Select, Clear and All (taken off for upstream's PR 11 review, back on our branch: the
// command bar has no deselect, user 2026-12-26): Select makes the next one-finger drag over the map the
// selection box at once (for one touch, as the one-shot modes), Clear is Unselect_All (what a right
// click with nothing to cancel does), All is CombatantSelect. A selection box also comes with
// Enhancements > Long press time. Fire, Move and A-Move last for one tap on the
// map with Enhancements > One-shot orders on (the default; release_modes; user: they stayed on
// after use). Add always stays on, so several units can be added one tap at a time (PR 11 review).
constexpr int kToggleCount = 13, kFireToggle = 0, kMoveToggle = 1, kAddToggle = 2, kAttackMove = 3, kGuardItem = 4,
              kKeysToggle = 5, kEscItem = 6, kStopItem = 7, kScatterItem = 8, kBaseItem = 9, kSelectToggle = 10,
              kClearItem = 11, kAllItem = 12;
// The floating buttons, as the input script's "toolbar ITEM" and RA2_NATIVE_TOOLBAR_TAPS name
// them: -2 Skip (lane I), -3 Keys (lane C10).
constexpr int kSkipButton = -2, kKeysButton = -3;
// The drawn column's last button (issue 55): Hide leaves it alone on the screen, as Show, in the same place. For this
// run of the app; the iOS glass toolbar has none (it folds itself).
constexpr int kHideItem = kToggleCount;
bool column_hidden = false;
// A mouse is the pointer now (issue 56: a USB mouse on an Android phone; an iPad's): the game's cursor, kept hidden on
// a touch screen, is shown from the mouse's first move until the next touch.
bool mouse_in_use = false;
// Which touch controls are shown (lane C10): the toolbar in play (a game frame ran, no dialog
// up, no movie), the Keys button in the menus (a dialog up, in play too: Options, save
// descriptions), the Skip button during a cutscene, nothing otherwise (start-up, loading).
enum class Controls { none, play, menu, movie };
Controls controls = Controls::none;
constexpr Uint64 kModeReleaseMs = 250;
Uint64 mode_release_ms = 0;   // when the one-shot modes go off (release_modes; 0: not due)
bool oneshot_orders = true;   // Enhancements > One-shot orders (ra2_host_set_touch_oneshot)
bool text_input_on = false;
// The game keyboard (Keys in play; set_game_keyboard below): shown, and its Ctrl, Shift and Alt latched for the next key.
bool game_kb = false;
void set_game_keyboard(bool on);
constexpr int kKbCols = 11, kKbRows = 4, kKbKeys = kKbCols * kKbRows, kKbBase = -200, kKbPanel = -199;   // its tap codes
int kb_at(float wx, float wy);
bool kb_shown();
void kb_tapped(int i);
// The on-screen keyboard put away with the Keys button (lane C13, user: no way to dismiss it):
// while set, an edit control's focus does not bring it back. Cleared when the focus leaves the
// edit control, at a screen change (another dialog on top, the controls changing) or when
// Keys is tapped again.
bool keys_dismissed = false;
uintptr_t top_dialog = 0;      // the topmost dialog last seen (a change is a screen change)
SDL_TouchID const script_touch = 0x5C5D;   // scripted fingers: coordinates in game pixels
int strip_held = -1;                        // a scroll button held (strip item 9, 10): pressed, repeating
uint64_t strip_held_ms = 0, strip_repeat_ms = 0;
SDL_FingerID toggle_finger = 0;            // the finger that pressed a toggle (its gesture is the toggle's)
Uint32 const kScriptedToolbar = SDL_EVENT_USER + 0x5C;   // input script "toolbar ITEM" (never pushed to SDL)
Uint32 const kScriptedZoom = SDL_EVENT_USER + 0x5D;      // input script "zoom FACTOR X Y" (lane C16)
Uint32 const kScriptedMapCheck = SDL_EVENT_USER + 0x5E;  // input script "mapcheck" (lane C16)
Uint32 const kScriptedDump = SDL_EVENT_USER + 0x5F;      // input script "dump" (lane C16)
Uint32 const kScriptedWindow = SDL_EVENT_USER + 0x60;    // input script "window W H|minimize|restore|maximize" (lane P48)
Uint32 const kScriptedExitGame = SDL_EVENT_USER + 0x61;  // input script "exitgame" (lane P106)
std::string window_dump_to;    // lane P21: the step server's screenshot file (ra2port_screenshot)
bool window_dump_now = false;   // the next present writes RA2_NATIVE_WINDOW_DUMP's picture whatever its period
void (*before_exit)() = nullptr;     // the app's settings (main.cpp)
// The last pointer position in game pixels (the trackpad hook's cursor).
float pointer_x = 0, pointer_y = 0;
// Trackpad motion not yet handed to the game (pixels), applied at the next frame.
float pan_dx = 0, pan_dy = 0;
Uint64 pan_last_ms = 0;
// The vertical pan the game did not take (no hook), as wheel notches.
float pan_wheel = 0;

// Mouse events the input script pushes carry this mouse id: their coordinates
// are already the game's (the presented surface's pixels).
SDL_MouseID const script_mouse = 0x5C5C;
SDL_KeyboardID const script_keyboard = 0x5C5E;   // scripted keys (lane P21: told apart from a player's under RA2_NATIVE_SCRIPT_ONLY)

// SDL keycodes to Win32 virtual keys (the subset the game binds).
int virtual_key(SDL_Keycode k)
{
    if (k >= SDLK_A && k <= SDLK_Z) return 'A' + (int)(k - SDLK_A);
    if (k >= SDLK_0 && k <= SDLK_9) return '0' + (int)(k - SDLK_0);
    if (k >= SDLK_F1 && k <= SDLK_F12) return 0x70 + (int)(k - SDLK_F1);
    switch (k) {
    case SDLK_BACKSPACE: return 0x08; case SDLK_TAB: return 0x09; case SDLK_RETURN: return 0x0D;
    case SDLK_LSHIFT: case SDLK_RSHIFT: return 0x10; case SDLK_LCTRL: case SDLK_RCTRL: return 0x11;
    case SDLK_LALT: case SDLK_RALT: return 0x12; case SDLK_PAUSE: return 0x13; case SDLK_CAPSLOCK: return 0x14;
    // Android's Back (SDL_ANDROID_TRAP_BACK_BUTTON, android/app's manifest; lane A1) is the game's Escape.
    case SDLK_ESCAPE: case SDLK_AC_BACK: return 0x1B; case SDLK_SPACE: return 0x20; case SDLK_PAGEUP: return 0x21;
    case SDLK_PAGEDOWN: return 0x22; case SDLK_END: return 0x23; case SDLK_HOME: return 0x24;
    case SDLK_LEFT: return 0x25; case SDLK_UP: return 0x26; case SDLK_RIGHT: return 0x27; case SDLK_DOWN: return 0x28;
    case SDLK_INSERT: return 0x2D; case SDLK_DELETE: return 0x2E;
    // The punctuation and keypad keys (Scout1236): the in-game chat line opens on
    // the backslash key too (Message_Input 0x00540C20), and ToAscii gives these
    // keys their characters.
    case SDLK_SEMICOLON: return 0xBA; case SDLK_EQUALS: return 0xBB; case SDLK_COMMA: return 0xBC;
    case SDLK_MINUS: return 0xBD; case SDLK_PERIOD: return 0xBE; case SDLK_SLASH: return 0xBF;
    case SDLK_GRAVE: return 0xC0; case SDLK_LEFTBRACKET: return 0xDB; case SDLK_BACKSLASH: return 0xDC;
    case SDLK_RIGHTBRACKET: return 0xDD; case SDLK_APOSTROPHE: return 0xDE;
    case SDLK_KP_ENTER: return 0x0D; case SDLK_KP_MULTIPLY: return 0x6A; case SDLK_KP_PLUS: return 0x6B;
    case SDLK_KP_MINUS: return 0x6D; case SDLK_KP_PERIOD: return 0x6E; case SDLK_KP_DIVIDE: return 0x6F;
    }
    if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return 0x61 + (int)(k - SDLK_KP_1);   // SDL orders KP_1..KP_9, then KP_0
    if (k == SDLK_KP_0) return 0x60;
    return 0;
}

LPARAM mouse_lparam(float x, float y) { return (LPARAM)(((int)y & 0xFFFF) << 16 | ((int)x & 0xFFFF)); }

// A window point converted to the game's pixels lies outside the picture when
// it is over a letterbox bar (fullscreen on a display of another aspect). The
// game reads the cursor as the screen's, so it is held on the picture's edge:
// at the display's edge the game sees its own screen edge and edge-scrolls.
void clamp_to_picture(float &x, float &y)
{
    if (tex_w <= 0 || tex_h <= 0) return;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > tex_w - 1) x = (float)(tex_w - 1);
    if (y > tex_h - 1) y = (float)(tex_h - 1);
}

// Fullscreen (Cmd+Return, Cmd+F, Alt+Return; README "Mac app"): a borderless
// window over the whole display (no Spaces animation, the menu bar and Dock
// hidden, so the top edge scrolls the map), the picture scaled to fit with
// its aspect kept. The mouse is confined to the window in fullscreen so the
// display's edges reach the game's edge scroll.
void apply_mouse_grab()
{
    if (!window) return;
    bool fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
    SDL_SetWindowMouseGrab(window, fullscreen);
}
// The fullscreen state as it was last changed, for the quit path (Scout1250). `save_app_settings`
// asks for the window's live state at exit and the window can already be gone by then -- measured:
// launched with `fullscreen=1`, never toggled, quit, and the settings file got `fullscreen=0`, so
// the player had to set it again at every start. Every change passes through set_fullscreen, and
// the window's own SDL_EVENT_WINDOW_ENTER/LEAVE_FULLSCREEN covers the rest, so the latch is as
// current as the window was.
bool fullscreen_latched = false;

void set_fullscreen(bool on)
{
    if (!window) return;
    SDL_SetWindowFullscreen(window, on);
    fullscreen_latched = on;
    SDL_SyncWindow(window);
    apply_mouse_grab();
    fprintf(stderr, "host: %s\n", on ? "fullscreen" : "windowed");
}
bool is_fullscreen() { return window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0; }

// The window in points for a game resolution: the game's pixels at one
// point each (two device pixels on a Retina display), smaller only when that
// does not fit the display's usable area.
int render_scale = 1;                       // the game's screen to the window's (lane C16; update_layout_scaled)
extern "C" int ra2_enh_render_scale(void);
extern "C" int ra2_enh_sidebar_height(int screen_height);   // enhancements.cpp: the sidebar surface's rows (widescreen)
extern "C" int ra2_enh_sidebar_rows_for(int screen_height); // enhancements.cpp: the same, nothing noted or logged (P100)
extern "C" int ra2_enh_dialog_screen(void);   // platform/sdl/enhancements.cpp: in-play dialogs at the window's size (C16)
// Widescreen (lane Y8; link/native_widescreen.cpp): the Mac app's game mode follows its window, so
// after the window's first size the game's mode changes never resize the window.
bool widescreen = false;            // the Mac app (not a touch host); RA2_NATIVE_WIDESCREEN=1 in tests
bool window_sized = false;          // fit_window has given the window its first size
bool widescreen_own_change = false; // the next new picture size is widescreen's own (not the player's lines)
int widescreen_lines = 0;           // the lines the player chose (the mode's height before widescreen widened it)
Uint64 window_resized_ms = 0;       // the window's last resize (a change waits until it has settled)
bool widescreen_on()
{
    // RA2_NATIVE_WIDESCREEN=1 turns it on for a test run, =0 off for an app-mode test of the
    // window's own layout (native-enhancements-newgame: the window widened for the sidebar column).
    static const char *env = getenv("RA2_NATIVE_WIDESCREEN");
    if (env && *env == '0') return false;
    return widescreen || (env && *env == '1');
}
void fit_window(int width, int height)
{
    // Whether the split layout applies to this picture is noted first, also in fullscreen (lane
    // C18): present_now compares it with ra2_enh_sidebar_split each present, and in fullscreen (the
    // iOS app always) it stayed false, so every present laid the picture out again (the Duo's log:
    // the play layout logged at every frame).
    double ratio = 1.0;
    split_fitted = ra2_enh_sidebar_split(height, &ratio);
    if (!window || is_fullscreen()) return;
    if (widescreen_on() && window_sized) return;     // the window is the player's: the mode follows it
    window_sized = true;
    int w = width, h = height;
    // The split layout's window: the map at one point per pixel, the sidebar column larger.
    if (split_fitted) w = (int)(width - kSidebarWidth + kSidebarWidth * ratio + 0.5);
    // A render scale (lane C16): the window the screen's own size before it was scaled (the map
    // column and the height above the command bar render_scale times smaller), with the sidebar
    // column at its interface size.
    int r = ra2_enh_render_scale();
    if (r > 1) {
        h = (height - 32) / r + 32;
        double side = split_fitted ? kSidebarWidth * ratio / r : kSidebarWidth;
        w = (int)((width - kSidebarWidth) / r + side + 0.5);
    }
    // RA2_NATIVE_WINDOW_ZOOM=<factor> (tests): the window that many times the picture, so
    // the picture is scaled (tests/enhancements_frames.py compares the scaling modes).
    static const double zoom = getenv("RA2_NATIVE_WINDOW_ZOOM") ? atof(getenv("RA2_NATIVE_WINDOW_ZOOM")) : 0.0;
    if (zoom > 0) {
        w = (int)(w * zoom);
        h = (int)(h * zoom);
    }
    // RA2_NATIVE_WINDOW_SIZE=<w>x<h> (tests): the window keeps that size in points over the game's
    // own mode changes too (lane N28: a phone-shaped window for the menus' layout ctest).
    if (const char *v = getenv("RA2_NATIVE_WINDOW_SIZE")) {
        int ew = 0, eh = 0;
        if (sscanf(v, "%dx%d", &ew, &eh) == 2 && ew > 0 && eh > 0) {
            w = ew;
            h = eh;
        }
    }
    SDL_Rect usable;
    SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    if (display && SDL_GetDisplayUsableBounds(display, &usable) && usable.w > 0 && usable.h > 0) {
        int max_w = usable.w, max_h = usable.h - 28;     // the title bar
        if (w > max_w || h > max_h) {
            double scale = SDL_min((double)max_w / w, (double)max_h / h);
            w = (int)(w * scale);
            h = (int)(h * scale);
        }
    }
    SDL_SetWindowSize(window, w, h);
}

struct Deferred { const void *pixels; int width, height, pitch; };
std::atomic<bool> deferred_pending{false};
Deferred deferred;
Uint64 last_present_ms = 0;
SDL_Mutex *deferred_lock = nullptr;

void sync_toolbar();
void toolbar_tapped(int i);
void pencil_squeezed(int phase, bool hovering, double wx, double wy);
// The main menu's idle steps for the app (main.cpp, ra2_sdl_host_main_menu_handler): a restart for a mod chosen on the
// Enhancements page waits for the main menu, the one screen the game can end from.
void (*main_menu_idle)() = nullptr;
void keys_button_tapped();
void show_controls();
void press_escape();
void set_attack_move(bool on);
void sync_toolbar();
hostos::Rect keys_rect();
bool drawable_waiting = false;   // the window's drawable had no size at the last present (lane P32)
void redraw();
// The layout's log line, written when it differs from the last one (lane C18: a layout made
// again with the same result logs nothing, so one that changes for a frame shows in the log).
void log_layout(const char *format, ...) __attribute__((format(printf, 1, 2)));
void log_layout(const char *format, ...)
{
    static char last[256];
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (strcmp(line, last) == 0) return;
    snprintf(last, sizeof last, "%s", line);
    fprintf(stderr, "%s", line);
}
float pixel_density()
{
    int ww = 0, wh = 0, pw = 0, ph = 0;
    if (!window || !SDL_GetWindowSize(window, &ww, &wh) || !SDL_GetWindowSizeInPixels(window, &pw, &ph) || ww <= 0) return 1.0f;
    return (float)pw / (float)ww;
}
// The menus' presentation (Menu fill: the panel centred, at the picture's scale or scaled to fit, the bands black or
// blurred) is also the loading screen's (lane P100, user report 2026-12-03 from the Mac: "the loading screen doesn't
// follow the scale setting": with Scale to fit the menus filled the window and the mission's or skirmish's loading
// screen, LoadProgressManager's 800x600 picture centred on the screen as the menus' panel, was shown at the picture's
// scale, small in the middle). Not during a movie or in play.
bool menu_like()
{
    if (ra2port::movie_playing() || ra2_enh_game_in_play()) return false;
    return ra2port_menu_shown() || ra2_enh_loading_shown();
}
// The in-play dialogs laid out in a box at the screen's top left (lane P100: the in-game menu at a widescreen mode or
// 1280x1024; ra2/glue/zoom_native.inc RB_Dialog_Screen): shown centred as the menus' panel.
bool dialog_box_shown(int *w, int *h)
{
    if (!ra2_enh_dialog_box(w, h) || !ra2_enh_game_in_play() || !ra2port_menu_shown() || ra2port::movie_playing()) return false;
    return *w <= pic_w && *h <= pic_h;
}
// The split layout applies in play only (C11, user report 2026-11-13): the sidebar surface is
// made shorter from the start (the next game's interface size), but the menus, the movies
// (the Movies menu's, a mission's briefing) and the loading and score screens draw over the
// whole picture. Before, only a shown dialog turned the split off, so a movie played from the
// Movies menu (no dialog shown while it plays) was cut at the sidebar's edge and its right
// part drawn lower down and larger, in the sidebar column.
bool split_wanted(double *ratio)
{
    *ratio = 1.0;
    if (ra2port_menu_shown() || ra2port::movie_playing() || !ra2_enh_game_in_play()) return false;
    return ra2_enh_sidebar_split(pic_h, ratio);
}
// The layout with a render scale above 1 (lane C16): the game's screen is render_scale times the
// window's in its map column and above the command bar (its 168 sidebar columns and 32 command bar rows
// keep their sizes). In play (no dialog up, no movie) the map is shown through the zoom (the game's
// zoom is render_scale times the player's; 1 is the player's 0.5x, the art's own pixels), the command
// bar's left part and the sidebar render_scale times larger, so the window holds what it held without
// it. Elsewhere (the menus, dialogs, movies, loading and score screens, all centred on the screen) the
// screen's centre, the window's size at render_scale's divided size, is shown at the window's scale:
// the picture's rectangle is the whole screen at that scale, larger than the window (the drawing
// clips; the mouse maps through it as ever). True when it laid the picture out.
bool update_layout_scaled()
{
    const int r = render_scale, kCmd = 32;
    double nominal_w = (pic_w - kSidebarWidth) / (double)r + kSidebarWidth, nominal_h = (pic_h - kCmd) / (double)r + kCmd;
    int full[4];
    bool play = split_on && ra2_enh_tactical_rect(full);
    if (!play) {
        double scale = SDL_min(usable.w / nominal_w, usable.h / nominal_h);
        split_on = zoom_on = false;
        split_scale = scale;
        if (ra2_enh_dialog_screen()) {
            // The in-play dialogs laid out at the window's size at the screen's top left (lane C16,
            // link/native_map_zoom.cpp Native_Dialog_Screen): that part at the window's scale, as the
            // original at the window's size. In a box when the window's size is not one their art fits
            // (lane P100): the box centred, as large as the window holds with Menu fill's Scale to fit.
            double dw = nominal_w, dh = nominal_h;
            int bw = 0, bh = 0;
            bool boxed = dialog_box_shown(&bw, &bh);
            if (boxed) {
                dw = bw;
                dh = bh;
                if (menu_scale_fit || ra2_enh_large_dialogs()) scale = SDL_min(usable.w / dw, usable.h / dh);
            }
            double px = usable.x + (usable.w - dw * scale) / 2, py = usable.y + (usable.h - dh * scale) / 2;
            picture = boxed ? hostos::Rect{px, py, pic_w * scale, pic_h * scale} : hostos::Rect{px, py, nominal_w * scale, nominal_h * scale};
            regions.clear();
            // Only that part is shown (lane N20): with a Game interface size the window is wider than the
            // part, and the rest of the screen (the last game frame past the dialogs) showed beside it.
            regions.push_back(Region{0, 0, dw, dh, px, py, dw * scale, dh * scale});
            log_layout("host: layout: in-play dialogs at %.0fx%.0f%s, the screen's top left\n", dw, dh, boxed ? " in a box" : "");
            if (system_toolbar) hostos::keys_button_place(keys_rect());
            return true;
        }
        int d[4];
        if (ra2_enh_game_in_play() && ra2port_menu_shown() && !ra2port::movie_playing() && ra2port_top_dialog_rect(d)) {
            // A dialog in play (the in-game menu and the dialogs it opens). The game lays it out for
            // its larger screen: the menu's backdrop at the map column's top left at its own size,
            // its buttons in the sidebar column (at the top, Resume at the bottom of the column),
            // the command bar's left part at the bottom, and the dialogs it opens at the map
            // column's centre. Shown as the window's layout: a window's size of the map column
            // (the backdrop, or the part around the dialog on top), the command bar's left part,
            // and the sidebar column's top and bottom.
            double map_w = pic_w - kSidebarWidth, map_h = pic_h - kCmd;
            double cw = map_w / r, ch = map_h / r;
            double sx = 0, sy = 0;
            if (d[2] < map_w || d[3] < map_h) {
                sx = SDL_clamp(d[0] + d[2] / 2.0 - cw / 2, 0.0, map_w - cw);
                sy = SDL_clamp(d[1] + d[3] / 2.0 - ch / 2, 0.0, map_h - ch);
            }
            double px = usable.x + (usable.w - nominal_w * scale) / 2, py = usable.y + (usable.h - nominal_h * scale) / 2;
            picture = hostos::Rect{px, py, nominal_w * scale, nominal_h * scale};
            regions.clear();
            auto add = [](double sx, double sy, double sw, double sh, double dx, double dy, double dw, double dh) {
                if (sw > 0 && sh > 0 && dw > 0 && dh > 0) regions.push_back(Region{sx, sy, sw, sh, dx, dy, dw, dh});
            };
            const double bottom = 100;   // the sidebar column's bottom rows (the Resume button)
            double top = nominal_h - bottom;
            if (sx == 0 && sy == 0) {
                // The menu's own screens (Save, Load, Game Controls) keep its backdrop at the top left
                // and centre their controls in the map column: with controls there (above the command
                // bar, whose own controls keep their place) past the backdrop's window, the window's
                // size at the map column's centre is shown (where the original puts them at the
                // window's size; the backdrop's lower right quarter shows behind them).
                int c[64][4];
                int n = ra2port_top_dialog_controls(c, 64);
                for (int i = 0; i < n; ++i) {
                    if (c[i][0] >= map_w || c[i][1] >= map_h || (c[i][0] + c[i][2] <= cw && c[i][1] + c[i][3] <= ch)) continue;
                    sx = (map_w - cw) / 2;
                    sy = (map_h - ch) / 2;
                    break;
                }
            }
            add(sx, sy, cw, ch, px, py, cw * scale, ch * scale);
            add(0, map_h, cw, kCmd, px, py + ch * scale, cw * scale, kCmd * scale);
            add(map_w, 0, kSidebarWidth, top, px + cw * scale, py, kSidebarWidth * scale, top * scale);
            add(map_w, pic_h - bottom, kSidebarWidth, bottom, px + cw * scale, py + top * scale, kSidebarWidth * scale, bottom * scale);
            log_layout("host: layout: dialog in play %dx%d at %d,%d: map column from %.0f,%.0f\n", d[2], d[3], d[0], d[1], sx, sy);
            if (system_toolbar) hostos::keys_button_place(keys_rect());
            return true;
        }
        double cx = usable.x + usable.w / 2, cy = usable.y + usable.h / 2;
        // Menu fill's Scale to fit (lane N28, user report 2026-11-21 from the Duo: Red Alert 2's menus
        // letterboxed on all four sides with Zoom gestures on): the 800x600 menu at the screen's centre
        // as large as the window holds, as update_layout shows it without a render scale.
        bool fit = menu_scale_fit && menu_like() && pic_w >= 800 && pic_h >= 600;
        if (fit) scale = SDL_min(usable.w / 800, usable.h / 600);
        picture = hostos::Rect{cx - pic_w * scale / 2, cy - pic_h * scale / 2, pic_w * scale, pic_h * scale};
        regions.clear();
        if (fit)
            log_layout("host: layout: menu %dx%d at the scale of 800x600: picture %.0f,%.0f %.0fx%.0f in %.0fx%.0f\n", pic_w, pic_h,
                       picture.x, picture.y, picture.w, picture.h, usable.w, usable.h);
        else
            log_layout("host: layout: the screen's centre at %.3f (render scale %d)\n", scale, r);
        if (system_toolbar) hostos::keys_button_place(keys_rect());
        return true;
    }
    double map_w = pic_w - kSidebarWidth, tac_h = full[1] + full[3], cmd = pic_h - tac_h;
    double rows = (pic_h + kCmd * (r - 1)) / split_ratio;
    double W = map_w + kSidebarWidth * split_ratio, H = tac_h + cmd * r;
    double scale = SDL_min(usable.w / W, usable.h / H);
    split_scale = scale;
    double px = usable.x + (usable.w - W * scale) / 2, py = usable.y + (usable.h - H * scale) / 2;
    picture = hostos::Rect{px, py, W * scale, H * scale};
    regions.clear();
    auto add = [](double sx, double sy, double sw, double sh, double dx, double dy, double dw, double dh) {
        if (sw > 0 && sh > 0 && dw > 0 && dh > 0) regions.push_back(Region{sx, sy, sw, sh, dx, dy, dw, dh});
    };
    // The map (the zoom region first: map_anchor takes it): the part shown, or the whole tactical area.
    if (zoom_on) add(zoom_show[0], zoom_show[1], zoom_show[2], zoom_show[3], px + full[0] * scale, py + full[1] * scale, full[2] * scale, full[3] * scale);
    else add(full[0], full[1], full[2], full[3], px + full[0] * scale, py + full[1] * scale, full[2] * scale, full[3] * scale);
    // The command bar's left part, render_scale times larger, under the map.
    add(0, tac_h, map_w / r, cmd, px, py + tac_h * scale, map_w * scale, cmd * r * scale);
    add(map_w, 0, kSidebarWidth, rows, px + map_w * scale, py, kSidebarWidth * split_ratio * scale, rows * split_ratio * scale);
    const Region &side = regions.back();
    log_layout("host: layout: map zoom %.3f (render scale %d), sidebar %.1f,%.1f %.1fx%.1f\n", map_zoom / r, r, side.dx, side.dy,
               side.dw, side.dh);
    if (system_toolbar) hostos::keys_button_place(keys_rect());
    return true;
}

// The screen's rounded corners (the user's iPhone 16 Pro Max, 2026-12-19: Native touch's credits, its last cameo row and
// the bar's handle cut by them): a phone in landscape whose system keeps both a side and a bottom inset (SDL's safe
// area) has corners about as round as the side inset; 0 elsewhere (the Mi 9: no bottom inset; iPads; the Mac). In
// usable-area units. The map still takes the whole window; only Native touch's pieces keep clear.
double corner_radius()
{
    // Tests: RA2_NATIVE_TEST_CORNER_RADIUS=<points> stands for a phone's rounded corners on a window without them.
    if (const char *v = getenv("RA2_NATIVE_TEST_CORNER_RADIUS")) return atof(v) * units_per_point();
    SDL_Rect safe;
    int win_w = 0, win_h = 0;
    if (!window || !SDL_GetWindowSafeArea(window, &safe) || !SDL_GetWindowSize(window, &win_w, &win_h) || win_w <= 0 || win_h <= 0) return 0;
    double side = SDL_max(safe.x, win_w - (safe.x + safe.w)), bottom = win_h - (safe.y + safe.h);
    if (side <= 0 || bottom <= 0) return 0;
    return side * usable.w / win_w;
}
// How far in from the side a point d from the top or bottom edge must be to clear a corner of radius r.
double corner_clear(double r, double d)
{
    if (r <= 0 || d >= r) return 0;
    double e = r - SDL_max(0.0, d);
    return r - SDL_sqrt(r * r - e * e);
}
// The games' message list (Session.Messages, drawn at the map's top left; the user's iPhone 2026-12-20: its first
// line cut by the rounded corner): how far in (dx) and down (dy) in game pixels it starts, for a map view tac (game
// pixels, the command bar's 32 rows below it) on this window; 0, 0 without rounded corners (corner_radius). The first
// line's top 10 points below the screen's top, in from the corner as far as the curve needs there.
bool nt_glass();
void message_inset(int tac_x, int tac_y, int tac_w, int tac_h, int *dx, int *dy)
{
    *dx = *dy = 0;
    const double r = corner_radius();
    if (r <= 0 || tac_w <= 0 || tac_h <= 0) return;
    const double k = units_per_point(), rows = tac_y + tac_h + 32.0, cols = tac_x + tac_w + (double)kSidebarWidth;
    // Window units per game pixel, as update_layout shows play: Native touch's map at its height less the bar (Solid),
    // else the whole picture fitted (centred across when the height decides).
    double s, left = usable.x;
    if (touch_ui && ra2_enh_phone_bar() == 3) {
        s = (usable.h - (nt_glass() ? 0 : 40 * k)) / (rows - 32);
    } else {
        s = SDL_min(usable.w / cols, usable.h / rows);
        left += SDL_max(0.0, (usable.w - cols * s) / 2);
    }
    if (s <= 0) return;
    const double top = 10 * k;                                   // the first line's top, below the screen's
    const double map_top = usable.y + tac_y * s, map_left = left + tac_x * s;
    const double down = SDL_max(0.0, usable.y + top - map_top);
    const double in = SDL_max(0.0, usable.x + corner_clear(r, top) - (map_left + 3 * s));
    *dx = (int)SDL_ceil(in / s);
    *dy = (int)SDL_ceil(down / s);
    static int logged_dx = -1, logged_dy = -1;
    if (*dx != logged_dx || *dy != logged_dy) {
        logged_dx = *dx;
        logged_dy = *dy;
        fprintf(stderr, "host: rounded corners (%.0f points): the message list %d,%d game pixels in\n", r / k, *dx, *dy);
    }
}
// Native touch's panel (lane A3): at the usable area's right, panel_w wide, top to bottom in the original's order.
template <typename Add>
void layout_native(const int *lay, int slots, double panel_w, Add add)
{
    const double k = units_per_point(), m = 4 * k;
    const double X = usable.x + usable.w - panel_w, W = panel_w, Y = usable.y, H = usable.h;
    np.panel = hostos::Rect{X, Y, W, H};
    // Rounded corners: the contents a little lower and narrower (their right side in from the screen's edge), so the
    // top and bottom rows clear the curve 20 points from the edge.
    const double cr = corner_radius(), edge = cr > 0 ? SDL_max(20 * k, m) : m, right_in = corner_clear(cr, edge);
    double y = Y + edge, iw = W - 2 * m - right_in;
    // The header: the game's Diplomacy (Briefing in a campaign) button at the left (the sidebar's own, above its radar,
    // that Native touch covers), the credits at the right.
    np.status = hostos::Rect{X + m, y, 34 * k, 24 * k};
    np.credits = hostos::Rect{X + m + 34 * k + m, y, iw - 34 * k - m, 24 * k};
    y += 24 * k + m;
    int info[12] = {0};
    bool have = ra2_native_sidebar_info(info) && info[2] > 0 && info[3] > 0;
    info[0] += pic_w - kSidebarWidth;   // the radar's place is the sidebar's own (RadarClass: 140x108 at most)
    // The radar's well: the panel's width, a little over half as tall; the radar's picture fitted in it, its aspect kept.
    double radar_h = SDL_floor(iw * 0.56);
    np.radar = hostos::Rect{X + m, y, iw, radar_h};
    if (have) {
        double f = SDL_min((iw - 4 * k) / info[2], (radar_h - 4 * k) / info[3]);
        add(info[0], info[1], info[2], info[3], X + m + (iw - info[2] * f) / 2, y + (radar_h - info[3] * f) / 2, info[2] * f, info[3] * f);
    }
    y += radar_h + m;
    np.power = hostos::Rect{X + m, y, iw, 12 * k};
    y += 12 * k + m;
    const double row = 34 * k, bw3 = (iw - 2 * m) / 3, bw4 = (iw - 3 * m) / 4;
    for (int i = 0; i < 3; ++i) np.buttons[i] = hostos::Rect{X + m + i * (bw3 + m), y, bw3, row};
    y += row + m;
    for (int i = 0; i < 4; ++i) np.tabs[i] = hostos::Rect{X + m + i * (bw4 + m), y, bw4, row};
    y += row + m;
    // The cameo cells, two across at the game's 60x48 (as large as the width allows), as many rows as fit.
    double aspect = slots > 0 && lay[14] > 0 && lay[15] > 0 ? (double)lay[15] / lay[14] : 48.0 / 60;
    // Clear of the screen's foot: 10 points (a phone's rounded corners; the Mi 9 clipped the last row's foot), more if
    // the system keeps a bottom inset (SDL_GetWindowSafeArea).
    double foot = SDL_max(10 * k, cr > 0 ? edge : 0);
    SDL_Rect safe;
    int win_w = 0, win_h = 0;
    if (window && SDL_GetWindowSafeArea(window, &safe) && SDL_GetWindowSize(window, &win_w, &win_h) && win_h > 0)
        foot = SDL_max(foot, (win_h - (safe.y + safe.h)) * k * (usable.h / win_h) / k);
    // The scroll column (the user): at the panel's right, Up over Down, each a row and a half tall; the cells' pair at
    // the left, only as much narrower as the column needs.
    const double scroll_w = 24 * k;
    double cw = SDL_min((iw - m) / 2, (iw - scroll_w - 2 * m) / 2), ch = cw * aspect, avail = Y + H - foot - y;
    // As many rows as fit with cells at least 56 points wide; the cells then as large as those rows allow.
    int rows = (int)((avail + m) / (56 * k * aspect + m));
    if (rows < 1) rows = 1;
    ch = SDL_min(ch, (avail - (rows - 1) * m) / rows);
    double cell_w = ch / aspect, cx = X + m + SDL_max(0.0, (iw - scroll_w - 2 * m) / 2 - cell_w);   // the pair against the column
    cw = cell_w;
    {
        double col_x = X + m + iw - scroll_w, col_h = rows * ch + (rows - 1) * m, half = (col_h - m) / 2;
        np.scroll[0] = hostos::Rect{col_x, y, scroll_w, half};
        np.scroll[1] = hostos::Rect{col_x, y + half + m, scroll_w, half};
    }
    ra2_enh_set_cameo_rows(rows);
    int shown = SDL_min(slots, rows * 2);
    for (int s = 0; s < shown && s < 24; ++s) {
        const int *b = lay + 12 + 4 * s;
        np.cells[s] = hostos::Rect{cx + (s % 2) * (cw + m), y + (s / 2) * (ch + m), cw, ch};
        add(b[0], b[1], b[2], b[3], np.cells[s].x, np.cells[s].y, cw, ch);
    }
    np.cells_shown = shown;
    native_laid = panel_laid = true;
    log_layout("host: layout: native touch sidebar %.0f,%.0f %.0fx%.0f: radar %d,%d %dx%d at %.0fx%.0f, %d cameo rows (%d of %d slots), cells %.0fx%.0f\n",
               X, Y, W, H, info[0], info[1], info[2], info[3], iw, radar_h, rows, shown, slots, cw, ch);
}
// Native touch's command bar (lane A3): one continuous bar bar_h tall along the bottom left, our art, in one row of
// cells the same size: the handle at its left end (over the game's thumb, which takes its taps), the game's command
// buttons (each a region of the picture, its frame cut off and its icon added onto the bar so the icon's black falls
// away: its own art and its own clicks), a thin divider, then the touch controls (toggle_rect: Fire, Move, Add, Keys,
// Esc) drawn as icons in the same weight. Closed by the handle, the handle alone is there.
// The game's command buttons are 52x32 pictures with a frame of lines at the
// top and bottom; kBarCut is what is cut away (left, top, right, bottom game pixels) to leave the icon.
constexpr int kBarCut[4] = {2, 8, 2, 6};
template <typename Add>
void layout_native_bar(double bar_h, double right, Add add)
{
    const double k = units_per_point(), pad = 4 * k, div = 9 * k;
    int r[4 * 16];
    int n = ra2_native_command_bar_buttons(r, 16);
    np.bar_buttons = n;
    np.bar_open = n > 1;
    // The thumb is listed last; the commands' buttons left to right.
    int thumb = n - 1, order[16], ng = 0;
    for (int i = 0; i < n - 1; ++i) order[ng++] = i;
    std::sort(order, order + ng, [&](int a, int b) { return r[4 * a] < r[4 * b]; });
    // Rounded corners: the handle in from the left corner as far as its foot needs (corner_radius).
    const double x0 = usable.x + corner_clear(corner_radius(), pad), y0 = usable.y + usable.h - bar_h, ch = bar_h - 2 * pad;
    const int cells = ng + 8;
    double cw = np.bar_open ? SDL_min(64 * k, (right - x0 - pad - ch - 2 * div - pad) / cells) : 0;
    np.handle = hostos::Rect{x0 + pad, y0 + pad, ch, ch};
    if (thumb >= 0) {
        const int *b = r + 4 * thumb;
        np.handle_region = (int)regions.size();
        regions.push_back(Region{(double)b[0], (double)b[1], (double)b[2], (double)b[3], np.handle.x, np.handle.y, np.handle.w, np.handle.h, 1});
    } else np.handle_region = -1;
    double x = np.handle.x + np.handle.w;
    np.divider[0] = hostos::Rect{x, y0 + pad, div, ch};
    x += div;
    double c = 0;
    np.game_count = 0;
    for (int j = 0; j < ng && np.bar_open; ++j) {
        const int *b = r + 4 * order[j];
        double sw = b[2] - kBarCut[0] - kBarCut[2], sh = b[3] - kBarCut[1] - kBarCut[3];
        np.game_cells[j] = hostos::Rect{x, y0 + pad, cw, ch};
        np.cell_region[j] = -1;
        if (sw > 0 && sh > 0) {
            np.cell_region[j] = (int)regions.size();
            c = SDL_min(cw * 0.86 / sw, ch * 0.8 / sh);
            double dw = sw * c, dh = sh * c;
            regions.push_back(Region{(double)b[0] + kBarCut[0], (double)b[1] + kBarCut[1], sw, sh, x + (cw - dw) / 2, y0 + pad + (ch - dh) / 2, dw, dh, 2});
        }
        np.game_count = j + 1;
        x += cw;
    }
    np.divider[1] = hostos::Rect{x, y0 + pad, div, ch};
    x += div;
    for (int i = 0; i < 8; ++i) np.ext_buttons[i] = np.bar_open ? hostos::Rect{x + i * cw, y0 + pad, cw, ch} : hostos::Rect{0, 0, 0, 0};
    np.bar = np.bar_open ? hostos::Rect{x0, y0, right - x0, bar_h} : hostos::Rect{x0, y0, ch + 2 * pad, bar_h};
    np.ext = np.bar;
    (void)add;
    log_layout("host: layout: native touch bar: %d of the bar's buttons (the first %dx%d), icons at %.2f points a pixel, cells %.0fx%.0f, %s\n", ng,
               ng ? r[4 * order[0] + 2] : 0, ng ? r[4 * order[0] + 3] : 0, c / k, cw, ch, np.bar_open ? "open" : "closed");
}
bool region_to_game(float wx, float wy, float *gx, float *gy);   // below
bool touch_snap(float *x, float *y);                              // below
int strip_at(float wx, float wy);                                 // below
extern const char *const kStripLabels[];                          // below
// RA2_NATIVE_BAR_CHECK=1 (tests: native-touch-bar-taps): each of Native touch's bar cells, at its centre and near its
// four corners, taken through region_to_game and the touch snap as a tap there is, must land on that cell's button of
// the game's bar (the user's Mi 9: taps went to the wrong buttons). One line a cell, "ok" or "WRONG".
void native_bar_check()
{
    const char *e = SDL_getenv("RA2_NATIVE_BAR_CHECK");
    if (!e || *e != '1' || !np.bar_open) return;
    int r[4 * 16];
    int n = ra2_native_command_bar_buttons(r, 16), order[16], ng = 0;
    for (int i = 0; i < n - 1; ++i) order[ng++] = i;
    std::sort(order, order + ng, [&](int a, int b) { return r[4 * a] < r[4 * b]; });
    for (int j = 0; j < np.game_count && j < ng; ++j) {
        const hostos::Rect &c = np.game_cells[j];
        const int *b = r + 4 * order[j];
        const float fx[5] = {0.5f, 0.08f, 0.92f, 0.08f, 0.92f}, fy[5] = {0.5f, 0.08f, 0.08f, 0.92f, 0.92f};
        bool ok = true;
        float cx = 0, cy = 0;
        for (int k = 0; k < 5; ++k) {
            float gx = 0, gy = 0;
            region_to_game((float)(c.x + c.w * fx[k]), (float)(c.y + c.h * fy[k]), &gx, &gy);
            touch_snap(&gx, &gy);
            if (k == 0) cx = gx, cy = gy;
            if (gx < b[0] || gx >= b[0] + b[2] || gy < b[1] || gy >= b[1] + b[3]) ok = false;
        }
        fprintf(stderr, "host: native bar check: cell %d at %.0f,%.0f -> %.0f,%.0f, button %d,%d %dx%d: %s\n", j, c.x + c.w / 2,
                c.y + c.h / 2, cx, cy, b[0], b[1], b[2], b[3], ok ? "ok" : "WRONG");
    }
    // The panel's drawn buttons: the tabs, Repair, Sell, Power, the scroll column and the Diplomacy/Briefing button, each
    // at its centre and near its corners, must be that button (strip_at's item).
    for (int item = 0; item < 12; ++item) {
        if (item == 7 || item == 8) continue;   // the old panel's page buttons: not in Native touch
        const hostos::Rect &c = item < 4 ? np.tabs[item] : item < 7 ? np.buttons[item - 4] : item < 11 ? np.scroll[item - 9] : np.status;
        const float fx[5] = {0.5f, 0.1f, 0.9f, 0.1f, 0.9f}, fy[5] = {0.5f, 0.1f, 0.1f, 0.9f, 0.9f};
        bool ok = c.w > 0 && c.h > 0;
        for (int k = 0; k < 5 && ok; ++k)
            if (strip_at((float)(c.x + c.w * fx[k]), (float)(c.y + c.h * fy[k])) != item) ok = false;
        fprintf(stderr, "host: native panel check: %s at %.0f,%.0f %.0fx%.0f: %s\n", kStripLabels[item], c.x, c.y, c.w, c.h, ok ? "ok" : "WRONG");
    }
}
void update_layout()
{
    layout_dirty = false;
    if (!window) return;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    usable = hostos::Rect{0, 0, (double)ww, (double)wh};
    void *native = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
#ifdef __ANDROID__
    native = window;     // hostos::usable_rect: the window less the cut-out and rounded corners (lane A3)
#endif
    hostos::Rect r;
    bool device = native && hostos::usable_rect(native, &r);
    if (device && r.w > 0 && r.h > 0) usable = r;
    // Folded (the iPhone Duo's outer display) or upright: too small for the game. (The
    // Duo's inner display in landscape leaves about 594x432 points clear in the Simulator.)
    bool was = folded;
    folded = device && (usable.w < 480 || usable.h < 320 || usable.w < usable.h);
    if (folded != was) fprintf(stderr, "host: usable area %.0fx%.0f points: %s\n", usable.w, usable.h, folded ? "too small (folded?): pause" : "fits");
    if (touch_ui && !system_toolbar && native) {
        static const hostos::ToolbarItem items[kToggleCount] = {
            {"scope", "Fire"}, {"arrow.up.and.down.and.arrow.left.and.right", "Move"},
            {"plus.square.on.square", "Add"}, {"target", "A-Move"},
            {"shield", "Guard"},
            {"keyboard", "Keys"}, {"escape", "Esc"},
            {"stop.circle", "Stop"}, {"arrow.up.left.and.arrow.down.right", "Scatter"}, {"house", "Base"},
            {"rectangle.dashed", "Select"}, {"xmark.circle", "Clear"}, {"person.3", "All"}};
        system_toolbar = hostos::toolbar_create(native, items, kToggleCount, toolbar_tapped);
        if (system_toolbar) hostos::skip_button_create(native, press_escape);
        if (system_toolbar) hostos::pencil_squeeze_watch(native, pencil_squeezed);
        if (system_toolbar) hostos::keys_button_create(native, keys_button_tapped);
        if (system_toolbar) {
            // Made visible: set to the controls shown now (show_controls follows each change).
            hostos::toolbar_show(controls == Controls::play);
            hostos::keys_button_show(controls == Controls::menu);
            hostos::skip_button_show(controls == Controls::movie);
            sync_toolbar();
        }
    }
    if (system_toolbar) hostos::toolbar_place(usable);
    // Split (Game interface size): in play with no dialog up and a sidebar surface shorter
    // than the screen. Dialogs in play draw over the whole picture, which is then shown whole.
    split_ratio = 1.0;
    split_on = split_wanted(&split_ratio);
    // Zoom (Map zoom): in play, no dialog up, no movie playing, the view smaller than the
    // tactical area. The picture keeps its size and base scale; only the view is shown larger.
    zoom_on = !ra2port_menu_shown() && !ra2port::movie_playing() && ra2_enh_map_shown(pic_w, pic_h, zoom_show, zoom_full);
    zoom_generation = ra2_enh_map_generation();
    map_zoom = zoom_on ? (double)zoom_full[2] / zoom_show[2] : 1.0;
    // The render scale (lane C16, Zoom gestures: the game's screen twice the window's in its map
    // column and above the command bar; link/native_map_zoom.cpp Native_Render_Size).
    render_scale = ra2_enh_render_scale();
    if (render_scale > 1 && update_layout_scaled()) return;
    double pw = split_on ? pic_w - kSidebarWidth + kSidebarWidth * split_ratio : pic_w;
    // The menus' size (lane Y11b, user rule 2026-11-17: the original by default, filling as an
    // enhancement). By default each game as its original: Red Alert 2 runs its menus at the game
    // resolution with the 800x600 menu centred (game.exe 0x005115F0); Yuri's Revenge runs them in a
    // separate 800x600 display mode, GameOptionsClass::ShellWidth x ShellHeight (gamemd.exe WinMain
    // 0x006BDB7E-0x006BDB90), so its menu fills the screen as the picture does. Menu fill's Scale to
    // fit shows the 800x600 menu as large as the window holds, keeping its aspect, in both games (the
    // rest of a larger screen, black, overflows the window and is cut). Menus only, not during a movie
    // or in play.
    double fit_w = pw, fit_h = pic_h;
    if (menu_scale_fit && !split_on && !zoom_on && menu_like() && pic_w >= 800 && pic_h >= 600) {
        fit_w = 800;
        fit_h = 600;
    }
    double scale = SDL_min(usable.w / fit_w, usable.h / fit_h);
    // Native touch (lane A3): in play, no dialog up; the map at the left at the height's scale, the panel right.
    int panel_layout[12 + 4 * 24];
    int panel_slots = -1;
    int no_box_w = 0, no_box_h = 0;
    double panel_w = touch_ui ? ra2_enh_panel_points() * units_per_point() : 0;
    bool panel = panel_w > 0 && !split_on && ra2_enh_game_in_play() && !ra2port_menu_shown() && !ra2port::movie_playing() &&
                 !dialog_box_shown(&no_box_w, &no_box_h) && (panel_slots = ra2_native_sidebar_layout(panel_layout, 24)) >= 0;
    const bool native_on = panel && ra2_enh_phone_bar() == 3;
    const double bar_h = native_on ? 40 * units_per_point() : 0;
    // Glass: the bar over the map's foot (seen through it), the map the whole height.
    if (native_on) scale = SDL_min((usable.w - panel_w) / (pic_w - kSidebarWidth), (usable.h - (nt_glass() ? 0 : bar_h)) / (pic_h - 32));
    panel_laid = false;
    native_laid = false;
    split_scale = scale;
    regions.clear();
    int bw = 0, bh = 0;
    if (!split_on && !zoom_on && dialog_box_shown(&bw, &bh)) {
        // The in-play dialogs in a box at the screen's top left (lane P100): the box centred, at the picture's scale
        // (as the menus' 800x600 panel), or as large as the window holds with Menu fill's Scale to fit; only the box is
        // shown (the rest of the screen holds the last game frame).
        if (menu_scale_fit || ra2_enh_large_dialogs()) scale = SDL_min(usable.w / bw, usable.h / bh);   // In-game menu size: Larger (A3)
        split_scale = scale;
        double px = usable.x + (usable.w - bw * scale) / 2, py = usable.y + (usable.h - bh * scale) / 2;
        picture = hostos::Rect{px, py, pic_w * scale, pic_h * scale};
        regions.push_back(Region{0, 0, (double)bw, (double)bh, px, py, bw * scale, bh * scale});
        log_layout("host: layout: in-play dialogs in a box %dx%d of %dx%d: %.0f,%.0f %.0fx%.0f in %.0fx%.0f\n", bw, bh, pic_w, pic_h,
                   px, py, bw * scale, bh * scale, usable.w, usable.h);
        if (system_toolbar) hostos::keys_button_place(keys_rect());
        return;
    }
    picture = hostos::Rect{usable.x + (usable.w - pw * scale) / 2, usable.y + (usable.h - pic_h * scale) / 2, pw * scale, pic_h * scale};
    if (fit_w != pw || fit_h != pic_h || (ra2port_menu_shown() && !ra2_enh_game_in_play()) || menu_like())
        log_layout("host: layout: %s %dx%d at the scale of %.0fx%.0f: picture %.0f,%.0f %.0fx%.0f in %.0fx%.0f\n",
                   ra2port_menu_shown() ? "menu" : "loading screen", pic_w, pic_h,
                   fit_w, fit_h, picture.x, picture.y, picture.w, picture.h, usable.w, usable.h);
    if (native_on) picture = hostos::Rect{usable.x, usable.y, pic_w * scale, pic_h * scale};
    if (split_on || zoom_on || panel) {
        double map_w = pic_w - kSidebarWidth;
        auto add = [](double sx, double sy, double sw, double sh, double dx, double dy, double dw, double dh) {
            if (sw > 0 && sh > 0 && dw > 0 && dh > 0) regions.push_back(Region{sx, sy, sw, sh, dx, dy, dw, dh});
        };
        double px = picture.x, py = picture.y;
        if (zoom_on) {
            // The view over the tactical area; the rest of the map side (the command bar
            // below the tactical area, any part right of it) at the base scale.
            double fx = zoom_full[0], fy = zoom_full[1], fw = zoom_full[2], fh = zoom_full[3];
            add(zoom_show[0], zoom_show[1], zoom_show[2], zoom_show[3], px + fx * scale, py + fy * scale, fw * scale, fh * scale);
            add(0, fy + fh, map_w, pic_h - fy - fh, px, py + (fy + fh) * scale, map_w * scale, (pic_h - fy - fh) * scale);
            add(fx + fw, fy, map_w - fx - fw, fh, px + (fx + fw) * scale, py + fy * scale, (map_w - fx - fw) * scale, fh * scale);
            add(0, 0, map_w, fy, px, py, map_w * scale, fy * scale);
        } else if (native_on) {
            add(0, 0, map_w, pic_h - 32, px, py, map_w * scale, (pic_h - 32) * scale);   // the bar below: layout_native_bar
        } else {
            add(0, 0, map_w, pic_h, px, py, map_w * scale, pic_h * scale);
        }
        if (panel) {
            np.first_region = regions.size();   // the bar's and the panel's regions: drawn sharp
            layout_native_bar(bar_h, usable.x + usable.w - panel_w, add);
            layout_native(panel_layout, panel_slots, panel_w, add);
        } else {
        add(map_w, 0, kSidebarWidth, pic_h / split_ratio, px + map_w * scale, py, kSidebarWidth * split_ratio * scale, pic_h * scale);
        // The sidebar's place in the window (lane C16: the zoom never moves it; tests compare it).
        const Region &side = regions.back();
        log_layout("host: layout: map zoom %.3f, sidebar %.1f,%.1f %.1fx%.1f\n", map_zoom, side.dx, side.dy, side.dw, side.dh);
        }
    }
    if (system_toolbar) hostos::keys_button_place(keys_rect());
    if (native_laid) native_bar_check();
}
// Window points to game pixels and back through the regions (split or zoom layout); a point
// outside every region (a letterbox bar) is taken at the nearest region's edge.
bool region_to_game(float wx, float wy, float *gx, float *gy)
{
    if (regions.empty()) return false;
    const Region *best = nullptr;
    double best_d = 0;
    // Native touch's bar: a point in a cell (the icon or the plate around it) is that cell's button, wherever in the
    // cell (the icon's region is smaller than the cell: the nearest-edge rule below could pick a neighbour or, with
    // Glass, the map under the bar); elsewhere on the bar (the handle's well, the dividers) the nearest button.
    if (native_laid && wx >= np.bar.x && wx < np.bar.x + np.bar.w && wy >= np.bar.y && wy < np.bar.y + np.bar.h) {
        auto in = [&](const hostos::Rect &c) { return wx >= c.x && wx < c.x + c.w && wy >= c.y && wy < c.y + c.h; };
        int pick = -1;
        if (np.handle_region >= 0 && in(np.handle)) pick = np.handle_region;
        for (int j = 0; j < np.game_count && pick < 0; ++j)
            if (np.cell_region[j] >= 0 && in(np.game_cells[j])) pick = np.cell_region[j];
        double near = 0;   // not in a cell: the nearest cell's button (never the map under a Glass bar)
        if (pick < 0 && (np.game_count == 0 || wx < np.divider[1].x + np.divider[1].w / 2)) {   // not past the game's buttons
            int nb = -1;
            for (int j = -1; j < np.game_count; ++j) {
                const hostos::Rect &c = j < 0 ? np.handle : np.game_cells[j];
                int ri = j < 0 ? np.handle_region : np.cell_region[j];
                if (ri < 0) continue;
                double cx = SDL_clamp((double)wx, c.x, c.x + c.w), cy = SDL_clamp((double)wy, c.y, c.y + c.h);
                double d = (cx - wx) * (cx - wx) + (cy - wy) * (cy - wy);
                if (nb < 0 || d < near) { nb = ri; near = d; }
            }
            pick = nb;
        }
        if (pick >= 0 && pick < (int)regions.size()) {
            const Region &r = regions[pick];
            double cx = SDL_clamp((double)wx, r.dx, r.dx + r.dw - 0.01), cy = SDL_clamp((double)wy, r.dy, r.dy + r.dh - 0.01);
            *gx = (float)(r.sx + (cx - r.dx) * r.sw / r.dw + 1e-4);
            *gy = (float)(r.sy + (cy - r.dy) * r.sh / r.dh + 1e-4);
            return true;
        }
    }
    // A point inside regions that overlap (Native touch's glass bar over the map) is the later one's (drawn on top).
    for (auto it = regions.rbegin(); it != regions.rend(); ++it)
        if (wx >= it->dx && wx < it->dx + it->dw && wy >= it->dy && wy < it->dy + it->dh) { best = &*it; break; }
    for (const Region &r : regions) {
        if (best) break;
        double cx = SDL_clamp((double)wx, r.dx, r.dx + r.dw), cy = SDL_clamp((double)wy, r.dy, r.dy + r.dh);
        double d = (cx - wx) * (cx - wx) + (cy - wy) * (cy - wy);
        bool inside = wx >= r.dx && wx < r.dx + r.dw && wy >= r.dy && wy < r.dy + r.dh;
        if (inside) { best = &r; break; }
        if (!best || d < best_d) { best = &r; best_d = d; }
    }
    // A hair added (lane C16): a window point made from a game pixel by region_to_window comes back
    // as that pixel when truncated, not a rounding error below it (fractional zoom regions).
    *gx = (float)(best->sx + (wx - best->dx) * best->sw / best->dw + 1e-4);
    *gy = (float)(best->sy + (wy - best->dy) * best->sh / best->dh + 1e-4);
    return true;
}
bool region_to_window(float gx, float gy, float *wx, float *wy)
{
    if (regions.empty()) return false;
    const Region *best = nullptr;
    for (const Region &r : regions)
        if (gx >= r.sx && gx < r.sx + r.sw && gy >= r.sy && gy < r.sy + r.sh) { best = &r; break; }
    if (!best) return false;
    *wx = (float)(best->dx + (gx - best->sx) * best->dw / best->sw);
    *wy = (float)(best->dy + (gy - best->sy) * best->dh / best->sh);
    return true;
}
void window_to_game(float wx, float wy, float *gx, float *gy)
{
    if (region_to_game(wx, wy, gx, gy)) return;
    *gx = picture.w > 0 ? (float)((wx - picture.x) * pic_w / picture.w) : wx;
    *gy = picture.h > 0 ? (float)((wy - picture.y) * pic_h / picture.h) : wy;
}
void game_to_window(float gx, float gy, float *wx, float *wy)
{
    if (region_to_window(gx, gy, wx, wy)) return;
    *wx = (float)(picture.x + gx * picture.w / pic_w);
    *wy = (float)(picture.y + gy * picture.h / pic_h);
}

// Zoom gestures (lane C16; Enhancements "Zoom gestures"): the wheel and a trackpad pinch over the map
// (anchored at the pointer), a two-finger pinch (touch.cpp; anchored at its middle). The anchor goes
// to the game as game pixels across the tactical rectangle from its corner (the point of the map
// there stays put: link/native_map_zoom.cpp ra2_native_zoom_by), taken through the zoom region's
// own mapping so it is exactly the point shown.
extern "C" __attribute__((weak)) void ra2_native_zoom_by(double, double, double) {}
bool map_anchor(float wx, float wy, double *ax, double *ay)
{
    if (!ra2_enh_zoom_gestures() || ra2port_menu_shown() || ra2port::movie_playing() || !ra2_enh_game_in_play()) return false;
    if (zoom_on && !regions.empty()) {
        const Region &r = regions.front();      // the view over the tactical area (update_layout adds it first)
        if (wx < r.dx || wy < r.dy || wx >= r.dx + r.dw || wy >= r.dy + r.dh) return false;
        *ax = (wx - r.dx) * zoom_full[2] / r.dw;
        *ay = (wy - r.dy) * zoom_full[3] / r.dh;
        return true;
    }
    int full[4];
    if (!ra2_enh_tactical_rect(full)) return false;
    float gx = 0, gy = 0;
    window_to_game(wx, wy, &gx, &gy);
    if (gx < full[0] || gy < full[1] || gx >= full[0] + full[2] || gy >= full[1] + full[3]) return false;
    *ax = gx - full[0];
    *ay = gy - full[1];
    return true;
}
bool zoom_at(double factor, float wx, float wy)
{
    double ax = 0, ay = 0;
    if (factor <= 0 || !map_anchor(wx, wy, &ax, &ay)) return false;
    ra2_native_zoom_by(factor, ax, ay);
    return true;
}
// A mouse event's window coordinates to the game's pixels (what the renderer's logical
// presentation did before Scout1248).
void convert_event(SDL_Event &e)
{
    double sx = picture.w > 0 ? pic_w / picture.w : 1, sy = picture.h > 0 ? pic_h / picture.h : 1;
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        window_to_game(e.motion.x, e.motion.y, &e.motion.x, &e.motion.y);
        e.motion.xrel = (float)(e.motion.xrel * sx);
        e.motion.yrel = (float)(e.motion.yrel * sy);
    } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        window_to_game(e.button.x, e.button.y, &e.button.x, &e.button.y);
    } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
        window_to_game(e.wheel.mouse_x, e.wheel.mouse_y, &e.wheel.mouse_x, &e.wheel.mouse_y);
    }
}
// The Keys button's place in window points (lane C13, user: at the top left of the screen, a
// toggle). Its corner is the usable area's top left (the "…" toolbar's, shown in play only;
// Skip takes the top right during movies), a small fixed margin in. The full capsule when the
// band left of the menus' 800x600 panel holds it, else the keyboard symbol alone in a 48-point
// circle (less of the panel's art covered). (Lane C12 had put it right of the panel.)
// Window units per point (lane A3): the drawn touch controls are sized in points, the same on the glass everywhere.
// Apple's window coordinates are points; Android's and Windows' are pixels (on Android the controls were a third of
// their size on a phone).
double units_per_point()
{
    float density = window ? SDL_GetWindowPixelDensity(window) : 1, scale = window ? SDL_GetWindowDisplayScale(window) : 1;
    return density > 0 && scale > 0 ? scale / density : 1;
}
hostos::Rect keys_rect()
{
    const double k = units_per_point();
    const double bar = 48 * k, wide = 96 * k, margin = 8 * k;
    double left = usable.w;
    if (pic_w >= 800 && pic_h >= 600 && picture.h > 0) {
        double scale = picture.h / pic_h;
        left = picture.x + (pic_w - 800) / 2 * scale - usable.x;
    }
    return hostos::Rect{usable.x + margin, usable.y + margin, left >= wide + 2 * margin ? wide : bar, bar};
}
// The toggles' places in window points (the Mac's drawn controls, tests): a column at the
// usable part's left edge in play; the floating Skip button at its top right, Keys at its top
// left (keys_rect; never shown with the toolbar).
// The Keys controls are not shown with touch_auto (lane L13: no on-screen keyboard to raise).
// Nor the floating Keys button in play with Native touch (lane A3: its bar has Keys; the in-game menus have no field).
bool keys_hidden(int i)
{
    return (touch_auto && (i == kKeysToggle || i == kKeysButton)) || (i == kKeysButton && ra2_enh_phone_bar() == 3 && ra2_enh_game_in_play());
}
// The column ends above the command bar (issue 55: on a phone, about 410 points tall, it ran over the bar and off
// the screen): the buttons get less tall as needed, their width and labels as they are, down to 30 points; on a
// shorter screen still they keep their size and go on in the next column.
struct ToggleColumn { double w, h, gap, edge; int rows; };
ToggleColumn toggle_column()
{
    const double k = units_per_point();
    ToggleColumn c = {44 * k, 44 * k, 6 * k, 6 * k, 1};
    const int count = kToggleCount + 1 - (touch_auto ? 1 : 0);     // with Hide
    float bar_x = 0, bar_y = 0;
    game_to_window(0, (float)(pic_h - 32), &bar_x, &bar_y);     // the command bar's rows
    double room = SDL_min((double)bar_y, usable.y + usable.h) - usable.y - c.edge;
    double pitch = room / count;
    c.rows = count;
    if (pitch < c.h + c.gap) {
        if (pitch >= 34 * k) {
            c.gap = 4 * k;
            c.h = pitch - c.gap;
        } else {
            c.rows = SDL_max(1, (int)(room / (c.h + c.gap)));
        }
    }
    static int said[4] = {0, 0, 0, 0};
    int now[4] = {(int)(c.h / k + 0.5), c.rows, (int)(usable.y + c.edge + c.rows * (c.h + c.gap) - c.gap + 0.5), (int)(bar_y + 0.5)};
    if (memcmp(said, now, sizeof said)) {
        memcpy(said, now, sizeof said);
        fprintf(stderr, "host: touch column: %d buttons %d points tall, %d in a column, to %d; the command bar from %d\n", count,
                now[0], now[1], now[2], now[3]);
    }
    return c;
}
hostos::Rect toggle_rect(int i)
{
    const double k = units_per_point();
    double size = 44 * k, edge = 6 * k;
    if (i == kKeysButton) return keys_rect();
    // Native touch lays its own bar out and draws no column, so no Hide either (it would be an unseen spot on the map).
    if (native_laid && i == kHideItem && controls == Controls::play) return hostos::Rect{0, 0, 0, 0};
    if (native_laid && i >= 0 && i < kToggleCount && controls == Controls::play) {
        // Fire, Move, Add, Select, Clear, All, Keys, Esc at the command bar's end; A-Move and Guard are the bar's own
        // buttons; Stop, Scatter and Base are not in Native touch.
        static const int ext[kToggleCount] = {0, 1, 2, -1, -1, 6, 7, -1, -1, -1, 3, 4, 5};
        return ext[i] >= 0 ? np.ext_buttons[ext[i]] : hostos::Rect{0, 0, 0, 0};
    }
    if (i < 0) return hostos::Rect{usable.x + usable.w - edge - 2 * size, usable.y + edge, 2 * size, size};
    int slot = touch_auto && i > kKeysToggle ? i - 1 : i;     // no gap where Keys is not shown
    const ToggleColumn c = toggle_column();
    return hostos::Rect{usable.x + c.edge + slot / c.rows * (c.w + c.gap), usable.y + c.edge + slot % c.rows * (c.h + c.gap), c.w, c.h};
}
// The touch command strip (lane A3, the user's Mi 9: the sidebar's tabs, Repair and Sell about 3 mm on a phone): large
// buttons in two columns left of the sidebar, in play with Phone sidebar on (enhancements). They queue the game's own
// commands (ra2_native_sidebar_command: the tabs, Repair, Sell, Power, the cameo column a page up or down; the games'
// sidebar glue runs them at the frame seam) and show its state (ra2_native_sidebar_state). Toggle ids -10 - item.
extern "C" __attribute__((weak)) int ra2_native_sidebar_state(int *) { return 0; }
extern "C" __attribute__((weak)) void ra2_native_sidebar_command(int) {}
extern "C" int ra2_enh_phone_bar(void);   // platform/sdl/enhancements.cpp
constexpr int kStripItems = 12, kStripBase = -10;
extern const char *const kStripLabels[];
const char *const kStripLabels[kStripItems] = {"BLDG", "DEF", "INF", "VEH", "REPAIR", "SELL", "POWER", "UP", "DOWN", "ROW UP", "ROW DOWN", "STATUS"};
int strip_state[12];
bool strip_shown()
{
    return touch_ui && controls == Controls::play && pic_w > 0 && ra2_enh_phone_bar() == 1 &&
           ra2_native_sidebar_state(strip_state);
}
// Everything the touch sidebar (the command strip, the panel and its bar) draws from that is not the game's picture:
// the game's sidebar state (tab, cameos per tab, flashing tabs, Repair/Sell/Power, the column's scroll ends, the
// cameos shown), the panel's info (credits, power, side, radar on), a button held (pressed; a held scroll button
// repeats as it is drawn, so it is drawn every frame while held), the flash's phase. A host that skips drawing an
// unchanged picture draws again when this changes. The layout (bar open or closed, Glass or Solid) goes by
// update_layout/redraw.
uint64_t native_panel_key()
{
    if (!touch_ui || (system_toolbar && !phone_bar_over_system())) return 0;
    uint64_t key = (uint64_t)native_laid * 2u + (uint64_t)panel_laid + 4u * (uint64_t)controls;
    if ((!panel_laid && ra2_enh_phone_bar() != 1) || controls != Controls::play) return key;   // the panels, or the strip
    int state[sizeof strip_state / sizeof strip_state[0]] = {};
    int have = ra2_native_sidebar_state(state);
    key = key * 1000003u + (uint64_t)have;
    for (int v : state) key = key * 1000003u + (uint64_t)(unsigned)v;
    if (native_laid) {
        int info[sizeof native_info / sizeof native_info[0]] = {};
        ra2_native_sidebar_info(info);
        for (int v : info) key = key * 1000003u + (uint64_t)(unsigned)v;
    }
    const uint64_t now = SDL_GetTicks();
    key = key * 31u + (uint64_t)(toggle_finger != 0) * 64u + (uint64_t)(strip_held + 2);
    if (strip_held >= 0 && toggle_finger) key = key * 1000003u + now;   // repeating: every frame
    if (have && state[2]) key = key * 31u + (now / 400) % 2;             // a tab's flash
    return key;
}
// One column left of the sidebar, the toggles' size and spacing (toggle_rect), mirroring their column at the left
// (the user, 2026-12-18: a single column; the sidebar's own arrows page its cameos, so no page buttons here).
constexpr int kStripShown = 7;   // the tabs, Repair, Sell, Power (the panel's drawn buttons are items 6 to 8)
hostos::Rect strip_rect(int item)
{
    const double k = units_per_point();
    const double size = 44 * k, gap = 6 * k, edge = 6 * k;
    float side_x = 0, side_y = 0;
    game_to_window((float)(pic_w - kSidebarWidth), 0, &side_x, &side_y);
    return hostos::Rect{side_x - edge - size, usable.y + edge + item * (size + gap), size, size};
}
int strip_at(float wx, float wy)
{
    if (native_laid && touch_ui && controls == Controls::play) {
        auto in = [&](const hostos::Rect &r) { return wx >= r.x && wx < r.x + r.w && wy >= r.y && wy < r.y + r.h; };
        for (int i = 0; i < 4; ++i)
            if (in(np.tabs[i])) return i;
        for (int i = 0; i < 3; ++i)
            if (in(np.buttons[i])) return 4 + i;
        for (int i = 0; i < 2; ++i)   // the scroll column: a row up, a row down (ra2_native_sidebar_command 9, 10)
            if (in(np.scroll[i])) return 9 + i;
        // The Diplomacy/Briefing button (11), its touch area up to the screen's top edge.
        hostos::Rect st = np.status;
        st.h += st.y - usable.y;
        st.y = usable.y;
        if (in(st)) return 11;
        return -1;
    }
    if (!strip_shown()) return -1;
    for (int i = 0; i < kStripShown; ++i) {
        hostos::Rect r = strip_rect(i);
        if (wx >= r.x && wx < r.x + r.w && wy >= r.y && wy < r.y + r.h) return i;
    }
    return -1;
}
// The drawn controls shown now: the toggles (play), or one floating button (-2, -3).
int shown_buttons(int *first)
{
    if (controls == Controls::play) return *first = column_hidden ? kHideItem : 0, column_hidden ? 1 : kToggleCount + 1;
    if (controls == Controls::menu) return *first = kKeysButton, keys_hidden(kKeysButton) ? 0 : 1;
    if (controls == Controls::movie) return *first = kSkipButton, 1;
    return *first = 0, 0;
}
// The drawn control under a window point (an item, kSkipButton, kKeysButton), or -1.
int toggle_at(float wx, float wy)
{
    if (!touch_ui || (system_toolbar && !(phone_bar_over_system() && controls == Controls::play))) return -1;
    if (int key = kb_at(wx, wy); key != -1) return key;
    if (int item = strip_at(wx, wy); item >= 0) return kStripBase - item;
    int first = 0, count = shown_buttons(&first);
    for (int k = 0; k < count; ++k) {
        int i = first + k;
        if (keys_hidden(i)) continue;
        hostos::Rect r = toggle_rect(i);
        if (wx >= r.x && wx < r.x + r.w && wy >= r.y && wy < r.y + r.h) return i;
    }
    return -1;
}

void *create_window(const char *title, int width, int height)
{
    if (!renderer) {
        // Resizable, HiDPI (the renderer draws in device pixels; the picture
        // keeps its aspect, letterboxed).
        SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "0");
        // The click that brings the window to the front also reaches the game, as on Windows
        // (WM_MOUSEACTIVATE answered MA_ACTIVATE): a click on the lobby's name field with
        // another app in front was lost (Scout1223).
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        // A window the app made already (iOS: the import's; ra2_sdl_host_use_window) is the game's.
        if (window) SDL_SetWindowTitle(window, title);
        else window = SDL_CreateWindow(title, width, height, SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE);
        renderer = window ? SDL_CreateRenderer(window, nullptr) : nullptr;
        if (renderer) ra2_enhancements_start();     // the saved enhancement settings (off by default)
        if (window) {
            SDL_SetWindowMinimumSize(window, 320, 240);
            fit_window(width, height);
            // RA2_NATIVE_WINDOW_SIZE=<w>x<h> (tests): the window at that size in points afterwards,
            // as a player's resize would leave it (widescreen's ctest).
            if (const char *v = getenv("RA2_NATIVE_WINDOW_SIZE")) {
                int ww = 0, wh = 0;
                if (sscanf(v, "%dx%d", &ww, &wh) == 2 && ww > 0 && wh > 0) {
                    SDL_SetWindowSize(window, ww, wh);
                    window_resized_ms = SDL_GetTicks();
                }
            }
            if (want_fullscreen) set_fullscreen(true);
            // Ask for the focus at once: a Windows program's first window is
            // active (user32 sends the game WM_ACTIVATEAPP when it is shown),
            // and the game's start-up waits while it is not (Scout1209).
            SDL_RaiseWindow(window);
        }
        if (!deferred_lock) deferred_lock = SDL_CreateMutex();
        // The game picture fills the usable part of the window, aspect kept (update_layout);
        // mouse positions convert to the game's pixels through it.
        pic_w = width;
        pic_h = height;
        layout_dirty = true;
        // Text input (WM_CHAR) from a keyboard; not where it would raise the on-screen
        // keyboard over the game (iOS, Scout1247).
        if (!SDL_HasScreenKeyboardSupport()) SDL_StartTextInput(window);
        // Linux (lane L13): a touch screen present now is said; the touch controls wait for its
        // first touch (touch_at_first_touch). One plugged in later is found by that touch too.
        if (touch_at_first_touch && !touch_ui) {
            int devices = 0;
            SDL_TouchID *ids = SDL_GetTouchDevices(&devices);
            for (int d = 0; d < devices; ++d)
                if (SDL_GetTouchDeviceType(ids[d]) == SDL_TOUCH_DEVICE_DIRECT) {
                    const char *name = SDL_GetTouchDeviceName(ids[d]);
                    fprintf(stderr, "host: touch screen %s: the touch controls come on at its first touch\n", name ? name : "(no name)");
                }
            SDL_free(ids);
        }
    }
    return window;
}

// Cmd+Q, the app menu's Quit, the window's close button (README "Mac app").
// Not WM_CLOSE: the original ignores the close command (Windows_Procedure
// 0x007375A0 answers WM_SYSCOMMAND SC_CLOSE with 0) and a WM_CLOSE reaching
// DefWindowProc destroys the main window under the running game, which then
// waits for ever. The host ends the game itself: after a game has run, the app
// asks first; the settings are saved (ra2_native_save_settings, RA2.INI) and
// the process ends. Without the exit-time destructors: the game's threads (the
// mouse timer, audio) still run and used a destroyed mutex under exit(0)
// ("mutex lock failed", an abort); Windows' ExitProcess stops them first.
void quit()
{
    fprintf(stderr, "host: quit requested\n");
    // Scripted runs (--input-script) quit without asking.
    const char *scripted = getenv("RA2_NATIVE_INPUT_SCRIPT");
    if (app_mode && ra2port_last_frame() > 0 && !(scripted && *scripted)) {
        bool was_fullscreen = is_fullscreen();
        if (was_fullscreen) set_fullscreen(false);
        const SDL_MessageBoxButtonData buttons[] = {
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "Quit"},
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 1, "Cancel"},
        };
        const SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, window, "RA2",
                                        "Quit the game?\n\nA game in progress is not saved.", 2, buttons, nullptr};
        int pressed = 0;
        if (SDL_ShowMessageBox(&box, &pressed) && pressed != 0) {
            fprintf(stderr, "host: quit cancelled\n");
            if (was_fullscreen) set_fullscreen(true);
            return;
        }
    }
    ra2_native_save_settings();
    if (before_exit) before_exit();
    fprintf(stderr, "host: quitting\n");
    ra2port_coverage_dump();     // port/src/run_progress.cpp: a coverage build's dump (_exit skips it)
    fflush(nullptr);
    _exit(0);
}

void play_timed();
void present_now(const void *pixels, int width, int height, int pitch);
// A present asked for off the main thread (the game's mouse timer thread:
// WWMouseClass::Low_Hide_Mouse unlocks the primary surface) is deferred to the
// main thread: SDL's renderer (Metal) is not thread-safe, and two threads
// encoding at once aborted with "commit command buffer with uncommitted
// encoder" (Scout1125, M15). The surface's pixels stay put, so the main thread
// presents them as they are then, at its next present or event pump.
void present_deferred()
{
    // USER32 holds presents while the game redraws its menu after a focus change (until
    // the dialogs have repainted).
    if (ra2port_presents_held && ra2port_presents_held()) return;
    if (!deferred_pending.exchange(false)) return;
    // A start-up load presents without pumping events (Yuri's Revenge's loading screen after its
    // intro): the touch controls follow the picture shown (lane Y14).
    show_controls();
    Deferred d;
    SDL_LockMutex(deferred_lock);
    d = deferred;
    SDL_UnlockMutex(deferred_lock);
    present_now(d.pixels, d.width, d.height, d.pitch);
}
// A trackpad's tap (tap to click) sends the button down and up together, in
// one event pump: the game then read the press from its queue while
// WWKeyboardClass::Down (0x00532890, GetAsyncKeyState) already reported the
// button up, and the click was lost: no unit could be selected, moved or
// deployed with taps (user report 2026-11-09, trackpad). A mouse's click, or a
// trackpad's physical one, holds the button for several frames. A release that
// comes before the game has run two frames with the button down (or within
// 50 ms where no frames run, the menus) is held back until then (Scout1209).
struct HeldButton { int down_frame = 0; Uint64 down_ms = 0; bool release_pending = false; float x = 0, y = 0; };
HeldButton held[2];   // left, right
bool button_down[2];  // the game was told the button is down (and not yet up)
void press_button(int b, float x, float y)
{
    button_down[b] = true;
    ra2port::set_key_state(b ? 0x02 : 0x01, true);
    ra2port::post_message(ra2port::main_window(), b ? 0x0204 : 0x0201, 0, mouse_lparam(x, y));   // WM_RBUTTONDOWN / WM_LBUTTONDOWN
}
void release_button(int b)
{
    held[b].release_pending = false;
    button_down[b] = false;
    ra2port::set_key_state(b ? 0x02 : 0x01, false);
    ra2port::post_message(ra2port::main_window(), b ? 0x0205 : 0x0202, 0, mouse_lparam(held[b].x, held[b].y));   // WM_RBUTTONUP / WM_LBUTTONUP
}
// The game has seen the button held: two game frames ran since the press, or
// none ran for 50 ms (the menus read the queue only).
bool seen_held(int b)
{
    int frames = ra2port_last_frame() - held[b].down_frame;
    return frames >= 2 || (frames == 0 && SDL_GetTicks() - held[b].down_ms >= 50);
}
void release_held_buttons()
{
    for (int b = 0; b < 2; ++b)
        if (held[b].release_pending && seen_held(b)) release_button(b);
}

// RA2_NATIVE_NSEVENT_KEYS="<ms>:<text>[;<ms>:<text>...]" (test scaffolding, Scout1223): at that
// many milliseconds after start the host posts key-down and key-up events for each character
// ('<' is Backspace, '|' Return; a text "@X,Y" is a left click at game pixel X, Y) into the
// application's own event queue (hostos::post_system_keys/_click: AppKit events on the Mac), so
// they take the real keyboard's path (NSApplication sendEvent, SDL's key handling and text input)
// without the Accessibility permission that posting system keyboard events needs.
void post_nsevent_keys()
{
    struct Group { Uint64 ms; std::string text; };
    static std::vector<Group> groups;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        const char *env = getenv("RA2_NATIVE_NSEVENT_KEYS");
        for (const char *p = env; p && *p;) {
            char *end = nullptr;
            Uint64 ms = strtoull(p, &end, 10);
            if (!end || *end != ':') break;
            const char *t = end + 1, *stop = strchr(t, ';');
            groups.push_back({ms, std::string(t, stop ? (size_t)(stop - t) : strlen(t))});
            p = stop ? stop + 1 : nullptr;
        }
    }
    if (groups.empty() || !window || SDL_GetTicks() < groups.front().ms) return;
    std::string text = groups.front().text;
    groups.erase(groups.begin());
    void *native = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
    if (!native) return;
    if (text[0] == '@') {
        // "@X,Y": a left click at game pixel X, Y.
        float gx = 0, gy = 0, wx = 0, wy = 0;
        if (sscanf(text.c_str() + 1, "%f,%f", &gx, &gy) != 2 || !renderer) return;
        game_to_window(gx, gy, &wx, &wy);
        SDL_WarpMouseInWindow(window, wx, wy);   // AppKit reads the pointer's own position for the click
        if (hostos::post_system_click(native, wx, wy))
            fprintf(stderr, "nsevent-keys: clicked %g,%g (window %g,%g)\n", gx, gy, wx, wy);
        return;
    }
    if (hostos::post_system_keys(native, text.c_str())) fprintf(stderr, "nsevent-keys: posted \"%s\"\n", text.c_str());
}

void mouse_move(float x, float y)
{
    pointer_x = x;
    pointer_y = y;
    ra2port::post_message(ra2port::main_window(), 0x0200, 0, mouse_lparam(x, y));
}
// The pointer left the window, or the window was minimised (lane P48, codex1's Windows recheck: "the map goes black
// after a window size change"). The game reads its cursor where the last motion put it, and a pointer that leaves
// the window sends no more motion: leaving across the title bar to the window's controls (maximise, restore,
// minimise) or the taskbar, its last point lay on the picture's edge (the window's edge row, or clamp_to_picture's
// hold), and ScrollClass::Scroll_Edge (scroll.cpp: x <= 0, y <= 0, the last column or row) scrolled the map on every
// frame until the pointer came back: into the unrevealed corner of the map, black, the sidebar untouched, and a save
// made then kept that view. The original never met it: its full-screen window held the mouse (ClipCursor) and
// windowed mode was a debug option. Now the cursor is held one pixel inside the edges while the pointer is
// away; its next motion in the window puts it back. In full screen the pointer cannot leave (the display's edges
// still scroll), so a deliberate edge scroll is only lost by a pointer pushed past a window's edge.
void hold_cursor_off_edges(const char *why)
{
    if ((touch_ui && !touch_auto) || tex_w < 3 || tex_h < 3 || !ra2port::main_window()) return;
    float x = SDL_clamp(pointer_x, 1.0f, (float)(tex_w - 2)), y = SDL_clamp(pointer_y, 1.0f, (float)(tex_h - 2));
    if (x == pointer_x && y == pointer_y) return;
    fprintf(stderr, "host: %s: the game's cursor held off the edge (%.0f,%.0f to %.0f,%.0f)\n", why, pointer_x, pointer_y, x, y);
    mouse_move(x, y);
}
void mouse_button(int b, bool down, float x, float y)
{
    if (down) {
        if (held[b].release_pending) release_button(b);   // a second tap before the first was seen
        held[b].down_frame = ra2port_last_frame();
        held[b].down_ms = SDL_GetTicks();
        press_button(b, x, y);
    } else if (!seen_held(b)) {
        // Released before the game saw the button held: kept down until it has.
        held[b].release_pending = true;
        held[b].x = x;
        held[b].y = y;
    } else {
        held[b].x = x;
        held[b].y = y;
        release_button(b);
    }
}

// The background time of a network game (lane C22). RA2_NATIVE_TEST_BACKGROUND_SECONDS=<n> (tests):
// a background with n seconds of it, counted by the host's clock, where the system has none (the
// Mac, scripted `background` lines).
const double test_background_seconds = getenv("RA2_NATIVE_TEST_BACKGROUND_SECONDS") ? atof(getenv("RA2_NATIVE_TEST_BACKGROUND_SECONDS")) : -1;
Uint64 background_since_ms = 0;
bool background_asked = false;    // the system gave background time (or the test's)
bool background_time_begin()
{
    background_since_ms = SDL_GetTicks();
    if (test_background_seconds >= 0) return true;
    return hostos::background_task_begin("RA2 network game");
}
double background_time_left()
{
    if (test_background_seconds >= 0) return test_background_seconds - (SDL_GetTicks() - background_since_ms) / 1000.0;
    return hostos::background_time_remaining();
}
bool background_time_up()
{
    if (test_background_seconds >= 0) return background_time_left() <= 0;
    return hostos::background_task_expired();
}
void update_pause();
// Each pass of the host's event pump: a network game running on in the background leaves the
// session when its background time is nearly up (or was never given, or has run out), runs on
// kLeaveRunMs for the EXIT to be sent, then holds as any background does.
void background_tick()
{
    if (!background_runs) return;
    Uint64 now = SDL_GetTicks();
    if (!background_leaving) {
        double left = background_time_left();
        bool in_game = ra2_native_network_game() && ra2_enh_game_in_play();
        if (!(background_time_up() || (left >= 0 && left < kLeaveSeconds) || !background_asked)) return;
        background_leaving = true;
        background_leave_ms = now;
        if (in_game && ra2_native_leave_network_game()) {
            fprintf(stderr, "host: background time nearly up (%.1f s left): left the network game, holding in %llu ms\n", left,
                    (unsigned long long)kLeaveRunMs);
            return;
        }
        fprintf(stderr, "host: background time nearly up (%.1f s left): holding\n", left);
    } else if (now - background_leave_ms < kLeaveRunMs && ra2_native_network_game()) {
        return;
    }
    background_runs = false;
    update_pause();
}

// The host pause's reasons combined (Scout1248): the background (iOS), the focus lost
// (settled), folded, an audio interruption.
void update_pause()
{
    bool want = (in_background && !background_runs) || focus_paused || folded || audio_interrupted;
    if (want != ra2port::pause_requested())
        fprintf(stderr, "host: pause %s (background %d focus %d folded %d audio %d)\n", want ? "on" : "off",
                in_background && !background_runs, focus_paused, folded, audio_interrupted);
    ra2port::request_pause(want);
    // Held in the background: the background time asked for a network game goes back (lane C22).
    if (want && in_background) hostos::background_task_end();
}

// Touch gestures out (touch.hpp): the same mouse, pan and wheel paths as the mouse's.
extern "C" int ra2port_menu_shown(void);   // port/src/user32.cpp: a menu dialog is up
void touch_pan(float dx, float dy, float x, float y)
{
    // Over a menu (no game frames run, so the frame's pan never comes) a swipe turns the
    // wheel of the list under the finger, as a trackpad's two fingers do: 40 pixels a
    // line, the list following the finger (Scout1295: Customize Battle's map list could
    // not show the maps past its first page on a touch screen).
    if (ra2port_menu_shown()) {
        static float menu_wheel = 0;
        static Uint64 menu_last_ms = 0;
        Uint64 now = SDL_GetTicks();
        if (now - menu_last_ms > 250) menu_wheel = 0;
        menu_last_ms = now;
        pointer_x = x;
        pointer_y = y;
        menu_wheel += dy;
        HWND w = ra2port::main_window();
        for (; menu_wheel >= 40 || menu_wheel <= -40; menu_wheel += menu_wheel > 0 ? -40 : 40) {
            int delta = menu_wheel > 0 ? -120 : 120;
            ra2port::post_message(w, 0x020A, (WPARAM)((delta & 0xFFFF) << 16), mouse_lparam(x, y));
        }
        return;
    }
    if (pan_last_ms && SDL_GetTicks() - pan_last_ms > 250) pan_dx = pan_dy = pan_wheel = 0;
    pointer_x = x;
    pointer_y = y;
    pan_dx += dx;
    pan_dy += dy;
    pan_last_ms = SDL_GetTicks();
}
void touch_wheel(int notches, float x, float y)
{
    int delta = notches * 120;
    ra2port::post_message(ra2port::main_window(), 0x020A, (WPARAM)((delta & 0xFFFF) << 16), mouse_lparam(x, y));
}
// A touch drag after its press (the selection box): the moves wait until the game has
// seen the button held (seen_held), as a mouse's press lasts frames before it moves;
// the game took a press and an immediate move as a click where the finger lifted.
bool touch_move_waiting = false;
float touch_move_x = 0, touch_move_y = 0;
void touch_moves_due();
// A touch presses where the pointer was not a moment before (a mouse is already there when
// it clicks). The game reads the pointer twice: the press message's own position
// (ScrollClass::Message_Handler 0x0066A400: the right press point, the left band start) and,
// every frame while the button is held, WWMouseClass's position (Scroll_AI 0x0066A290),
// which only the mouse thread updates from the cursor, every 16 ms (Mouse_Thread 0x00771900,
// Process_Mouse 0x00773400). A press read before that thread had seen the move met the
// pointer's old position in Scroll_AI: a right press became a coast-scroll drag
// (Scroll_Coast 0x0066A7A0 allows GetSystemMetrics(SM_CXDRAG) * 2 pixels, none here), so its
// release did not deselect (lane C8, user report: a two-finger tap did not deselect); a left
// press became a selection band (Mouse_Left_Held, more than 4 pixels), so the release
// selected instead of ordering, and with Shift held (attack-move's Ctrl+Shift) nothing was
// ordered (user report: A-Move did nothing). A press after a move therefore waits
// kPointerSeenMs, and the gesture's later moves and buttons wait behind it in order.
constexpr Uint64 kPointerSeenMs = 40;   // two and a half mouse-thread periods
struct TouchOut { bool button; int b; bool down; float x, y; };
std::vector<TouchOut> touch_queue;
Uint64 pointer_moved_ms = 0;            // when a touch last moved the pointer (0: not since)
float pointer_posted_x = -1, pointer_posted_y = -1;
bool press_waits(TouchOut const &o)
{
    return o.button && o.down && pointer_moved_ms && SDL_GetTicks() - pointer_moved_ms < kPointerSeenMs;
}
void touch_button_now(int b, bool down, float x, float y);
void touch_move_now(float x, float y);
void touch_queue_due()
{
    size_t n = 0;
    for (; n < touch_queue.size() && !press_waits(touch_queue[n]); ++n) {
        TouchOut o = touch_queue[n];
        if (o.button) touch_button_now(o.b, o.down, o.x, o.y);
        else touch_move_now(o.x, o.y);
    }
    touch_queue.erase(touch_queue.begin(), touch_queue.begin() + n);
}
void touch_button(int b, bool down, float x, float y)
{
    TouchOut o = {true, b, down, x, y};
    if (touch_queue.empty() && !press_waits(o)) { touch_button_now(b, down, x, y); return; }
    if (touch_queue.empty()) fprintf(stderr, "touch: %s press waits for the pointer\n", b ? "right" : "left");
    touch_queue.push_back(o);
}
void touch_move(float x, float y)
{
    if (touch_queue.empty()) { touch_move_now(x, y); return; }
    touch_queue.push_back({false, 0, false, x, y});
}
// The left button's last press came from a touch (a tap or the selection box), not a mouse (lane
// C18): link/native_modern_controls.cpp asks it (ra2_host_touch_click) for the touch-only rule
// that a tap on a unit of another player-controlled house selects it.
bool left_press_touch = false;
// A click on the map, by a finger or the Apple Pencil, ends the one-shot modes (release_modes).
void release_modes_after_click(float x)
{
    if (controls != Controls::play || x >= pic_w - 168) return;
    bool mode = toggles[kSelectToggle].on;     // Select lasts for one touch, One-shot orders or not
    if (oneshot_orders) mode = mode || toggles[kAttackMove].on || toggles[kFireToggle].on || toggles[kMoveToggle].on;
    if (mode) mode_release_ms = SDL_GetTicks() + kModeReleaseMs;
}
// The Apple Pencil's cursor stays a pixel inside the picture: its hover over a letterbox bar or
// the screen's rim, or its last point as it left hover range, would rest on the edge row that
// ScrollClass::Scroll_Edge scrolls from, and the map would scroll on its own. Fingers pan instead.
void hold_pen_off_edges(float &x, float &y)
{
    if (tex_w < 3 || tex_h < 3) return;
    x = SDL_clamp(x, 1.0f, (float)(tex_w - 2));
    y = SDL_clamp(y, 1.0f, (float)(tex_h - 2));
}
void touch_button_now(int b, bool down, float x, float y)
{
    if (b == 0 && down) left_press_touch = true;
    if (b == 0 && !down && left_press_touch) release_modes_after_click(x);
    if (!down && touch_move_waiting) {          // the drag's last move before its release
        touch_move_waiting = false;
        pointer_posted_x = touch_move_x;
        pointer_posted_y = touch_move_y;
        mouse_move(touch_move_x, touch_move_y);
    }
    fprintf(stderr, "touch: %s %s at %.0f,%.0f\n", b ? "right" : "left", down ? "down" : "up", x, y);
    mouse_button(b, down, x, y);
}
void touch_pan_logged(float dx, float dy, float x, float y)
{
    static Uint64 last = 0;
    if (SDL_GetTicks() - last > 500) fprintf(stderr, "touch: pan from %.0f,%.0f\n", x, y);
    last = SDL_GetTicks();
    touch_pan(dx, dy, x, y);
}
void touch_wheel_logged(int notches, float x, float y)
{
    fprintf(stderr, "touch: wheel %+d at %.0f,%.0f\n", notches, x, y);
    touch_wheel(notches, x, y);
}
bool left_down_unseen()
{
    return button_down[0] && !seen_held(0);
}
void touch_move_now(float x, float y)
{
    if (left_down_unseen()) {
        touch_move_waiting = true;
        touch_move_x = x;
        touch_move_y = y;
        return;
    }
    touch_move_waiting = false;
    if (x != pointer_posted_x || y != pointer_posted_y) pointer_moved_ms = SDL_GetTicks();
    pointer_posted_x = x;
    pointer_posted_y = y;
    mouse_move(x, y);
}
void touch_moves_due()
{
    if (touch_move_waiting && !left_down_unseen()) touch_move_now(touch_move_x, touch_move_y);
    touch_queue_due();
}
bool zoom_at(double factor, float wx, float wy);
void touch_zoom(float scale, float wx, float wy) { zoom_at(scale, wx, wy); }
// The command-bar team button (1-3) under a game pixel, else 0 (lane Y15: a hold there sets the
// team): each game answers from its TabClass buttons (native/link/app_hooks.cpp,
// native/yr/glue/yr_app_hooks.cpp); the weak default has no bar.
extern "C" __attribute__((weak)) int ra2_native_team_button_at(int, int) { return 0; }
int touch_team_button(float x, float y)
{
    if (ra2port_menu_shown() || !ra2_enh_game_in_play()) return 0;
    return ra2_native_team_button_at((int)x, (int)y);
}
// The command bar's tap zones (lane P108; the player's Duo: the bar's icons are ~30-40 game pixels apart
// in a bar 32 rows tall, and taps missed them): a tap that lands on none of the bar's buttons but within
// half a button's height of them (above, into the map, and to either side), or anywhere below them in
// the bar, is moved to the middle of the nearest button, at most one button's height away. Above the
// buttons only when the click there would take no unit, infantry, aircraft or building (they come first). Measured in
// window points, so map zoom (the bar keeps the base scale while the view is zoomed), the render scale
// and Game interface size leave the zones the size of the buttons as shown. The buttons and the object
// test are the game's (ra2_native_command_bar_buttons, ra2_native_object_at: ra2/glue/tab_native.inc,
// zoom_native.inc; yr/glue/yr_app_hooks.cpp); the weak defaults have no bar. Touch only: the mouse's
// clicks are the original's. Not an Enhancements row: it changes where a touch lands, not what the
// game does with a click (the original had no touch input to keep).
extern "C" __attribute__((weak)) int ra2_native_command_bar_buttons(int *, int) { return 0; }
extern "C" __attribute__((weak)) int ra2_native_object_at(int, int) { return 0; }
bool touch_snap(float *x, float *y)
{
    if (ra2port_menu_shown() || !ra2_enh_game_in_play() || *x >= pic_w - kSidebarWidth) return false;
    // Native touch: the bar's buttons are shown apart from the map, each in a cell that takes the whole cell's taps
    // (region_to_game); the zones measured through game_to_window would be the packed cells' crops, not where the
    // buttons are shown, and moved taps onto the wrong button (the user's Mi 9).
    if (native_laid) return false;
    constexpr int kMaxButtons = 16;
    int r[4 * kMaxButtons];
    int n = ra2_native_command_bar_buttons(r, kMaxButtons);
    if (n <= 0) return false;
    for (int i = 0; i < n; ++i)   // on a button (game pixels): the game's
        if (*x >= r[4 * i] && *x < r[4 * i] + r[4 * i + 2] && *y >= r[4 * i + 1] && *y < r[4 * i + 1] + r[4 * i + 3]) return false;
    float tx = 0, ty = 0;
    game_to_window(*x, *y, &tx, &ty);
    struct Box { float x0, y0, x1, y1; } box[kMaxButtons];
    float size = 0, top = 1e9f, bottom = -1e9f, left = 1e9f, right = -1e9f;
    for (int i = 0; i < n; ++i) {
        const int *b = r + 4 * i;
        if (b[2] <= 1 || b[3] <= 1) { box[i] = {0, 0, -1, -1}; continue; }
        float ax = 0, ay = 0, bx = 0, by = 0;
        game_to_window((float)b[0], (float)b[1], &ax, &ay);
        game_to_window((float)(b[0] + b[2] - 1), (float)(b[1] + b[3] - 1), &bx, &by);
        float px = (bx - ax) / (b[2] - 1), py = (by - ay) / (b[3] - 1);   // window points per game pixel
        box[i] = {ax, ay, ax + b[2] * px, ay + b[3] * py};
        if (tx >= box[i].x0 && tx < box[i].x1 && ty >= box[i].y0 && ty < box[i].y1) return false;   // on a button: the game's
        size = SDL_max(size, box[i].y1 - box[i].y0);
        top = SDL_min(top, box[i].y0);
        bottom = SDL_max(bottom, box[i].y1);
        left = SDL_min(left, box[i].x0);
        right = SDL_max(right, box[i].x1);
    }
    if (size <= 0) return false;
    static int logged[4] = {-1, -1, -1, -1};
    if (logged[0] != n || logged[1] != r[0] || logged[2] != r[4 * (n - 1)] || logged[3] != (int)size) {
        logged[0] = n, logged[1] = r[0], logged[2] = r[4 * (n - 1)], logged[3] = (int)size;
        char list[512];
        int used = 0;
        for (int i = 0; i < n && used < (int)sizeof list - 40; ++i)
            used += snprintf(list + used, sizeof list - used, " %d,%d %dx%d", r[4 * i], r[4 * i + 1], r[4 * i + 2], r[4 * i + 3]);
        fprintf(stderr, "touch: command bar buttons (game pixels):%s; zones from %.1f points (the button height)\n", list, size);
    }
    float margin = size / 2;
    if (tx < left - margin || tx > right + margin || ty < top - margin) return false;
    int best = -1;
    float best_d = 0;
    for (int i = 0; i < n; ++i) {
        if (box[i].x1 <= box[i].x0) continue;
        float dx = SDL_max(SDL_max(box[i].x0 - tx, tx - box[i].x1), 0.0f);
        float dy = SDL_max(SDL_max(box[i].y0 - ty, ty - box[i].y1), 0.0f);
        if (ty > bottom) dy = 0;   // below the buttons, still the bar: only across counts
        float d = sqrtf(dx * dx + dy * dy);
        if (best < 0 || d < best_d) { best = i; best_d = d; }
    }
    if (best < 0 || best_d > size) return false;
    if (int kind = ty < top ? ra2_native_object_at((int)*x, (int)*y) : 0) {
        fprintf(stderr, "touch: tap at %.0f,%.0f near the command bar is on an object (RTTI %d): not snapped\n", *x, *y, kind - 1);
        return false;
    }
    const int *b = r + 4 * best;
    *x = (float)(b[0] + b[2] / 2);
    *y = (float)(b[1] + b[3] / 2);
    return true;
}
// The menus' tap zones (lane A3, the user's Mi 9: the menus' buttons are a few millimetres tall on a phone): a tap in a
// menu or dialog that lands on none of its controls but within kMenuReach points of one is moved just inside the
// nearest (ra2port_dialog_targets: the dialog on top, the controls a click can take). Points, not game pixels: the
// reach is the same size on the glass whatever the picture's scale. Touch only, as the command bar's zones.
extern "C" int ra2port_dialog_targets(int *out, int max);   // port/src/user32.cpp
bool touch_snap_menu(float *x, float *y)
{
    constexpr float kMenuReach = 20;   // points (about 3 mm)
    constexpr int kMax = 96;
    if (!ra2port_menu_shown() || ra2port::movie_playing()) return false;
    int r[4 * kMax];
    int n = ra2port_dialog_targets(r, kMax);
    if (n <= 0) return false;
    float ax = 0, ay = 0, bx = 0, by = 0;
    game_to_window(*x, *y, &ax, &ay);
    game_to_window(*x + 100, *y, &bx, &by);
    float per_game = (bx - ax) / 100;   // window units per game pixel
    if (per_game <= 0) return false;
    float per_point = (float)units_per_point();
    float reach = kMenuReach * per_point / per_game;   // game pixels
    int best = -1;
    float best_d = 0;
    for (int i = 0; i < n; ++i) {
        const int *b = r + 4 * i;
        float x0 = (float)b[0], y0 = (float)b[1], x1 = (float)(b[0] + b[2]), y1 = (float)(b[1] + b[3]);
        if (*x >= x0 && *x < x1 && *y >= y0 && *y < y1) return false;   // on a control: the game's
        float dx = SDL_max(SDL_max(x0 - *x, *x - x1), 0.0f), dy = SDL_max(SDL_max(y0 - *y, *y - y1), 0.0f);
        float d = sqrtf(dx * dx + dy * dy);
        if (best < 0 || d < best_d) { best = i; best_d = d; }
    }
    if (best < 0 || best_d > reach) return false;
    const int *b = r + 4 * best;
    float mx = SDL_min(2.0f, b[2] / 2.0f), my = SDL_min(2.0f, b[3] / 2.0f);
    *x = SDL_clamp(*x, b[0] + mx, b[0] + b[2] - 1 - mx);
    *y = SDL_clamp(*y, b[1] + my, b[1] + b[3] - 1 - my);
    return true;
}
// A hold recognised (lane A2): a short vibration where the device has one (hostos::haptic). RA2_NATIVE_HAPTICS=0 turns
// it off (the system's own touch feedback setting also does, on iOS and Android).
bool haptics_on()
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RA2_NATIVE_HAPTICS");
        on = !(e && *e == '0');
    }
    return on == 1;
}
void touch_held()
{
    if (!haptics_on()) return;
    fprintf(stderr, "touch: haptic (hold)\n");
    hostos::haptic(hostos::Haptic::hold);
}
const touch::Output touch_out = {touch_move, touch_button, touch_pan_logged, touch_wheel_logged, touch_zoom,
                                 touch_team_button, touch_snap, touch_held, touch_snap_menu};

// Apple Pencil Pro squeezes (hostos::pencil_squeeze_watch; user request). A squeeze let go with the tip
// off the screen is a right click where the pencil hovers. With the tip on the screen while squeezed the
// pencil's drag scrolls as a finger's swipe does (the map, the sidebar's list, a menu's list), and a
// squeezed tap with no drag is a right click there. Unsqueezed, the pencil stays the mouse: a tap is the
// left click, a drag the selection box.
bool squeeze_held = false, squeeze_used = false;
bool pen_scroll = false, pen_scroll_moved = false;
float pen_x0 = 0, pen_y0 = 0, pen_last_x = 0, pen_last_y = 0, pen_wheel_rest = 0;
float pen_hover_x = -1, pen_hover_y = -1;   // the pencil's last point (game pixels; -1: none yet)
void pen_right_click(float x, float y)
{
    hold_pen_off_edges(x, y);
    fprintf(stderr, "pencil: right click at %.0f,%.0f\n", x, y);
    touch_move(x, y);
    touch_button(1, true, x, y);
    touch_button(1, false, x, y);
}
void pencil_squeezed(int phase, bool hovering, double wx, double wy)
{
    if (phase == 0) {
        squeeze_held = true;
        squeeze_used = pen_scroll;
        fprintf(stderr, "pencil: squeeze\n");
        return;
    }
    if (phase == 1) return;
    bool was = squeeze_held;
    squeeze_held = false;
    if (phase != 2 || !was || squeeze_used || pen_scroll) return;
    float x = pen_hover_x, y = pen_hover_y;
    if (hovering) window_to_game((float)wx, (float)wy, &x, &y);
    if (x < 0) return;
    pen_right_click(x, y);
}
// The squeezed pencil's drag: past the touch slop it pans the map or turns a list's wheel (touch.cpp's swipe).
void pen_scroll_move(float x, float y)
{
    if (!pen_scroll_moved) {
        if (hypotf(x - pen_x0, y - pen_y0) <= 10.0f) return;
        pen_scroll_moved = true;
        fprintf(stderr, "pencil: squeezed drag from %.0f,%.0f: scroll\n", pen_x0, pen_y0);
    }
    float dx = x - pen_last_x, dy = y - pen_last_y;
    pen_last_x = x;
    pen_last_y = y;
    if (!ra2port_menu_shown() && pen_x0 >= pic_w - 168) {
        // The sidebar's list: the pen down pulls it down (earlier items), as touch.cpp's wheel state.
        pen_wheel_rest += dy;
        int notches = 0;
        while (pen_wheel_rest >= 40.0f) { ++notches; pen_wheel_rest -= 40.0f; }
        while (pen_wheel_rest <= -40.0f) { --notches; pen_wheel_rest += 40.0f; }
        if (notches) touch_wheel_logged(notches, pen_x0, pen_y0);
    } else {
        touch_pan_logged(-dx, -dy, x, y);
    }
}
// The pencil's mouse events (SDL_PEN_MOUSEID) while squeezed or scrolling: true when taken here.
bool pen_scroll_event(Uint32 type, int button, float x, float y)
{
    if (type == SDL_EVENT_MOUSE_MOTION) {
        if (pen_scroll) pen_scroll_move(x, y);
        else { pen_hover_x = x; pen_hover_y = y; }
        return pen_scroll;
    }
    if (button != SDL_BUTTON_LEFT) return pen_scroll;
    if (type == SDL_EVENT_MOUSE_BUTTON_DOWN && squeeze_held && !pen_scroll) {
        pen_scroll = true;
        pen_scroll_moved = false;
        squeeze_used = true;
        pen_x0 = pen_last_x = x;
        pen_y0 = pen_last_y = y;
        pen_wheel_rest = 0;
        return true;
    }
    if (type == SDL_EVENT_MOUSE_BUTTON_UP && pen_scroll) {
        pen_scroll = false;
        if (!pen_scroll_moved) pen_right_click(pen_x0, pen_y0);
        return true;
    }
    return pen_scroll;
}
// An input script's point (test scaffolding): "@team=N" is the middle of command-bar team button N
// (found through the same hook; lane Y15), anything else the port's and the game's resolvers.
int script_resolve_point(const char *spec, int *x, int *y)
{
    if (strncmp(spec, "team=", 5)) return ra2port_resolve_point(spec, x, y);
    int team = atoi(spec + 5), n = 0;
    long sx = 0, sy = 0;
    for (int py = 0; py < 2048; py += 2)
        for (int px = 0; px < 4096; px += 2)
            if (ra2_native_team_button_at(px, py) == team) { sx += px; sy += py; ++n; }
    if (!n) return 0;
    *x = (int)(sx / n);
    *y = (int)(sy / n);
    return 1;
}

void redraw();
// The glass toolbar shows the toggles' states and the scale (Scout1249).
void sync_toolbar()
{
    if (!system_toolbar) return;
    for (int i = 0; i < kToggleCount; ++i)
        hostos::toolbar_set(i, toggles[i].on || (i == kKeysToggle && (text_input_on || game_kb)), nullptr);
    hostos::keys_button_set(toggles[kKeysToggle].on || text_input_on);
}
void press_toggle(int i);
void set_modifier_toggle(int i, bool on);
void set_attack_move(bool on);
// The toolbar's game commands by unique name (ra2_native_command: ra2/glue/mainloop_native.inc,
// yr/glue/yr_app_hooks.cpp; the weak default has none), run by the next frame() on the game's
// thread, as a hotkey's command runs from the game loop.
extern "C" __attribute__((weak)) int ra2_native_command(const char *) { return 0; }
std::vector<const char *> pending_commands;
void queue_command(const char *name)
{
    fprintf(stderr, "host: command %s queued\n", name);
    pending_commands.push_back(name);
}
// The one-shot modes off (Select; Fire, Move and A-Move with One-shot orders on; never Add):
// kModeReleaseMs after the touch's left release on the map, so the game has taken the click with
// its modifiers still held.
void release_modes();
// A floating button or a toolbar item, as its button sends it. A hidden control cannot be
// touched: the input script's and RA2_NATIVE_TOOLBAR_TAPS' taps on one do nothing.
void toolbar_tapped(int i)
{
    if (haptics_on()) hostos::haptic(hostos::Haptic::button);
    if (i == kKbPanel) return;      // between the game keyboard's keys
    if (i <= kKbBase && i > kKbBase - kKbKeys) {
        if (!kb_shown()) {
            fprintf(stderr, "host: game keyboard key tapped while hidden: nothing\n");
            return;
        }
        kb_tapped(kKbBase - i);
        return;
    }
    if (i <= kStripBase && i > kStripBase - kStripItems) {
        int item = kStripBase - i;
        if (controls != Controls::play) {
            fprintf(stderr, "host: strip %s tapped while hidden: nothing\n", kStripLabels[item]);
            return;
        }
        fprintf(stderr, "host: strip %s tapped\n", kStripLabels[item]);
        ra2_native_sidebar_command(item);
        return;
    }
    if (i == kSkipButton || i == kKeysButton) {
        bool shown = controls == (i == kSkipButton ? Controls::movie : Controls::menu) && !keys_hidden(i);
        if (!shown) {
            fprintf(stderr, "host: %s button tapped while hidden: nothing\n", i == kSkipButton ? "skip" : "keys");
            return;
        }
        fprintf(stderr, "host: %s button tapped\n", i == kSkipButton ? "skip" : "keys");
        if (i == kSkipButton) press_escape();
        else press_toggle(kKeysToggle);
        return;
    }
    if (i == kHideItem && controls == Controls::play && !system_toolbar) {
        column_hidden = !column_hidden;
        if (column_hidden) {        // a mode left on would hold its key unseen
            set_attack_move(false);
            for (int j = kFireToggle; j <= kAddToggle; ++j) set_modifier_toggle(j, false);
        }
        fprintf(stderr, "host: touch column %s\n", column_hidden ? "hidden" : "shown");
        redraw();
        return;
    }
    if (controls != Controls::play || keys_hidden(i) || column_hidden || i >= kToggleCount) {
        fprintf(stderr, "host: toolbar item %d tapped while hidden: nothing\n", i);
        return;
    }
    press_toggle(i);
}
void keys_button_tapped() { toolbar_tapped(kKeysButton); }
// Escape as the keyboard sends it (lane I: the toolbar's Esc and the Skip button over a
// cutscene, which BinkClass::Play 0x00430430 ends on key 0x81B): a key press and release
// through SDL's own key events, read at the next event pump like a real key.
void press_key(SDL_Keycode key, SDL_Scancode code, const char *name)
{
    fprintf(stderr, "host: %s pressed (touch control)\n", name);
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.key = key;
    e.key.scancode = code;
    e.key.down = true;
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_KEY_UP;
    e.key.down = false;
    SDL_PushEvent(&e);
}
void press_escape() { press_key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, "Escape"); }
// A modifier held for a toggle: down while any toggle that holds it is on.
void hold_modifier(int vk, bool on)
{
    HWND w = ra2port::main_window();
    ra2port::set_key_state(vk, on);
    ra2port::post_message(w, on ? 0x0100 : 0x0101, (WPARAM)vk, (LPARAM)(on ? 1 : (1 | (3u << 30))));
}
// Fire, Move or Add on or off: its modifier held while on.
void set_modifier_toggle(int i, bool on)
{
    Toggle &t = toggles[i];
    if (t.on == on) return;
    t.on = on;
    hold_modifier(t.vk, on);
    fprintf(stderr, "host: toggle %s %s\n", t.label, on ? "on" : "off");
}
// Attack-move on or off: Ctrl and Shift held together while on, so every left click is an
// attack-move, until A-Move is tapped again or another mode is picked (lane C10: a toggle like
// Fire, Move and Add; it was armed for one tap, which lane I's 250 ms expiry after the release
// ended). With Enhancements > One-shot orders on, one touch on the map turns it off (release_modes). Fire, Move, Add and A-Move are one either-or group: the other three are turned off
// first, so the modifiers held are A-Move's alone.
void set_attack_move(bool on)
{
    if (toggles[kAttackMove].on == on) return;
    if (on)
        for (int i = kFireToggle; i <= kAddToggle; ++i) set_modifier_toggle(i, false);
    toggles[kAttackMove].on = on;
    hold_modifier(0x11, on);
    hold_modifier(0x10, on);
    fprintf(stderr, "host: attack-move %s\n",
            !on ? "off" : oneshot_orders ? "on (for one tap: One-shot orders)" : "on (every tap until A-Move is tapped again)");
    sync_toolbar();
    redraw();
}
void press_toggle(int i)
{
    Toggle &t = toggles[i];
    if (i == kEscItem) {
        press_escape();
    } else if (i == kGuardItem) {
        press_key(SDLK_G, SDL_SCANCODE_G, "G (Guard)");
    } else if (i == kStopItem) {
        queue_command("StopObject");
    } else if (i == kScatterItem) {
        queue_command("ScatterObject");
    } else if (i == kBaseItem) {
        queue_command("CenterBase");
    } else if (i == kClearItem) {
        queue_command("Unselect");
    } else if (i == kAllItem) {
        queue_command("CombatantSelect");
    } else if (i == kSelectToggle) {
        t.on = !t.on;
        touch::set_select(t.on);
        fprintf(stderr, "host: toggle %s %s\n", t.label, t.on ? "on (a drag draws the selection box)" : "off");
    } else if (i == kAttackMove) {
        set_attack_move(!t.on);
        return;
    } else if (i == kKeysToggle && controls == Controls::play) {
        // In play Keys is the game keyboard (drawn by the host: Ctrl, Shift, Alt, the numbers and letters, its own
        // Hide; user 2026-12-26: the system keyboard covered the bar's Keys and had no Ctrl). The system keyboard stays
        // for text: a focused edit field, chat.
        set_game_keyboard(!game_kb);
    } else if (i == kKeysToggle) {
        // A toggle of the keyboard as shown (lane C13): up (asked for, or raised by an edit
        // control's focus) it goes away and stays away while that focus lasts; down it comes up.
        bool shown = t.on || text_input_on;
        t.on = !shown;
        keys_dismissed = shown;
        fprintf(stderr, "host: toggle %s %s\n", t.label, t.on ? "on" : "off");
    } else if (t.vk) {
        // Fire, Move or Add. The four modes (with A-Move) are one either-or group (lane C10,
        // user): picking one turns the others off first, so only its own modifier is held;
        // tapping the lit one turns it off.
        bool on = !t.on;
        if (on) {
            set_attack_move(false);
            for (int j = kFireToggle; j <= kAddToggle; ++j)
                if (j != i) set_modifier_toggle(j, false);
        }
        set_modifier_toggle(i, on);
    } else {
        t.on = !t.on;
        fprintf(stderr, "host: toggle %s %s\n", t.label, t.on ? "on" : "off");
    }
    sync_toolbar();
    redraw();
}
void release_modes()
{
    fprintf(stderr, "host: one-shot modes off after their tap\n");
    if (oneshot_orders) {
        set_attack_move(false);
        for (int j = kFireToggle; j < kAddToggle; ++j) set_modifier_toggle(j, false);   // Fire, Move (Add stays on)
    }
    if (toggles[kSelectToggle].on) {
        toggles[kSelectToggle].on = false;
        touch::set_select(false);
    }
    sync_toolbar();
    redraw();
}
// The game keyboard (user 2026-12-26: the system keyboard, raised by the bar's Keys by mistake, covered that Keys, so
// it could not be put away; and the game's hotkeys want Ctrl, Shift and Alt, which it has not). Drawn by the host at
// the top of the map, in play only: four rows of eleven keys, Esc, the numbers, the letters, Tab, Enter, Space, Ctrl,
// Shift, Alt and Hide. Ctrl, Shift and Alt latch (lit) for the next key, which is sent with them held (Ctrl+1 makes
// team 1), then they let go. A key is sent as press_key sends Escape (SDL's key events, read at the next pump); the
// modifiers are held at once (hold_modifier) and let go kKbModMs later, when the game has read the key.
struct KbKey { const char *label; SDL_Keycode key; SDL_Scancode code; int vk; };   // vk: a modifier's, or -1 Hide
constexpr Uint64 kKbModMs = 200;
const KbKey kKb[kKbKeys] = {
    {"ESC", SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, 0}, {"1", SDLK_1, SDL_SCANCODE_1, 0}, {"2", SDLK_2, SDL_SCANCODE_2, 0},
    {"3", SDLK_3, SDL_SCANCODE_3, 0}, {"4", SDLK_4, SDL_SCANCODE_4, 0}, {"5", SDLK_5, SDL_SCANCODE_5, 0},
    {"6", SDLK_6, SDL_SCANCODE_6, 0}, {"7", SDLK_7, SDL_SCANCODE_7, 0}, {"8", SDLK_8, SDL_SCANCODE_8, 0},
    {"9", SDLK_9, SDL_SCANCODE_9, 0}, {"0", SDLK_0, SDL_SCANCODE_0, 0},
    {"TAB", SDLK_TAB, SDL_SCANCODE_TAB, 0}, {"Q", SDLK_Q, SDL_SCANCODE_Q, 0}, {"W", SDLK_W, SDL_SCANCODE_W, 0},
    {"E", SDLK_E, SDL_SCANCODE_E, 0}, {"R", SDLK_R, SDL_SCANCODE_R, 0}, {"T", SDLK_T, SDL_SCANCODE_T, 0},
    {"Y", SDLK_Y, SDL_SCANCODE_Y, 0}, {"U", SDLK_U, SDL_SCANCODE_U, 0}, {"I", SDLK_I, SDL_SCANCODE_I, 0},
    {"O", SDLK_O, SDL_SCANCODE_O, 0}, {"P", SDLK_P, SDL_SCANCODE_P, 0},
    {"CTRL", 0, SDL_SCANCODE_UNKNOWN, 0x11}, {"A", SDLK_A, SDL_SCANCODE_A, 0}, {"S", SDLK_S, SDL_SCANCODE_S, 0},
    {"D", SDLK_D, SDL_SCANCODE_D, 0}, {"F", SDLK_F, SDL_SCANCODE_F, 0}, {"G", SDLK_G, SDL_SCANCODE_G, 0},
    {"H", SDLK_H, SDL_SCANCODE_H, 0}, {"J", SDLK_J, SDL_SCANCODE_J, 0}, {"K", SDLK_K, SDL_SCANCODE_K, 0},
    {"L", SDLK_L, SDL_SCANCODE_L, 0}, {"ENTER", SDLK_RETURN, SDL_SCANCODE_RETURN, 0},
    {"SHIFT", 0, SDL_SCANCODE_UNKNOWN, 0x10}, {"Z", SDLK_Z, SDL_SCANCODE_Z, 0}, {"X", SDLK_X, SDL_SCANCODE_X, 0},
    {"C", SDLK_C, SDL_SCANCODE_C, 0}, {"V", SDLK_V, SDL_SCANCODE_V, 0}, {"B", SDLK_B, SDL_SCANCODE_B, 0},
    {"N", SDLK_N, SDL_SCANCODE_N, 0}, {"M", SDLK_M, SDL_SCANCODE_M, 0}, {"SPACE", SDLK_SPACE, SDL_SCANCODE_SPACE, 0},
    {"ALT", 0, SDL_SCANCODE_UNKNOWN, 0x12}, {"HIDE", 0, SDL_SCANCODE_UNKNOWN, -1}};
bool kb_latched[3] = {false, false, false};     // Ctrl, Shift, Alt
int kb_held = 0;                                // bits 1 Ctrl, 2 Shift, 4 Alt: held for a key just sent
Uint64 kb_release_ms = 0;
int kb_mod_index(int vk) { return vk == 0x11 ? 0 : vk == 0x10 ? 1 : 2; }
const int kKbModVk[3] = {0x11, 0x10, 0x12};
// A modifier one of the toggles holds (Fire Ctrl, Add Shift, Move Alt, A-Move Ctrl and Shift) stays down.
bool toggle_holds(int vk)
{
    if (vk == 0x11) return toggles[kFireToggle].on || toggles[kAttackMove].on;
    if (vk == 0x10) return toggles[kAddToggle].on || toggles[kAttackMove].on;
    return toggles[kMoveToggle].on;
}
void kb_release_held()
{
    for (int m = 0; m < 3; ++m)
        if ((kb_held & (1 << m)) && !toggle_holds(kKbModVk[m])) hold_modifier(kKbModVk[m], false);
    kb_held = 0;
    kb_release_ms = 0;
}
void set_game_keyboard(bool on)
{
    if (on == game_kb) return;
    game_kb = on;
    if (!on) {
        for (bool &l : kb_latched) l = false;
        if (kb_held) kb_release_held();
    }
    fprintf(stderr, "host: game keyboard %s\n", on ? "shown" : "hidden");
    sync_toolbar();
    redraw();
}
// The keyboard's panel and its keys in window points: across the map's width (left of the sidebar or Native touch's
// panel) at the top of the usable area.
hostos::Rect kb_panel_rect()
{
    const double k = units_per_point(), pad = 4 * k;
    float sx = 0, sy = 0;
    game_to_window((float)(pic_w - 168), 0, &sx, &sy);
    double right = usable.x + usable.w;
    if (native_laid && np.panel.w > 0) right = SDL_min(right, np.panel.x);
    else if (sx > usable.x + usable.w * 0.5) right = SDL_min(right, (double)sx);
    double left = usable.x + corner_clear(corner_radius(), pad);
    if (!native_laid && !system_toolbar) {      // right of the drawn column of touch controls (one or two wide)
        int first = 0, count = shown_buttons(&first);
        for (int j = 0; j < count; ++j) {
            hostos::Rect r = toggle_rect(first + j);
            if (r.w > 0) left = SDL_max(left, r.x + r.w + pad);
        }
    }
    double kw = SDL_min(60 * k, (right - left - 2 * pad) / kKbCols);
    double kh = SDL_min(44 * k, SDL_max(30 * k, usable.h * 0.1));
    double w = kw * kKbCols + 2 * pad, h = kh * kKbRows + 2 * pad;
    return hostos::Rect{left + (right - left - w) / 2, usable.y + pad, w, h};
}
hostos::Rect kb_key_rect(int i)
{
    const double k = units_per_point(), pad = 4 * k;
    hostos::Rect p = kb_panel_rect();
    double kw = (p.w - 2 * pad) / kKbCols, kh = (p.h - 2 * pad) / kKbRows, g = 2 * k;
    return hostos::Rect{p.x + pad + (i % kKbCols) * kw + g / 2, p.y + pad + (i / kKbCols) * kh + g / 2, kw - g, kh - g};
}
bool kb_shown() { return game_kb && touch_ui && controls == Controls::play; }
// The game keyboard's key under a window point (kKbBase - key), kKbPanel between its keys, or -1.
int kb_at(float wx, float wy)
{
    if (!kb_shown()) return -1;
    hostos::Rect p = kb_panel_rect();
    if (wx < p.x || wx >= p.x + p.w || wy < p.y || wy >= p.y + p.h) return -1;
    for (int i = 0; i < kKbKeys; ++i) {
        hostos::Rect r = kb_key_rect(i);
        if (wx >= r.x && wx < r.x + r.w && wy >= r.y && wy < r.y + r.h) return kKbBase - i;
    }
    return kKbPanel;
}
void kb_tapped(int i)
{
    const KbKey &key = kKb[i];
    if (key.vk == -1) {
        set_game_keyboard(false);
        return;
    }
    if (key.vk) {
        bool &l = kb_latched[kb_mod_index(key.vk)];
        l = !l;
        fprintf(stderr, "host: game keyboard %s %s\n", key.label, l ? "latched" : "let go");
        redraw();
        return;
    }
    if (kb_held) kb_release_held();     // the last key's modifiers first
    char name[32] = "";
    for (int m = 0; m < 3; ++m) {
        if (!kb_latched[m]) continue;
        kb_latched[m] = false;
        hold_modifier(kKbModVk[m], true);
        kb_held |= 1 << m;
        SDL_strlcat(name, m == 0 ? "Ctrl+" : m == 1 ? "Shift+" : "Alt+", sizeof name);
    }
    SDL_strlcat(name, key.label, sizeof name);
    press_key(key.key, key.code, name);
    if (kb_held) kb_release_ms = SDL_GetTicks() + kKbModMs;
    redraw();
}
void draw_game_keyboard(float density)
{
    if (!kb_shown()) return;
    const float upp = (float)units_per_point();
    hostos::Rect p = kb_panel_rect();
    SDL_FRect panel = {(float)(p.x * density), (float)(p.y * density), (float)(p.w * density), (float)(p.h * density)};
    SDL_SetRenderDrawColor(renderer, 10, 12, 16, 200);
    SDL_RenderFillRect(renderer, &panel);
    for (int i = 0; i < kKbKeys; ++i) {
        hostos::Rect r = kb_key_rect(i);
        SDL_FRect box = {(float)(r.x * density), (float)(r.y * density), (float)(r.w * density), (float)(r.h * density)};
        bool lit = kKb[i].vk > 0 && kb_latched[kb_mod_index(kKb[i].vk)];
        if (lit) SDL_SetRenderDrawColor(renderer, 200, 30, 20, 220);
        else SDL_SetRenderDrawColor(renderer, 40, 44, 52, 230);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, 230, 200, 60, kKb[i].vk ? 230 : 140);
        SDL_RenderRect(renderer, &box);
        const char *label = kKb[i].label;
        float tw = 8.0f * (float)strlen(label);
        float text_scale = density * std::min(1.5f * upp, ((float)r.w - 4 * upp) / tw);
        SDL_SetRenderScale(renderer, text_scale, text_scale);
        SDL_SetRenderDrawColor(renderer, 240, 235, 220, 255);
        SDL_RenderDebugText(renderer, (box.x + box.w / 2) / text_scale - tw / 2, (box.y + box.h / 2) / text_scale - 4, label);
        SDL_SetRenderScale(renderer, 1, 1);
    }
}
// A screen change (lane C13): the keyboard asked for with Keys is put away, and a dismissal
// ends (an edit control focused on the new screen may raise it again).
void keys_screen_changed()
{
    keys_dismissed = false;
    if (toggles[kKeysToggle].on) {
        toggles[kKeysToggle].on = false;
        fprintf(stderr, "host: toggle %s off\n", toggles[kKeysToggle].label);
        sync_toolbar();
    }
}
// The touch controls follow the game (lane C10): the toolbar in play, the Keys button in the
// menus, the Skip button during a cutscene (Controls).
// The main menu shown, no movie and no dialog over it: the app's idle step there (main_menu_idle).
void main_menu_watch()
{
    if (main_menu_idle && !ra2port::movie_playing() && ra2port_menu_shown() && ra2port::main_menu_shown()) main_menu_idle();
}
void show_controls()
{
    main_menu_watch();
    if (!touch_ui) return;
    Controls want = ra2port::movie_playing() ? Controls::movie
                    : ra2port_menu_shown()   ? Controls::menu
                    : ra2_enh_game_in_play() ? Controls::play
                                             : Controls::none;
    if (want == controls) return;
    if (want != Controls::play && game_kb) set_game_keyboard(false);
    // Leaving play: the modes' Ctrl, Alt and Shift must not stay held in a menu or a movie
    // (a held Shift or Ctrl changes what a click does there), and the toolbar showing them is
    // hidden; they start off when play resumes.
    if (controls == Controls::play) {
        set_attack_move(false);
        for (int i = kFireToggle; i <= kAddToggle; ++i) set_modifier_toggle(i, false);
    }
    // The keyboard asked for (Keys) belongs to the screen it was asked on.
    keys_screen_changed();
    controls = want;
    static const char *const names[] = {"none", "play", "menu", "movie"};
    fprintf(stderr, "host: touch controls: %s (toolbar %s, keys button %s, skip button %s)\n", names[(int)want],
            want == Controls::play ? "shown" : "hidden", want == Controls::menu && !keys_hidden(kKeysButton) ? "shown" : "hidden",
            want == Controls::movie ? "shown" : "hidden");
    if (system_toolbar) {
        hostos::toolbar_show(want == Controls::play && !phone_bar_over_system());
        hostos::keys_button_show(want == Controls::menu);
        hostos::skip_button_show(want == Controls::movie);
        sync_toolbar();
        // In play the system's edge gestures wait for a second swipe (lane C22, the user's LAN
        // game: a pan near the bottom edge opened the app switcher and the game went to the
        // background): SDL's view controller then defers every edge
        // (preferredScreenEdgesDeferringSystemGestures) and dims the home indicator. Elsewhere
        // SDL's default.
        SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, want == Controls::play ? "2" : "");
        fprintf(stderr, "host: system edge gestures %s\n", want == Controls::play ? "deferred (play)" : "as the system has them");
    }
    redraw();
}

// SDL's finger events: direct touches only (a Mac trackpad's touches are its mouse and
// wheel). Window-normalised coordinates to points, then to game pixels; scripted fingers
// (input script tdown/tmove/tup) are in game pixels already.
bool unreported_finger = false;   // a finger reached the game during a lifecycle pause (resume_unreported_foreground)
// Scripted fingers held down (input script tdown/tup): no SDL touch device lists them, so
// forget_lost_fingers leaves them alone (Scout1281: on iOS a scripted hold or long swipe was
// forgotten after 250 ms).
uint64_t scripted_down[10];
int scripted_count = 0;
// Touch screen fingers as their events were read (lane L13, Linux). X11 hands a touch to the window
// as XI2 touch events and also, while the mouse is grabbed (full screen), as the core pointer events
// the X server emulates from it, which carry no XIPointerEmulated flag for SDL to drop them by
// (SDL_x11xinput2.c XI_Motion): a mouse event read while a finger is down, or just after the last
// lifts, is that finger's already (touch.cpp has it) and must not reach the game as a second press
// or a pointer jump. Counted in the queue's order, not from SDL's finger lists, which are already
// empty when a quick tap's emulated press is read. iOS and Wayland send none
// (SDL_HINT_TOUCH_MOUSE_EVENTS is off).
int direct_fingers = 0;
Uint64 direct_event_ns = 0, direct_lift_ns = 0;     // the last direct finger event, the last lift (event timestamps)
constexpr Uint64 kTouchMouseNs = 100 * 1000000ull;  // emulated pointer events after the lift
void count_direct_finger(SDL_TouchFingerEvent const &f, Uint32 type)
{
    direct_event_ns = f.timestamp;
    if (type == SDL_EVENT_FINGER_DOWN) ++direct_fingers;
    else if ((type == SDL_EVENT_FINGER_UP || type == SDL_EVENT_FINGER_CANCELED) && direct_fingers > 0 && !--direct_fingers)
        direct_lift_ns = f.timestamp;
}
bool direct_finger_listed()
{
    int devices = 0;
    SDL_TouchID *ids = SDL_GetTouchDevices(&devices);
    bool down = false;
    for (int d = 0; d < devices && !down; ++d) {
        if (SDL_GetTouchDeviceType(ids[d]) != SDL_TOUCH_DEVICE_DIRECT) continue;
        int count = 0;
        SDL_Finger **fingers = SDL_GetTouchFingers(ids[d], &count);
        SDL_free(fingers);
        down = count > 0;
    }
    SDL_free(ids);
    return down;
}
// The left and right buttons whose press was a finger's: their release is too.
bool button_was_touch[2] = {false, false};
// A real (not scripted) mouse event to drop as a touch's own (Linux with the touch controls on).
bool mouse_from_touch(SDL_Event const &e)
{
#if defined(__linux__)
    if (!touch_ui) return false;
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        int b = e.button.button == SDL_BUTTON_RIGHT ? 1 : 0;
        bool was = button_was_touch[b];
        button_was_touch[b] = false;
        return was;
    }
    Uint64 t = e.common.timestamp;
    // A lift never read (the window lost the touch): no finger is listed and none moved for a second.
    if (direct_fingers > 0 && t > direct_event_ns + 1000000000ull && !direct_finger_listed()) direct_fingers = 0;
    bool touching = direct_fingers > 0 || (direct_lift_ns && t >= direct_lift_ns && t - direct_lift_ns < kTouchMouseNs);
    if (!touching) return false;
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        button_was_touch[e.button.button == SDL_BUTTON_RIGHT ? 1 : 0] = true;
        fprintf(stderr, "touch: a mouse press with a finger on the screen: the finger's (dropped)\n");
    }
    return true;
#else
    (void)e;
    return false;
#endif
}
// The pointer in use changed (issue 56). touch_auto and a desktop show the game's cursor always.
void use_mouse(bool mouse)
{
    if (mouse == mouse_in_use) return;
    mouse_in_use = mouse;
    if (!touch_ui || touch_auto) return;
    fprintf(stderr, "host: %s\n", mouse ? "a mouse is the pointer: the game's cursor shown" : "a touch: the game's cursor hidden");
    if (mouse) ra2_native_show_game_cursor();
}
void finger_event(SDL_TouchFingerEvent const &f, Uint32 type)
{
    if (type == SDL_EVENT_FINGER_DOWN && touch_ui) use_mouse(false);
    bool scripted = f.touchID == script_touch;
    if (scripted && type == SDL_EVENT_FINGER_DOWN && scripted_count < 10) scripted_down[scripted_count++] = f.fingerID;
    if (scripted && (type == SDL_EVENT_FINGER_UP || type == SDL_EVENT_FINGER_CANCELED))
        for (int i = 0; i < scripted_count; ++i)
            if (scripted_down[i] == f.fingerID) { scripted_down[i] = scripted_down[--scripted_count]; break; }
    bool direct = !scripted && SDL_GetTouchDeviceType(f.touchID) == SDL_TOUCH_DEVICE_DIRECT;
    // Linux (lane L13): the first touch turns the touch controls on (touch_at_first_touch), and is
    // itself the touch controls' first. A scripted finger stands in for a touch screen (tests; Xvfb
    // has none).
    if (!touch_ui && touch_at_first_touch && type == SDL_EVENT_FINGER_DOWN && (direct || scripted)) {
        touch_ui = touch_auto = true;
        const char *name = direct ? SDL_GetTouchDeviceName(f.touchID) : nullptr;
        fprintf(stderr, "host: touch controls on: a touch from %s%s%s (the mouse stays the pointer)\n",
                direct ? "the touch screen" : "the input script", name ? " " : "", name ? name : "");
        layout_dirty = true;
    }
    if (!scripted && (!touch_ui || !direct)) return;
    if (direct) count_direct_finger(f, type);
    float gx = f.x, gy = f.y;
    if (!scripted && type == SDL_EVENT_FINGER_DOWN && (in_background || (pause_on_focus_loss && !window_focused)))
        unreported_finger = true;     // resume_unreported_foreground
    if (!scripted) {
        int ww = 0, wh = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        float wx = f.x * ww, wy = f.y * wh;
        if (type == SDL_EVENT_FINGER_DOWN) {
            int t = toggle_at(wx, wy);
            if (t != -1) {
                toggle_finger = f.fingerID;
                if (t == kStripBase - 9 || t == kStripBase - 10)   // a scroll button: pressed while held, repeating
                    strip_held = kStripBase - t, strip_held_ms = strip_repeat_ms = SDL_GetTicks();
                toolbar_tapped(t);
                return;
            }
            // A finger on the glass toolbar is its button's (the button's own action presses
            // the item). Should UIKit also hand it to SDL's view, it must not become a tap
            // as well: a tap there would be a click on the map under the toolbar, with A-Move's
            // Ctrl+Shift held, an attack-move there (lane C8).
            if (system_toolbar && !phone_bar_over_system() && hostos::toolbar_hit(wx, wy)) {
                fprintf(stderr, "touch: finger on the toolbar: not the game's\n");
                toggle_finger = f.fingerID;
                return;
            }
        }
        if (toggle_finger && f.fingerID == toggle_finger) {
            if (type == SDL_EVENT_FINGER_UP || type == SDL_EVENT_FINGER_CANCELED) toggle_finger = 0, strip_held = -1;
            return;
        }
        window_to_game(wx, wy, &gx, &gy);
    }
    // A tap on the focused edit control brings back a keyboard put away while it kept the
    // focus (Return, or Keys; lane C14), as tapping an iOS text field does.
    if (type == SDL_EVENT_FINGER_DOWN && keys_dismissed && text_field_focused() && ra2port_focus_at((int)gx, (int)gy)) {
        keys_dismissed = false;
        fprintf(stderr, "host: tap on the edit control: keyboard back\n");
    }
    touch::set_screen(pic_w, pic_h, ra2port_menu_shown() ? 0 : pic_w - 168);
    // Pinch zoom (lane C16): in play with Zoom gestures on; the finger's window point beside its pixel.
    touch::set_pinch(ra2_enh_zoom_gestures() && !ra2port_menu_shown() && !ra2port::movie_playing() && ra2_enh_game_in_play());
    {
        // Scripted fingers (game pixels) take the picture's own mapping, which the zoom leaves alone.
        float pwx = (float)(picture.x + gx * picture.w / (pic_w > 0 ? pic_w : 1));
        float pwy = (float)(picture.y + gy * picture.h / (pic_h > 0 ? pic_h : 1));
        if (!scripted) {
            int ww = 0, wh = 0;
            SDL_GetWindowSize(window, &ww, &wh);
            pwx = f.x * ww;
            pwy = f.y * wh;
        }
        touch::set_window_point(pwx, pwy);
    }
    // When the finger moved, not when the game read the queue (Scout1274): taps queued during
    // one long frame (menus pump seldom) were otherwise read at one time, and two separate
    // quick taps became a two-finger tap. SDL's event timestamps share SDL_GetTicks' clock
    // (nanoseconds); scripted fingers carry none.
    Uint64 now = SDL_GetTicks();
    if (f.timestamp && f.timestamp / 1000000 <= now) {
        // A touch read late (a long frame: loading, the first frame of a game) is logged
        // with its lag, so a gesture decided on these times can be checked (Scout1281).
        if (type != SDL_EVENT_FINGER_MOTION && now - f.timestamp / 1000000 > 150)
            fprintf(stderr, "touch: %s read %llu ms late\n", type == SDL_EVENT_FINGER_DOWN ? "down" : "lift",
                    (unsigned long long)(now - f.timestamp / 1000000));
        now = f.timestamp / 1000000;
    }
    if (type != SDL_EVENT_FINGER_MOTION)
        fprintf(stderr, "touch: %s %llx at %.0f,%.0f (%llu ms)\n", type == SDL_EVENT_FINGER_DOWN ? "down" : type == SDL_EVENT_FINGER_UP ? "lift" : "cancel",
                (unsigned long long)f.fingerID, gx, gy, (unsigned long long)now);
    if (type == SDL_EVENT_FINGER_DOWN) touch::finger_down(f.fingerID, gx, gy, now, touch_out);
    else if (type == SDL_EVENT_FINGER_MOTION) touch::finger_move(f.fingerID, gx, gy, now, touch_out);
    else touch::finger_up(f.fingerID, gx, gy, now, touch_out);
}

// A lifecycle pause whose end SDL never reported (Scout1274; user report: on the iPhone
// Duo the game froze after the glass toolbar was closed). SDL turns the scene's resign
// active into WILL_ENTER_BACKGROUND and a keyboard focus loss, and only its become active
// into the foreground and the focus back. The Duo's logs show "host: background" and
// "focus lost: pause" with touches still reaching the game afterwards and no foreground:
// the pause held for good. When the app has been active again for half a second, or a
// finger reaches the game view (only an active app gets those), the host ends both
// itself, as a foreground would (the game then hears WM_ACTIVATEAPP once more).
// A finger whose lift never reached the gestures (Scout1274; user report: on the Duo the
// taps stopped working for good while the game ran on): touch.cpp then waited for it, a
// two-finger gesture never ended and every later touch was ignored. After the queue is
// drained SDL's own finger lists are current; a finger the gestures hold that no touch
// device has listed for 250 ms is forgotten. iOS only (system_toolbar): scripted fingers
// on the Mac are in no SDL list.
void forget_lost_fingers()
{
    static uint64_t missing_id = 0;
    static Uint64 missing_since = 0;
    if (!system_toolbar || !touch::active()) { missing_since = 0; return; }
    uint64_t held[10];
    int n = touch::finger_list(held, 10);
    int devices = 0;
    SDL_TouchID *ids = SDL_GetTouchDevices(&devices);
    uint64_t lost = 0;
    bool found_lost = false;
    for (int i = 0; i < n && !found_lost; ++i) {
        bool listed = false;
        for (int k = 0; k < scripted_count && !listed; ++k) listed = scripted_down[k] == held[i];
        for (int d = 0; d < devices && !listed; ++d) {
            int count = 0;
            SDL_Finger **fingers = SDL_GetTouchFingers(ids[d], &count);
            for (int k = 0; k < count && !listed; ++k) listed = fingers[k]->id == (SDL_FingerID)held[i];
            SDL_free(fingers);
        }
        if (!listed) { lost = held[i]; found_lost = true; }
    }
    SDL_free(ids);
    Uint64 now = SDL_GetTicks();
    if (!found_lost) { missing_since = 0; return; }
    if (!missing_since || missing_id != lost) { missing_id = lost; missing_since = now; return; }
    if (now - missing_since < 250) return;
    touch::forget_finger(lost, now, touch_out);
    missing_since = 0;
}

void resume_unreported_foreground()
{
    static Uint64 active_since = 0;
    bool stuck = in_background || (pause_on_focus_loss && !window_focused);
    if (!stuck || !touch_ui) { active_since = 0; unreported_finger = false; return; }
    Uint64 now = SDL_GetTicks();
    bool active = hostos::app_active();
    if (!active) active_since = 0;
    else if (!active_since) active_since = now;
    if (!unreported_finger && !(active_since && now - active_since >= 500)) return;
    fprintf(stderr, "host: active again with no foreground from SDL (%s): resume\n", unreported_finger ? "a touch" : "app active");
    unreported_finger = false;
    active_since = 0;
    if (in_background) {
        in_background = false;
        picture_upload_all = hd_upload_all = true;
        picture_drawn = false;
        layout_dirty = true;
        update_pause();
    }
    if (!window_focused) {
        window_focused = true;
        window_focus_ms = now - kFocusSettleMs;
    }
}

void pump_events()
{
    post_nsevent_keys();
    release_held_buttons();
    play_timed();
    if (SDL_IsMainThread()) present_deferred();
    HWND w = ra2port::main_window();
    // The touch controls follow the game: play, menus, cutscenes (lane C10).
    show_controls();
    // A touch screen has no pointer until the first touch, and the game's cursor starts
    // at the screen's top left corner, where a game edge-scrolls the map away (lane I:
    // a checkpoint resumed without a touch showed a black map). The touch app starts
    // with the pointer in the middle of the picture.
    static bool pointer_placed = false;
    if (touch_ui && !touch_auto && w && !pointer_placed) {     // touch_auto: the mouse placed it (lane L13)
        pointer_placed = true;
        pointer_x = pic_w / 2.0f;
        pointer_y = pic_h / 2.0f;
        ra2port::post_message(w, 0x0200, 0, mouse_lparam(pointer_x, pointer_y));   // WM_MOUSEMOVE
    }
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        // Window coordinates to the game's: the presented surface letterboxed
        // into the window (scripted events are in game pixels already).
        bool scripted = (e.type == SDL_EVENT_MOUSE_MOTION && e.motion.which == script_mouse) ||
                        (e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.which == script_mouse) ||
                        ((e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                         e.button.which == script_mouse);
        // RA2_NATIVE_SCRIPT_ONLY=1 (lane P21, the step server's runs; test scaffolding): only scripted input reaches the
        // game, so a player's mouse over the window cannot change a recorded run.
        static const bool script_only = getenv("RA2_NATIVE_SCRIPT_ONLY") && *getenv("RA2_NATIVE_SCRIPT_ONLY") == '1';
        if (script_only && !scripted) {
            bool input = false, ours = false;
            switch (e.type) {
            case SDL_EVENT_MOUSE_MOTION: case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: case SDL_EVENT_MOUSE_WHEEL:
                input = true;
                break;
            case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
                input = true;
                ours = e.key.which == script_keyboard;
                break;
            case SDL_EVENT_FINGER_DOWN: case SDL_EVENT_FINGER_UP: case SDL_EVENT_FINGER_MOTION:
                input = true;
                ours = e.tfinger.touchID == script_touch;
                break;
            case SDL_EVENT_TEXT_INPUT:
                input = true;
                break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:      // the pointer's own (lane P48): only a scripted "leave" counts
                input = true;
                ours = e.window.data1 == kScriptedFocus;
                break;
            default:
                break;
            }
            if (input && !ours) continue;
        }
        const float raw_x = e.button.x, raw_y = e.button.y;     // a mouse button's place in the window
        if (renderer && !scripted) convert_event(e);
        switch (e.type) {
        case SDL_EVENT_QUIT:
            quit();
            break;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
            fullscreen_latched = e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
            apply_mouse_grab();
            layout_dirty = true;
            break;
        case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: {
            // Command-key shortcuts are the Mac's, never the game's: Cmd+Return
            // and Cmd+F toggle fullscreen (Alt+Return too, as Windows ports do);
            // Cmd+Q reaches SDL_EVENT_QUIT through the app menu.
            bool down_key = e.type == SDL_EVENT_KEY_DOWN;
            if (e.key.mod & SDL_KMOD_GUI) {
                if (down_key && !e.key.repeat && (e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER || e.key.key == SDLK_F))
                    set_fullscreen(!is_fullscreen());
                break;
            }
            if (down_key && !e.key.repeat && (e.key.mod & SDL_KMOD_ALT) && e.key.key == SDLK_RETURN) {
                set_fullscreen(!is_fullscreen());
                break;
            }
            int vk = virtual_key(e.key.key);
            if (!vk) break;
            bool down = e.type == SDL_EVENT_KEY_DOWN;
            // Return on a keyboard raised by an edit control's focus puts it away, as iOS text
            // fields do (lane C14); the key still goes to the game. A keyboard asked for with
            // Keys stays (the player types commands). Tapping the field brings it back.
            if (down && vk == 0x0D && text_input_on && !toggles[kKeysToggle].on && !keys_dismissed) {
                keys_dismissed = true;
                fprintf(stderr, "host: Return puts the keyboard away\n");
            }
            ra2port::set_key_state(vk, down);
            LPARAM lp = (LPARAM)(1 | ((int)e.key.scancode << 16) | (down ? 0 : (3u << 30)));
            ra2port::post_message(w, down ? 0x0100 : 0x0101, (WPARAM)vk, lp);   // WM_KEYDOWN/UP
            // TranslateMessage's WM_CHAR for the control keys SDL's text input does not
            // type: Backspace, Tab, Return and Escape (VK codes equal to their characters);
            // the lobby's name field never deleted a character (user report, Scout1209 r17).
            if (down && (vk == 0x08 || vk == 0x09 || vk == 0x0D || vk == 0x1B))
                ra2port::post_message(w, 0x0102, (WPARAM)vk, lp);                 // WM_CHAR
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
            for (const unsigned char *c = (const unsigned char *)e.text.text; *c; ++c)
                if (*c < 0x80) ra2port::post_message(w, 0x0102, *c, 1);   // WM_CHAR (ASCII)
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (e.motion.which == SDL_TOUCH_MOUSEID) break;     // touches have their own gestures (touch.cpp)
            if (!scripted && mouse_from_touch(e)) break;
            clamp_to_picture(e.motion.x, e.motion.y);
            if (e.motion.which != SDL_PEN_MOUSEID && (scripted || e.motion.xrel != 0 || e.motion.yrel != 0)) use_mouse(true);
            if (e.motion.which == SDL_PEN_MOUSEID) {
                hold_pen_off_edges(e.motion.x, e.motion.y);
                if (pen_scroll_event(e.type, 0, e.motion.x, e.motion.y)) break;
            }
            mouse_move(e.motion.x, e.motion.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (e.button.which == SDL_TOUCH_MOUSEID) break;
            if (!scripted && mouse_from_touch(e)) break;
            if (e.button.which != SDL_PEN_MOUSEID) use_mouse(true);
            // A click on a drawn touch control presses it (issue 56: it went to the map under it).
            static bool control_pressed = false;
            if (e.button.button == SDL_BUTTON_LEFT && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                float cx = 0, cy = 0;
                game_to_window(e.button.x, e.button.y, &cx, &cy);
                int t = toggle_at(scripted ? cx : raw_x, scripted ? cy : raw_y);
                control_pressed = t != -1;
                if (control_pressed) {
                    toolbar_tapped(t);
                    break;
                }
            } else if (e.button.button == SDL_BUTTON_LEFT && control_pressed) {
                control_pressed = false;
                break;
            }
            clamp_to_picture(e.button.x, e.button.y);
            if (e.button.button != SDL_BUTTON_LEFT && e.button.button != SDL_BUTTON_RIGHT) break;
            if (e.button.which == SDL_PEN_MOUSEID) {
                hold_pen_off_edges(e.button.x, e.button.y);
                if (pen_scroll_event(e.type, e.button.button, e.button.x, e.button.y)) break;
                if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) release_modes_after_click(e.button.x);
            }
            if (e.button.button == SDL_BUTTON_LEFT && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) left_press_touch = false;
            mouse_button(e.button.button == SDL_BUTTON_RIGHT ? 1 : 0, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN, e.button.x, e.button.y);
            break;
        }
        case SDL_EVENT_FINGER_DOWN: case SDL_EVENT_FINGER_MOTION: case SDL_EVENT_FINGER_UP: case SDL_EVENT_FINGER_CANCELED:
            finger_event(e.tfinger, e.type);
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            hold_cursor_off_edges("the pointer left the window");
            break;
        case SDL_EVENT_WINDOW_MINIMIZED:
            hold_cursor_off_edges("the window was minimised");
            break;
        case SDL_EVENT_WINDOW_RESIZED: case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
        case SDL_EVENT_DISPLAY_ORIENTATION:
            if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) apply_mouse_grab();
            layout_dirty = true;
            window_resized_ms = SDL_GetTicks();
            if (drawable_waiting) redraw();     // the picture held while the drawable had no size (lane P32)
            break;
        case SDL_EVENT_PINCH_UPDATE: {
            // A trackpad pinch zooms the map about the pointer (Zoom gestures, lane C16).
            float mx = 0, my = 0;
            SDL_GetMouseState(&mx, &my);
            zoom_at(e.pinch.scale, mx, my);
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            // A trackpad (fractional, two-axis deltas) over the tactical view
            // pans the map: collected here, handed to the game at the next frame
            // (frame below). SDL's precise deltas are a tenth of the pixels the
            // fingers moved; natural scrolling is already in their sign.
            float wx = e.wheel.mouse_x, wy = e.wheel.mouse_y;
            clamp_to_picture(wx, wy);
            bool precise = e.wheel.x != (float)(int)e.wheel.x || e.wheel.y != (float)(int)e.wheel.y ||
                           (e.wheel.x != 0 && e.wheel.y != 0);
            bool over_sidebar = tex_w > 0 && wx >= tex_w - 168;
            if (!precise && !over_sidebar && e.wheel.y != 0) {
                // A mouse wheel over the map zooms it about the pointer (Zoom gestures, lane C16):
                // 10% a notch, up zooms in.
                float gy = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
                float ww = 0, wh = 0;
                game_to_window(wx, wy, &ww, &wh);
                if (zoom_at(pow(1.1, gy), ww, wh)) break;
            }
            if (precise && !over_sidebar) {
                // A new gesture (or one that ended in the menus, where no frame
                // runs) starts from nothing.
                if (pan_last_ms && SDL_GetTicks() - pan_last_ms > 250) pan_dx = pan_dy = pan_wheel = 0;
                pointer_x = wx;
                pointer_y = wy;
                // The map follows the fingers: zoomed, each game pixel is map_zoom times larger.
                pan_dx += e.wheel.x * 10.0f * render_scale / (float)map_zoom;
                pan_dy -= e.wheel.y * 10.0f * render_scale / (float)map_zoom;
                pan_last_ms = SDL_GetTicks();
                break;
            }
            // WM_MOUSEWHEEL: Windows_Procedure 0x007375A0 scrolls the sidebar
            // (wheel delta in the high word, 120 per notch; the cursor's screen point).
            if (precise && e.wheel.integer_y == 0) break;     // a trackpad over the sidebar: whole notches only
            int delta = (int)((precise ? (float)e.wheel.integer_y : e.wheel.y) * 120.0f);
            if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) delta = -delta;
            if (delta == 0) break;
            ra2port::post_message(w, 0x020A, (WPARAM)((delta & 0xFFFF) << 16), mouse_lparam(wx, wy));
            break;
        }
        // WM_ACTIVATEAPP on changes only. USER32 activates the game when its first window
        // is shown, as Windows does; macOS then reports the focus once more when the app
        // becomes active, and that second activation made the game redraw the main menu,
        // whose buttons vanished and slid in again (user report, Scout1209 r13).
        // Each WM_ACTIVATEAPP makes the game redraw its menu background over the dialogs
        // (Windows_Procedure 0x007375A0 sets 0x008523DC), which USER32 repaints afterwards.
        // macOS reports short focus bounces (a click on another app's window that returns,
        // Cmd+Tab passing over the game, a focus report while the app activates): told of
        // each one the game redrew the menu without its buttons, and a loss right after a
        // gain left them missing while the window was in the background (user report,
        // Scout1223). The game hears of a focus change once it has held for 150 ms.
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if (ignore_system_focus && e.window.data1 != kScriptedFocus) break;
            window_focused = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
            window_focus_ms = SDL_GetTicks();
            break;
        }
    }
    resume_unreported_foreground();
    background_tick();
    if (window_focused != game_active && SDL_GetTicks() - window_focus_ms >= kFocusSettleMs) {
        game_active = window_focused;
        ra2port::post_message(w, 0x001C, game_active ? 1 : 0, 0);   // WM_ACTIVATEAPP
        // The host pause (Scout1247): the game stops where it is while another app is in
        // front, its clocks with it (a mission's timers and the movies do not run on), once
        // it has read the WM_ACTIVATEAPP above (the pause takes hold at the next empty
        // queue read). Not in a network game, which the other players' games pace.
        if (pause_on_focus_loss) {
            bool pause = !game_active && !ra2_native_network_game();
            if (pause != focus_paused) fprintf(stderr, "host: focus %s: %s\n", game_active ? "back" : "lost", pause ? "pause" : "resume");
            focus_paused = pause;
            update_pause();
        }
    }
    // Touch: a finger held still becomes a hold; the on-screen keyboard follows an edit
    // control's focus or the KEYS toggle; the layout follows rotation, folding and the
    // safe area (Scout1248).
    touch::tick(SDL_GetTicks(), touch_out);
    forget_lost_fingers();
    touch_moves_due();
    static const bool keep_cursor = getenv("RA2_NATIVE_TOUCH_CURSOR") != nullptr;
    if (touch_ui && !touch_auto && !keep_cursor && !mouse_in_use) ra2_native_hide_game_cursor();     // touch_auto: the mouse's too (lane L13)
    if (render_scale > 1) {
        // A render scale above 1 (lane C16): the layout of a dialog in play follows the dialog on top.
        // (its handle, rectangle and visible controls: the menu's screens change them).
        static int shown[7] = {0, 0, 0, 0, 0, 0, 0};
        int d[7] = {0, 0, 0, 0, 0, 0, 0};
        if (!ra2port_top_dialog_rect(d)) d[2] = d[3] = 0;
        int c[64][4];
        d[4] = (int)(ra2port_top_dialog() & 0x7FFFFFFF);
        d[5] = ra2port_top_dialog_controls(c, 64);
        d[6] = ra2_enh_dialog_screen();
        if (memcmp(d, shown, sizeof d) != 0) {
            memcpy(shown, d, sizeof d);
            layout_dirty = true;
        }
    }
    if (touch_ui) {
        // Another dialog on top is another screen (lane C13): the keyboard asked for goes away.
        uintptr_t top = ra2port_top_dialog();
        if (top != top_dialog) {
            top_dialog = top;
            keys_screen_changed();
        }
    }
    if (SDL_HasScreenKeyboardSupport() && window) {
        // A text field with the focus (a Win32 edit control: save descriptions; a Westwood
        // NewEdit: player names) or the game's own edit line (chat and beacon text in network
        // games); lane C14 added the last two.
        bool edit = text_field_focused() || ra2_native_message_edit_open();
        // The keyboard's own hide key stops SDL's text input behind the host's back
        // (SDL_uikitviewcontroller.m keyboardWillHide): taken as a dismissal, as Return is, so a tap
        // on the field (or Keys) brings it back; the host had still thought it shown and never asked
        // again while that focus lasted (lane P17, C14-kbd).
        if (text_input_on && !SDL_TextInputActive(window)) {
            text_input_on = false;
            keys_dismissed = true;
            toggles[kKeysToggle].on = false;
            fprintf(stderr, "host: on-screen keyboard put away by its hide key\n");
            sync_toolbar();
        }
        if (!edit && keys_dismissed && !toggles[kKeysToggle].on) keys_dismissed = false;   // the focus left the edit control
        bool want = toggles[kKeysToggle].on || (edit && !keys_dismissed);
        if (want != text_input_on) {
            text_input_on = want;
            if (want) SDL_StartTextInput(window); else SDL_StopTextInput(window);
            fprintf(stderr, "host: on-screen keyboard %s\n", want ? "shown" : "hidden");
            sync_toolbar();
        }
    }
    if (layout_dirty) {
        bool was = folded;
        update_layout();
        if (was != folded) update_pause();
        redraw();
    }
}

// Presents are coalesced to the message pump (user report 2026-11-09, M20:
// the sidebar flickered while a building was produced). The game draws on the
// DirectDraw primary in steps: it hides the mouse (the mouse thread erases the
// cursor and unlocks the primary), redraws the sidebar or the tactical view,
// then shows the mouse again. On Windows the primary is the screen and those
// steps last microseconds; presenting each one held an intermediate state
// (the cursor erased, a cameo half drawn) on screen until the next present,
// every frame. Each primary update now records the frame; the main thread
// presents it at its next event pump (once per Main_Loop frame, as the game
// reads input) or at once when nothing was presented for 100 ms (loading
// screens and other loops that draw without pumping).
void present(const void *pixels, int width, int height, int pitch, int bits)
{
    if (!renderer || bits != 16) return;
    if (!deferred_lock) return;
    SDL_LockMutex(deferred_lock);
    deferred = Deferred{pixels, width, height, pitch};
    SDL_UnlockMutex(deferred_lock);
    deferred_pending = true;
    if (SDL_IsMainThread() && SDL_GetTicks() - last_present_ms >= 100) present_deferred();
}

// The touch controls over the picture (Scout1248): the toggles, and while the device
// is folded a note in place of the game.
// Native touch's art (lane A3, the user 2026-12-19: "more modern"): drawn here at the screen's own resolution, nothing
// from the game's files. Dark graphite panels with thin light and dark edges and small rounded corners; the side's
// colour (Allied blue, Soviet red, Yuri purple; native_info[7]) only as the accent (the active tab, toggles that are on,
// the credits' sign, the icons' glow). Text in Oxanium (native_text.cpp, each string made once). Shapes are a few
// hundred vertices a frame in a handful of SDL_RenderGeometry calls. Two styles (native_style): 0 solid graphite,
// 1 glass (the bar over the map see-through, a cooler sheen).
namespace nt {
int style()
{
    const char *e = SDL_getenv("RA2_NATIVE_TOUCH_STYLE");
    return e && *e ? (*e == '1' ? 1 : 0) : ra2_enh_native_style();
}
std::vector<SDL_Vertex> batch;
SDL_FColor fc(SDL_Color c) { return SDL_FColor{c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f}; }
SDL_Color mix(SDL_Color a, SDL_Color b, float t)
{
    t = SDL_clamp(t, 0.f, 1.f);
    return SDL_Color{(Uint8)(a.r + (b.r - a.r) * t), (Uint8)(a.g + (b.g - a.g) * t), (Uint8)(a.b + (b.b - a.b) * t), (Uint8)(a.a + (b.a - a.a) * t)};
}
SDL_Color alpha(SDL_Color c, int a) { return SDL_Color{c.r, c.g, c.b, (Uint8)SDL_clamp(a, 0, 255)}; }
void flush()
{
    if (!batch.empty()) SDL_RenderGeometry(renderer, nullptr, batch.data(), (int)batch.size(), nullptr, 0);
    batch.clear();
}
void tri(SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, SDL_FColor ca, SDL_FColor cb, SDL_FColor cc)
{
    batch.push_back(SDL_Vertex{a, ca, {0, 0}});
    batch.push_back(SDL_Vertex{b, cb, {0, 0}});
    batch.push_back(SDL_Vertex{c, cc, {0, 0}});
}
// A rounded rectangle's outline, clockwise from the top left corner's arc (4 points a corner).
int contour(const SDL_FRect &r, float rad, SDL_FPoint *out)
{
    rad = SDL_max(0.f, SDL_min(rad, SDL_min(r.w, r.h) / 2));
    const float cx[4] = {r.x + rad, r.x + r.w - rad, r.x + r.w - rad, r.x + rad};
    const float cy[4] = {r.y + rad, r.y + rad, r.y + r.h - rad, r.y + r.h - rad};
    int n = 0;
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 4; ++i) {
            float a = (float)(SDL_PI_D * (1 + c * 0.5 + i / 6.0));
            out[n++] = SDL_FPoint{cx[c] + rad * SDL_cosf(a), cy[c] + rad * SDL_sinf(a)};
        }
    return n;
}
// Filled, top colour to bottom colour.
void fill(const SDL_FRect &r, float rad, SDL_Color top, SDL_Color bottom)
{
    if (r.w <= 0 || r.h <= 0) return;
    SDL_FPoint p[16];
    int n = contour(r, rad, p);
    auto col = [&](float y) { return fc(mix(top, bottom, (y - r.y) / r.h)); };
    SDL_FPoint c = {r.x + r.w / 2, r.y + r.h / 2};
    for (int i = 0; i < n; ++i) tri(c, p[i], p[(i + 1) % n], col(c.y), col(p[i].y), col(p[(i + 1) % n].y));
}
// An edge w wide inside r's outline, top colour to bottom colour (light above and dark below: raised; the other way:
// sunk).
void ring(const SDL_FRect &r, float rad, float w, SDL_Color top, SDL_Color bottom)
{
    if (r.w <= 2 * w || r.h <= 2 * w) return;
    SDL_FPoint o[16], in[16];
    int n = contour(r, rad, o);
    contour(SDL_FRect{r.x + w, r.y + w, r.w - 2 * w, r.h - 2 * w}, SDL_max(0.f, rad - w), in);
    auto col = [&](float y) { return fc(mix(top, bottom, (y - r.y) / r.h)); };
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        tri(o[i], o[j], in[j], col(o[i].y), col(o[j].y), col(in[j].y));
        tri(o[i], in[j], in[i], col(o[i].y), col(in[j].y), col(in[i].y));
    }
}
void line(SDL_FPoint a, SDL_FPoint b, float w, SDL_Color c)
{
    float dx = b.x - a.x, dy = b.y - a.y, l = SDL_sqrtf(dx * dx + dy * dy);
    if (l <= 0) return;
    float nx = -dy / l * w / 2, ny = dx / l * w / 2;
    SDL_FColor f = fc(c);
    SDL_FPoint p0 = {a.x + nx, a.y + ny}, p1 = {b.x + nx, b.y + ny}, p2 = {b.x - nx, b.y - ny}, p3 = {a.x - nx, a.y - ny};
    tri(p0, p1, p2, f, f, f);
    tri(p0, p2, p3, f, f, f);
}
void disc(SDL_FPoint c, float r, SDL_Color col)
{
    SDL_FColor f = fc(col);
    const int seg = 10;
    for (int i = 0; i < seg; ++i) {
        float a0 = (float)(2 * SDL_PI_D * i / seg), a1 = (float)(2 * SDL_PI_D * (i + 1) / seg);
        tri(c, SDL_FPoint{c.x + r * SDL_cosf(a0), c.y + r * SDL_sinf(a0)}, SDL_FPoint{c.x + r * SDL_cosf(a1), c.y + r * SDL_sinf(a1)}, f, f, f);
    }
}
void rect(const SDL_FRect &r, SDL_Color c) { fill(r, 0, c, c); }

// The icons (unit coordinates, -1 to 1, y down), stroked in the weight of the game's own command-bar icons: a soft
// glow under a bright line. Fire (a crosshair), Move (four arrows), Add (a plus on a selection's corners), Keys (a
// keyboard), Esc (the menu's three lines), Repair (a wrench), Sell (a dollar), Power (a bolt), the bar's handle (a
// chevron, pointing where it moves the bar).
enum Icon { fire, move, add, keys, esc, select_box, clear_sel, select_all, repair, sell, power, close_bar, open_bar, tab_building, tab_defence, tab_infantry, tab_vehicle, row_up, row_down, status };
struct Pen {
    SDL_FPoint o;
    float s, w;
    SDL_Color c;
    SDL_FPoint at(float x, float y) const { return SDL_FPoint{o.x + x * s, o.y + y * s}; }
    void seg(float x0, float y0, float x1, float y1) const
    {
        line(at(x0, y0), at(x1, y1), w, c);
        disc(at(x0, y0), w / 2, c);
        disc(at(x1, y1), w / 2, c);
    }
    void poly(const float *xy, int n, bool closed) const
    {
        for (int i = 0; i + 1 < n; ++i) seg(xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3]);
        if (closed) seg(xy[2 * n - 2], xy[2 * n - 1], xy[0], xy[1]);
    }
    void arc(float cx, float cy, float r, float a0, float a1) const   // degrees
    {
        int steps = SDL_max(4, (int)(SDL_fabsf(a1 - a0) / 15));
        for (int i = 0; i < steps; ++i) {
            float t0 = (float)((a0 + (a1 - a0) * i / steps) * SDL_PI_D / 180), t1 = (float)((a0 + (a1 - a0) * (i + 1) / steps) * SDL_PI_D / 180);
            seg(cx + r * SDL_cosf(t0), cy + r * SDL_sinf(t0), cx + r * SDL_cosf(t1), cy + r * SDL_sinf(t1));
        }
    }
    void dot(float x, float y, float r) const { disc(at(x, y), r * s, c); }
};
void icon_shape(Icon icon, const Pen &p)
{
    switch (icon) {
    case fire:
        p.arc(0, 0, 0.62f, 0, 360);
        p.seg(0, -1, 0, -0.32f); p.seg(0, 0.32f, 0, 1); p.seg(-1, 0, -0.32f, 0); p.seg(0.32f, 0, 1, 0);
        p.dot(0, 0, 0.11f);
        break;
    case move: {
        p.seg(-0.95f, 0, 0.95f, 0); p.seg(0, -0.95f, 0, 0.95f);
        const float h = 0.3f;
        const float r[6] = {0.95f - h, -h, 0.95f, 0, 0.95f - h, h}, l[6] = {-0.95f + h, -h, -0.95f, 0, -0.95f + h, h};
        const float u[6] = {-h, -0.95f + h, 0, -0.95f, h, -0.95f + h}, d[6] = {-h, 0.95f - h, 0, 0.95f, h, 0.95f - h};
        p.poly(r, 3, false); p.poly(l, 3, false); p.poly(u, 3, false); p.poly(d, 3, false);
        break;
    }
    case add: {
        const float L = 0.38f, x0 = -0.95f, y0 = -0.45f, x1 = 0.5f, y1 = 0.95f;
        const float a[6] = {x0, y0 + L, x0, y0, x0 + L, y0}, b[6] = {x0, y1 - L, x0, y1, x0 + L, y1}, c[6] = {x1 - L, y1, x1, y1, x1, y1 - L};
        p.poly(a, 3, false); p.poly(b, 3, false); p.poly(c, 3, false);
        p.seg(0.55f, -0.95f, 0.55f, -0.15f); p.seg(0.15f, -0.55f, 0.95f, -0.55f);
        break;
    }
    case keys: {
        const float box[8] = {-1, -0.62f, 1, -0.62f, 1, 0.62f, -1, 0.62f};
        p.poly(box, 4, true);
        for (int i = 0; i < 4; ++i) p.dot(-0.57f + i * 0.38f, -0.24f, 0.09f);
        for (int i = 0; i < 3; ++i) p.dot(-0.38f + i * 0.38f, 0.06f, 0.09f);
        p.seg(-0.42f, 0.33f, 0.42f, 0.33f);
        break;
    }
    case select_box:     // Select: a dashed box and a pointer at its corner
        for (int i = 0; i < 3; ++i) {
            float a = -0.9f + i * 0.6f;
            p.seg(a, -0.8f, a + 0.3f, -0.8f); p.seg(a, 0.55f, a + 0.3f, 0.55f);
        }
        p.seg(-0.95f, -0.62f, -0.95f, -0.37f); p.seg(-0.95f, -0.05f, -0.95f, 0.3f);
        p.seg(0.6f, -0.62f, 0.6f, -0.37f); p.seg(0.6f, -0.05f, 0.6f, 0.1f);
        { const float arrow[6] = {0.35f, 0.2f, 0.95f, 0.62f, 0.55f, 0.75f}; p.poly(arrow, 3, true); }
        break;
    case clear_sel:      // Clear: a ring with a cross
        p.arc(0, 0, 0.88f, 0, 360);
        p.seg(-0.42f, -0.42f, 0.42f, 0.42f); p.seg(0.42f, -0.42f, -0.42f, 0.42f);
        break;
    case select_all:     // All: three soldiers' heads and shoulders
        for (int i = 0; i < 3; ++i) {
            float cx = -0.62f + i * 0.62f, cy = i == 1 ? -0.2f : 0.05f;
            p.arc(cx, cy - 0.3f, 0.2f, 0, 360);
            p.arc(cx, cy + 0.42f, 0.3f, 180, 360);
        }
        break;
    case esc:
        p.seg(-0.85f, -0.55f, 0.85f, -0.55f); p.seg(-0.85f, 0, 0.85f, 0); p.seg(-0.85f, 0.55f, 0.85f, 0.55f);
        break;
    case repair:
        p.seg(-0.78f, 0.78f, 0.1f, -0.1f);
        p.arc(0.4f, -0.4f, 0.42f, 5, 265);
        break;
    case sell:
        p.arc(0, -0.31f, 0.31f, -30, -270);
        p.arc(0, 0.31f, 0.31f, -90, 150);
        p.seg(0, -0.95f, 0, 0.95f);
        break;
    case power: {
        const float bolt[12] = {0.2f, -1, -0.5f, 0.12f, 0, 0.12f, -0.2f, 1, 0.5f, -0.14f, 0, -0.14f};
        p.poly(bolt, 6, true);
        break;
    }
    // The tabs, in the shapes of the original's own tab icons (TAB0n.SHP): a house, a shield, a soldier standing, a tank
    // seen from the front; drawn in the set's stroke (the originals are 20-pixel art, soft when shown this large).
    case tab_building: {   // a house: pitched roof, walls, a door
        const float roof[6] = {-0.95f, -0.05f, 0, -0.9f, 0.95f, -0.05f};
        p.poly(roof, 3, false);
        const float walls[8] = {-0.68f, -0.2f, -0.68f, 0.9f, 0.68f, 0.9f, 0.68f, -0.2f};
        p.poly(walls, 4, false);
        const float door[8] = {-0.2f, 0.9f, -0.2f, 0.38f, 0.2f, 0.38f, 0.2f, 0.9f};
        p.poly(door, 4, false);
        break;
    }
    case tab_defence: {    // a shield
        const float shield[20] = {-0.78f, -0.72f, 0, -0.95f, 0.78f, -0.72f, 0.76f, 0.05f, 0.6f, 0.45f,
                                  0, 0.95f, -0.6f, 0.45f, -0.76f, 0.05f, -0.78f, -0.72f, 0, -0.95f};
        p.poly(shield, 9, true);
        break;
    }
    case tab_infantry: {   // a soldier standing: head, shoulders and body, arms at the sides, legs
        p.arc(0, -0.7f, 0.22f, 0, 360);
        const float body[8] = {-0.36f, -0.38f, 0.36f, -0.38f, 0.36f, 0.28f, -0.36f, 0.28f};
        p.poly(body, 4, true);
        p.seg(-0.58f, -0.34f, -0.58f, 0.22f);
        p.seg(0.58f, -0.34f, 0.58f, 0.22f);
        p.seg(-0.18f, 0.28f, -0.18f, 0.95f);
        p.seg(0.18f, 0.28f, 0.18f, 0.95f);
        break;
    }
    case tab_vehicle: {    // a tank from the front: turret and gun, hull, a track at each side
        const float turret[8] = {-0.32f, -0.22f, -0.22f, -0.62f, 0.22f, -0.62f, 0.32f, -0.22f};
        p.poly(turret, 4, true);
        p.arc(0, -0.42f, 0.1f, 0, 360);
        const float hull[8] = {-0.58f, -0.22f, 0.58f, -0.22f, 0.5f, 0.6f, -0.5f, 0.6f};
        p.poly(hull, 4, true);
        const float left[8] = {-0.95f, -0.05f, -0.72f, -0.05f, -0.72f, 0.88f, -0.95f, 0.88f};
        const float right[8] = {0.72f, -0.05f, 0.95f, -0.05f, 0.95f, 0.88f, 0.72f, 0.88f};
        p.poly(left, 4, true);
        p.poly(right, 4, true);
        break;
    }
    case status: {   // a flag on its pole: the game's Diplomacy (Briefing) screen
        p.seg(-0.6f, -0.95f, -0.6f, 0.95f);
        const float f[8] = {-0.6f, -0.9f, 0.85f, -0.9f, 0.45f, -0.5f, 0.85f, -0.1f};
        const float g[4] = {0.85f, -0.1f, -0.6f, -0.1f};
        p.poly(f, 4, false);
        p.poly(g, 2, false);
        break;
    }
    case row_up: case row_down: {   // a chevron, up or down
        float d = icon == row_up ? -1.f : 1.f;
        const float a[6] = {-0.6f, -0.25f * d, 0, 0.3f * d, 0.6f, -0.25f * d};
        p.poly(a, 3, false);
        break;
    }
    case close_bar: case open_bar: {
        float d = icon == close_bar ? -1.f : 1.f;
        const float a[6] = {-0.35f * d, -0.6f, 0.15f * d, 0, -0.35f * d, 0.6f};
        const float b[6] = {0.15f * d, -0.6f, 0.65f * d, 0, 0.15f * d, 0.6f};
        if (d < 0) { p.poly(b, 3, false); p.poly(a, 3, false); } else { p.poly(a, 3, false); p.poly(b, 3, false); }
        break;
    }
    }
}
void icon_passes(Icon which, SDL_FPoint centre, float size, SDL_Color core, SDL_Color glow)
{
    float s = size / 2;
    Pen p{centre, s, SDL_max(1.5f, s * 0.15f), glow};
    p.w *= 2.6f;
    icon_shape(which, p);
    p.w /= 2.6f;
    p.c = core;
    icon_shape(which, p);
}
// A faded icon (a dimmed tab or button) drawn stroke by stroke at its alpha shows each overlap (a joint's discs over
// its lines, crossing strokes) brighter. Faded, the icon is drawn opaque into a texture of its own (the glow's
// overlaps kept to the brightest, not summed), then the texture drawn once at the icon's alpha.
SDL_Texture *fade_tex = nullptr;
SDL_Renderer *fade_renderer = nullptr;
int fade_w = 0, fade_h = 0;
bool icon_faded(Icon which, const SDL_FRect &box, float size, SDL_Color core, SDL_Color glow)
{
    static const SDL_BlendMode keep_max = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);
    int w = (int)SDL_ceilf(box.w) + 2, h = (int)SDL_ceilf(box.h) + 2;
    if (fade_renderer != renderer) fade_tex = nullptr, fade_renderer = renderer, fade_w = fade_h = 0;   // the old one went with its renderer
    if (!fade_tex || w > fade_w || h > fade_h) {
        if (fade_tex) SDL_DestroyTexture(fade_tex);
        fade_w = SDL_max(w, fade_w), fade_h = SDL_max(h, fade_h);
        fade_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, fade_w, fade_h);
        if (!fade_tex) { fade_w = fade_h = 0; return false; }
        SDL_SetTextureBlendMode(fade_tex, SDL_BLENDMODE_BLEND);
    }
    flush();
    SDL_Texture *was_target = SDL_GetRenderTarget(renderer);
    SDL_BlendMode was_blend = SDL_BLENDMODE_BLEND;
    SDL_GetRenderDrawBlendMode(renderer, &was_blend);
    if (!SDL_SetRenderTarget(renderer, fade_tex)) return false;
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_RenderClear(renderer);
    // The core's alpha becomes the texture's; the glow keeps its own share of it.
    int a = SDL_max((int)core.a, 1);
    SDL_Color g = alpha(glow, glow.a * 255 / a), c = alpha(core, 255);
    SDL_FPoint centre = {1 + box.w / 2, 1 + box.h / 2};
    float s = size / 2;
    Pen p{centre, s, SDL_max(1.5f, s * 0.15f) * 2.6f, g};
    if (!SDL_SetRenderDrawBlendMode(renderer, keep_max)) SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    icon_shape(which, p);
    flush();
    p.w /= 2.6f;
    p.c = c;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);   // opaque: overlaps the same colour
    icon_shape(which, p);
    flush();
    SDL_SetRenderTarget(renderer, was_target);
    SDL_SetRenderDrawBlendMode(renderer, was_blend);
    SDL_SetTextureAlphaMod(fade_tex, core.a);
    SDL_FRect src = {0, 0, (float)w, (float)h}, dst = {box.x - 1, box.y - 1, (float)w, (float)h};
    SDL_RenderTexture(renderer, fade_tex, &src, &dst);
    return true;
}
void icon(Icon which, const SDL_FRect &box, float size, SDL_Color core, SDL_Color glow)
{
    if (core.a < 255 && icon_faded(which, box, size, core, glow)) return;
    icon_passes(which, SDL_FPoint{box.x + box.w / 2, box.y + box.h / 2}, size, core, glow);
}
}  // namespace nt

int native_side() { return native_info[7] >= 0 && native_info[7] < 3 ? native_info[7] : 0; }
SDL_Color native_accent(int a = 255)
{
    static const SDL_Color c[3] = {{64, 150, 255, 255}, {236, 66, 52, 255}, {170, 92, 245, 255}};
    return nt::alpha(c[native_side()], a);
}
// The icons' colours: the game's own command-bar icons' (sampled): the Allies' blue, the Soviets' and Yuri's gold.
SDL_Color native_icon(int a = 255)
{
    static const SDL_Color c[3] = {{120, 190, 255, 255}, {240, 200, 80, 255}, {240, 200, 80, 255}};
    return nt::alpha(c[native_side()], a);
}
const SDL_Color kInk = {236, 240, 244, 255}, kInkDim = {146, 154, 164, 255}, kInkOff = {86, 92, 100, 255};
SDL_FRect device_rect(const hostos::Rect &r, float density)
{
    return SDL_FRect{(float)(r.x * density), (float)(r.y * density), (float)(r.w * density), (float)(r.h * density)};
}
float native_px(float points, float density) { return SDL_roundf(points * density * (float)units_per_point()); }
// Text in a box: centred, or right-aligned (inset by pad), its capitals centred in the height.
void native_label(const SDL_FRect &box, native_text::Font font, float px, const char *text, SDL_Color colour, int align = 0,
                  float tracking = 0, bool tabular = false, float pad = 0)
{
    const native_text::Text &t = native_text::get(renderer, font, px, text, tracking, tabular);
    if (!t.texture) return;
    float x = align == 0 ? box.x + (box.w - t.w) / 2 : align > 0 ? box.x + box.w - pad - t.w : box.x + pad;
    native_text::draw(renderer, t, x, box.y + (box.h + native_text::cap_height(font, px)) / 2, colour);
}
// A button: graphite, raised (a light top edge, a dark bottom one); on: the accent, lit from inside; flash: the
// accent's edge; dim: flatter.
void native_button_face(const SDL_FRect &b, float density, bool on, bool dim, bool flash)
{
    float rad = native_px(3, density), e = SDL_max(1.f, SDL_floorf(density));
    if (on) {
        nt::fill(b, rad, nt::mix(native_accent(), {255, 255, 255, 255}, 0.12f), nt::mix(native_accent(), {0, 0, 0, 255}, 0.35f));
        nt::ring(b, rad, e, {255, 255, 255, 90}, {0, 0, 0, 90});
    } else {
        nt::fill(b, rad, dim ? SDL_Color{36, 39, 44, 255} : SDL_Color{52, 57, 64, 255}, dim ? SDL_Color{30, 33, 37, 255} : SDL_Color{38, 42, 48, 255});
        nt::ring(b, rad, e, {255, 255, 255, (Uint8)(dim ? 14 : 34)}, {0, 0, 0, 110});
    }
    if (flash) nt::ring(b, rad, 2 * e, native_accent(230), native_accent(230));
}
void draw_native_icon_button(const hostos::Rect &r, float density, nt::Icon icon, bool on, bool dim, bool face)
{
    if (r.w <= 0 || r.h <= 0) return;
    SDL_FRect b = device_rect(r, density);
    float in = native_px(2, density);
    SDL_FRect f = {b.x + in, b.y + in, b.w - 2 * in, b.h - 2 * in};
    if (face) native_button_face(f, density, on, dim, false);
    else if (on) {
        float rad = native_px(3, density);
        nt::fill(f, rad, nt::mix(native_accent(), {255, 255, 255, 255}, 0.1f), nt::mix(native_accent(), {0, 0, 0, 255}, 0.3f));
        nt::ring(f, rad, SDL_max(1.f, SDL_floorf(density)), {255, 255, 255, 80}, {0, 0, 0, 80});
    }
    float size = SDL_min(f.w * 0.85f, f.h * 0.56f);   // a narrow button (the scroll column): as wide as it allows
    SDL_Color core = on ? SDL_Color{255, 255, 255, 255} : dim ? nt::alpha(native_icon(), 90) : native_icon();
    SDL_Color glow = on ? SDL_Color{255, 255, 255, 60} : native_icon(dim ? 20 : 70);
    nt::icon(icon, f, size, core, glow);
}
// Under the picture's regions: the panel and its wells (the radar's, the cells'), the bar.
void draw_native_back(float density)
{
    if (!native_laid) return;
    ra2_native_sidebar_info(native_info);
    const bool glass = nt::style() == 1;
    const float e = SDL_max(1.f, SDL_floorf(density));
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_FRect p = device_rect(np.panel, density);
    if (glass) nt::fill(p, 0, {40, 46, 56, 255}, {20, 23, 29, 255});
    else nt::fill(p, 0, {35, 38, 43, 255}, {24, 26, 30, 255});
    nt::rect(SDL_FRect{p.x, p.y, e, p.h}, {0, 0, 0, 200});
    nt::rect(SDL_FRect{p.x + e, p.y, e, p.h}, {255, 255, 255, (Uint8)(glass ? 34 : 20)});
    const float rad = native_px(3, density);
    // Wells: darker than the panel, a dark top edge and a faint light bottom one (sunk).
    auto well = [&](const hostos::Rect &r, float rd) {
        SDL_FRect w = device_rect(r, density);
        nt::fill(w, rd, {9, 10, 12, 255}, {14, 16, 19, 255});
    };
    well(np.radar, rad);
    for (int s = 0; s < np.cells_shown; ++s) well(np.cells[s], native_px(2, density));
    // The power meter's track.
    well(np.power, native_px(2, density));
    nt::flush();
}
bool nt_glass() { return nt::style() == 1; }
// The bar, drawn just before its regions (over the map's foot with Glass): one piece from the screen's left edge to the
// panel (only the handle's width while closed), a faint plate in each button's cell.
void draw_native_bar_back(float density)
{
    if (!native_laid) return;
    const bool glass = nt::style() == 1;
    const float e = SDL_max(1.f, SDL_floorf(density)), rad = native_px(3, density);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    if (np.bar.w > 0) {
        SDL_FRect b = device_rect(np.bar, density);
        if (glass) nt::fill(b, 0, {44, 50, 60, 178}, {22, 25, 31, 205});
        else nt::fill(b, 0, {36, 39, 45, 248}, {25, 27, 31, 252});
        nt::rect(SDL_FRect{b.x, b.y, b.w, e}, {0, 0, 0, 170});
        nt::rect(SDL_FRect{b.x, b.y + e, b.w, e}, {255, 255, 255, (Uint8)(glass ? 46 : 26)});
        if (!np.bar_open) nt::rect(SDL_FRect{b.x + b.w - e, b.y, e, b.h}, {0, 0, 0, 170});
        // Every button's cell, the game's and ours alike: a faint plate under its icon (the game's icons are added
        // onto it).
        auto plate = [&](const hostos::Rect &r) {
            if (r.w <= 0) return;
            SDL_FRect c = device_rect(r, density);
            float in = native_px(2, density);
            nt::fill(SDL_FRect{c.x + in, c.y + in, c.w - 2 * in, c.h - 2 * in}, rad, {255, 255, 255, 12}, {255, 255, 255, 5});
        };
        for (int i = 0; i < np.game_count; ++i) plate(np.game_cells[i]);
        for (int i = 0; i < 8 && np.bar_open; ++i) plate(np.ext_buttons[i]);
    }
    nt::flush();
}
// Over the regions: the radar's placeholder, the frames, the credits, the power meter, the buttons and tabs, the bar's
// handle and dividers.
// The tabs' own pictures with RA2_NATIVE_TAB_ART=original (the user tried the original's tab icons, loaded from the game's
// data at run time, and chose the drawn ones in the same shapes: the 20-pixel art is soft when shown this large; the glue's
// ra2_native_tab_art reads the side's TAB0n.SHP as the sidebar loaded it). Each tab's frame 0 (the button up, icon
// lit), its button frame cut away: the pixels that differ from the disabled frame (2: the same button, no icon) are the
// icon (kept as a mask, drawn in the panel's icon colour: lit white on the active tab). Kept as textures, made again when the side's pictures change (the first pixel words differ) or the renderer
// goes. RA2_NATIVE_TAB_ART_DUMP=<folder> writes every frame as a BMP (tests, the art's look).
struct TabArt { SDL_Texture *tex = nullptr; int w = 0, h = 0; uint32_t sig = 0; bool tried = false; };   // (declared before use)
TabArt tab_art[4];
SDL_Renderer *tab_art_renderer = nullptr;
SDL_Texture *native_tab_icon(int tab, int *w, int *h)
{
    if (tab_art_renderer != renderer) {
        for (TabArt &t : tab_art) { if (t.tex) SDL_DestroyTexture(t.tex); t = TabArt{}; }
        tab_art_renderer = renderer;
    }
    TabArt &cached = tab_art[tab];
    static uint64_t checked[4] = {0, 0, 0, 0};
    const uint64_t now = SDL_GetTicks();
    if (cached.tried && now - checked[tab] < 1000) {   // the side's pictures looked at again once a second
        *w = cached.w, *h = cached.h;
        return cached.tex;
    }
    checked[tab] = now;
    static std::vector<unsigned> up, off;
    up.resize(256 * 256);
    off.resize(256 * 256);
    int uw = 0, uh = 0, ow = 0, oh = 0;
    if (!ra2_native_tab_art(tab, 0, up.data(), (int)up.size(), &uw, &uh)) return nullptr;
    uint32_t sig = 2166136261u;
    for (int i = 0; i < uw * uh; i += 7) sig = (sig ^ up[i]) * 16777619u;
    TabArt &t = tab_art[tab];
    if (t.tried && t.sig == sig) { *w = t.w; *h = t.h; return t.tex; }
    if (t.tex) SDL_DestroyTexture(t.tex);
    t = TabArt{};
    t.tried = true;
    t.sig = sig;
    if (const char *dir = SDL_getenv("RA2_NATIVE_TAB_ART_DUMP")) {
        std::vector<unsigned> f(256 * 256);
        for (int frame = 0; frame < 8; ++frame) {
            int fw = 0, fh = 0;
            if (!ra2_native_tab_art(tab, frame, f.data(), (int)f.size(), &fw, &fh)) break;
            SDL_Surface *sf = SDL_CreateSurfaceFrom(fw, fh, SDL_PIXELFORMAT_ABGR8888, f.data(), fw * 4);
            if (sf) {
                std::string path = std::string(dir) + "/tab" + std::to_string(tab) + "-" + std::to_string(frame) + ".bmp";
                SDL_SaveBMP(sf, path.c_str());
                SDL_DestroySurface(sf);
            }
        }
    }
    bool have_off = ra2_native_tab_art(tab, 2, off.data(), (int)off.size(), &ow, &oh) && ow == uw && oh == uh;
    // The icon: where frame 0 differs from the disabled frame (a pixel's channels apart by more than 24), its bounds.
    int x0 = uw, y0 = uh, x1 = -1, y1 = -1;
    std::vector<unsigned> icon(uw * uh, 0);
    for (int y = 0; y < uh; ++y)
        for (int x = 0; x < uw; ++x) {
            unsigned a = up[y * uw + x], b = have_off ? off[y * uw + x] : 0;
            int d = 0;
            for (int c = 0; c < 24; c += 8) d = SDL_max(d, abs((int)((a >> c) & 255) - (int)((b >> c) & 255)));
            if (!(a >> 24) || (have_off && d <= 24)) continue;
            // The original's icons are dark shapes pressed into a lit button: the shape kept as a mask (white, its
            // edge soft by how far the pixel is from the button), drawn in the panel's icon colour.
            unsigned alpha = have_off ? (unsigned)SDL_min(255, (d - 24) * 4) : 255u;
            icon[y * uw + x] = alpha << 24 | 0xFFFFFFu;
            x0 = SDL_min(x0, x), y0 = SDL_min(y0, y), x1 = SDL_max(x1, x), y1 = SDL_max(y1, y);
        }
    if (x1 < x0) { fprintf(stderr, "host: tab %d: no icon in its picture (%dx%d)\n", tab, uw, uh); return nullptr; }
    int iw = x1 - x0 + 1, ih = y1 - y0 + 1;
    SDL_Surface *sf = SDL_CreateSurface(iw, ih, SDL_PIXELFORMAT_ABGR8888);
    if (!sf) return nullptr;
    for (int y = 0; y < ih; ++y) memcpy((char *)sf->pixels + y * sf->pitch, &icon[(y + y0) * uw + x0], iw * 4);
    t.tex = SDL_CreateTextureFromSurface(renderer, sf);
    SDL_DestroySurface(sf);
    if (t.tex) SDL_SetTextureScaleMode(t.tex, SDL_SCALEMODE_LINEAR);
    t.w = iw, t.h = ih;
    fprintf(stderr, "host: tab %d: the game's icon %dx%d (of its %dx%d picture%s)\n", tab, iw, ih, uw, uh, have_off ? ", the disabled frame taken away" : "");
    *w = t.w, *h = t.h;
    return t.tex;
}
void draw_native_front(float density)
{
    if (!native_laid || controls != Controls::play) return;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    const float e = SDL_max(1.f, SDL_floorf(density)), rad = native_px(3, density);
    // The radar: no radar, a dim grid and NO RADAR in place of the game's logo.
    SDL_FRect rw = device_rect(np.radar, density);
    if (!native_info[8]) {
        nt::fill(rw, rad, {12, 14, 17, 255}, {16, 18, 22, 255});
        float step = native_px(12, density);
        for (float x = rw.x + step; x < rw.x + rw.w - 1; x += step) nt::rect(SDL_FRect{SDL_floorf(x), rw.y + e, e, rw.h - 2 * e}, {255, 255, 255, 9});
        for (float y = rw.y + step; y < rw.y + rw.h - 1; y += step) nt::rect(SDL_FRect{rw.x + e, SDL_floorf(y), rw.w - 2 * e, e}, {255, 255, 255, 9});
    }
    nt::ring(rw, rad, e, {0, 0, 0, 150}, {255, 255, 255, 28});
    // The cells: a thin frame round each cameo; a cell with no cameo an empty well (over the game's empty slot).
    bool have_state = ra2_native_sidebar_state(strip_state) != 0;
    for (int s = 0; s < np.cells_shown; ++s) {
        SDL_FRect c = device_rect(np.cells[s], density);
        float cr2 = native_px(2, density);
        if (have_state && s >= strip_state[8]) {
            nt::fill(c, cr2, {12, 13, 16, 255}, {17, 19, 22, 255});
            nt::ring(c, cr2, e, {0, 0, 0, 140}, {255, 255, 255, 16});
        } else {
            nt::ring(c, cr2, e, {255, 255, 255, 40}, {255, 255, 255, 20});
        }
    }
    // Power: a segmented meter, as many segments lit as the output fills of the scale (the larger of output and drain,
    // with room above), green with power to spare, amber near the limit, red short; the drain a white tick.
    SDL_FRect pw = device_rect(np.power, density);
    {
        const int segs = 20;
        float in = native_px(2, density), gap = SDL_max(1.f, SDL_floorf(density));
        float sw = (pw.w - 2 * in - (segs - 1) * gap) / segs, sh = pw.h - 2 * in;
        int out = native_info[5], drain = native_info[6];
        float top = (float)SDL_max(SDL_max(out, drain), 1) * 1.1f;
        int lit = (int)SDL_roundf(segs * out / top);
        SDL_Color on = drain > out ? SDL_Color{232, 62, 48, 255} : drain * 10 > out * 8 ? SDL_Color{240, 186, 50, 255} : SDL_Color{78, 206, 104, 255};
        for (int i = 0; i < segs; ++i) {
            SDL_FRect sg = {pw.x + in + i * (sw + gap), pw.y + in, sw, sh};
            if (i < lit) nt::fill(sg, 0, nt::mix(on, {255, 255, 255, 255}, 0.18f), on);
            else nt::rect(sg, {255, 255, 255, 14});
        }
        if (drain > 0) {
            float mx = pw.x + in + (pw.w - 2 * in) * drain / top;
            nt::rect(SDL_FRect{SDL_floorf(mx - e), pw.y, 2 * e, pw.h}, {250, 250, 250, 235});
        }
    }
    nt::ring(pw, native_px(2, density), e, {0, 0, 0, 150}, {255, 255, 255, 24});
    // Credits: CREDITS small and spaced at the left, the amount large and bold with even digits at the right.
    SDL_FRect cr = device_rect(np.credits, density);
    if (have_state) {
        for (int i = 0; i < 3; ++i) {
            static const nt::Icon icons[3] = {nt::repair, nt::sell, nt::power};
            draw_native_icon_button(np.buttons[i], density, icons[i], strip_state[3 + i] != 0, false, true);
        }
        // The scroll column: a row up, a row down; lit while held (a hold repeats a row every 160 ms after 400 ms), dimmed
        // with nothing further that way (strip_state 6, 7).
        const uint64_t t_now = SDL_GetTicks();
        if (strip_held >= 9 && toggle_finger && strip_state[6 + strip_held - 9] && t_now - strip_held_ms > 400 && t_now - strip_repeat_ms > 160) {
            strip_repeat_ms = t_now;
            ra2_native_sidebar_command(strip_held);
        }
        for (int i = 0; i < 2; ++i)
            draw_native_icon_button(np.scroll[i], density, i ? nt::row_down : nt::row_up, strip_held == 9 + i && toggle_finger,
                                    !strip_state[6 + i], true);
        // The tabs: one segmented control; the active tab lit in the accent, a tab with nothing to build dimmed, a
        // tab in its flash edged in the accent.
        SDL_FRect t0 = device_rect(np.tabs[0], density), t3 = device_rect(np.tabs[3], density);
        SDL_FRect track = {t0.x, t0.y, t3.x + t3.w - t0.x, t0.h};
        nt::fill(track, rad, {14, 16, 19, 255}, {20, 22, 26, 255});
        nt::ring(track, rad, e, {0, 0, 0, 140}, {255, 255, 255, 22});
        Uint64 now = SDL_GetTicks();
        for (int i = 0; i < 4; ++i) {
            SDL_FRect t = device_rect(np.tabs[i], density);
            float in = native_px(2, density);
            SDL_FRect f = {t.x + in, t.y + in, t.w - 2 * in, t.h - 2 * in};
            bool active = strip_state[0] == i, dim = !((strip_state[1] >> i) & 1), flash = ((strip_state[2] >> i) & 1) && (now / 400) % 2 == 0;
            if (active) native_button_face(f, density, true, false, false);
            else if (flash) nt::ring(f, rad, 2 * e, native_accent(220), native_accent(220));
            if (i > 0 && !active && strip_state[0] != i - 1) nt::rect(SDL_FRect{SDL_floorf(t.x - native_px(2, density)), f.y + f.h * 0.25f, e, f.h * 0.5f}, {255, 255, 255, 22});
        }
        nt::flush();
        // The tabs' icons (the original's tabs are pictures too): buildings, defences, infantry, vehicles.
        static const nt::Icon tab_icons[4] = {nt::tab_building, nt::tab_defence, nt::tab_infantry, nt::tab_vehicle};
        for (int i = 0; i < 4; ++i) {
            SDL_FRect t = device_rect(np.tabs[i], density);
            bool active = strip_state[0] == i, dim = !((strip_state[1] >> i) & 1);
            int aw = 0, ah = 0;
            static const bool original_art = [] { const char *e = SDL_getenv("RA2_NATIVE_TAB_ART"); return e && !strcmp(e, "original"); }();
            if (SDL_Texture *art = original_art ? native_tab_icon(i, &aw, &ah) : nullptr) {   // RA2_NATIVE_TAB_ART=original: the game's own
                nt::flush();
                float f = SDL_min(t.w * 0.78f / aw, t.h * 0.72f / ah);
                SDL_FRect d = {SDL_roundf(t.x + (t.w - aw * f) / 2), SDL_roundf(t.y + (t.h - ah * f) / 2), aw * f, ah * f};
                SDL_Color c = active ? SDL_Color{255, 255, 255, 255} : native_icon();
                SDL_SetTextureColorMod(art, c.r, c.g, c.b);
                SDL_SetTextureAlphaMod(art, dim && !active ? 80 : 255);
                SDL_RenderTexture(renderer, art, nullptr, &d);
                continue;
            }
            SDL_Color core = active ? SDL_Color{255, 255, 255, 255} : dim ? nt::alpha(native_icon(), 70) : native_icon();
            SDL_Color glow = active ? SDL_Color{255, 255, 255, 60} : native_icon(dim ? 15 : 70);
            nt::icon(tab_icons[i], t, SDL_min(t.w, t.h) * 0.5f, core, glow);
        }
        nt::flush();
    }
    nt::flush();
    char money[24];
    snprintf(money, sizeof money, "%d", native_info[4]);
    float pad = native_px(4, density);
    draw_native_icon_button(np.status, density, nt::status, strip_held == 11 && toggle_finger, false, true);
    nt::flush();   // the button's face and flag are batched: drawn now, ahead of the amount
    const native_text::Text &amount = native_text::get(renderer, native_text::bold, native_px(20, density), money, 0, true);
    native_label(cr, native_text::bold, native_px(20, density), money, kInk, 1, 0, true, pad);
    native_label(SDL_FRect{cr.x, cr.y, cr.w - pad - amount.w - native_px(2, density), cr.h}, native_text::bold, native_px(14, density), "$",
                 native_accent(), 1, 0, false, 0);
}
// The bar's own pieces over its regions: the handle, the dividers, the touch controls' icons (draw_overlay draws those
// through toggle_rect).
void draw_native_bar_front(float density)
{
    if (!native_laid || controls != Controls::play) return;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    const float e = SDL_max(1.f, SDL_floorf(density));
    SDL_FRect h = device_rect(np.handle, density);
    float in = native_px(2, density);
    SDL_FRect hf = {h.x + in, h.y + in, h.w - 2 * in, h.h - 2 * in};
    native_button_face(hf, density, false, false, false);
    nt::icon(np.bar_open ? nt::close_bar : nt::open_bar, hf, SDL_min(hf.w, hf.h) * 0.5f, native_icon(), native_icon(70));
    for (int i = 0; i < (np.bar_open ? 2 : 0); ++i) {
        SDL_FRect d = device_rect(np.divider[i], density);
        float x = SDL_floorf(d.x + d.w / 2);
        nt::rect(SDL_FRect{x - e, d.y + d.h * 0.18f, e, d.h * 0.64f}, {0, 0, 0, 120});
        nt::rect(SDL_FRect{x, d.y + d.h * 0.18f, e, d.h * 0.64f}, {255, 255, 255, 30});
    }
    nt::flush();
}
void draw_overlay(float density)
{
    if (folded) {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_SetRenderScale(renderer, 2 * density, 2 * density);
        SDL_SetRenderDrawColor(renderer, 255, 255, 0, 255);
        SDL_RenderDebugText(renderer, (float)(usable.x / 2 + 8), (float)(usable.y / 2 + usable.h / 4), "Open the phone to play.");
        SDL_SetRenderScale(renderer, 1, 1);
        return;
    }
    if (!touch_ui || (system_toolbar && !(phone_bar_over_system() && controls == Controls::play))) return;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    if (native_laid) draw_native_bar_front(density);
    int first = 0, count = shown_buttons(&first);
    for (int k = 0; k < count; ++k) {
        int i = first + k;
        if (keys_hidden(i)) continue;
        hostos::Rect r = toggle_rect(i);
        SDL_FRect box = {(float)(r.x * density), (float)(r.y * density), (float)(r.w * density), (float)(r.h * density)};
        bool on = i == kHideItem ? false : i == kKeysToggle ? toggles[i].on || game_kb : i >= 0 ? toggles[i].on : i == kKeysButton && (toggles[kKeysToggle].on || text_input_on);
        if (native_laid && i >= 0 && controls == Controls::play) {
            static const nt::Icon icons[kToggleCount] = {nt::fire, nt::move, nt::add, nt::fire, nt::fire, nt::keys, nt::esc, nt::esc,
                                                         nt::esc, nt::esc, nt::select_box, nt::clear_sel, nt::select_all};
            if (i < kToggleCount && r.w > 0) draw_native_icon_button(r, density, icons[i], on, false, false);
            continue;
        }
        if (on) SDL_SetRenderDrawColor(renderer, 200, 30, 20, 210);
        else SDL_SetRenderDrawColor(renderer, 0, 0, 0, 150);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, 230, 200, 60, 230);
        SDL_RenderRect(renderer, &box);
        char label[8];
        snprintf(label, sizeof label, "%s", i == kSkipButton ? "SKIP" : i == kKeysButton ? "KEYS"
                 : i == kHideItem ? (column_hidden ? "SHOW" : "HIDE") : toggles[i].label);
        float tw = 8.0f * (float)strlen(label);
        // 1.25 times the debug font, narrower for a label wider than its button (A-MOVE: 60 points in 44).
        const float upp = (float)units_per_point();
        float text_scale = density * std::min(1.25f * upp, ((float)r.w - 6 * upp) / tw);
        SDL_SetRenderScale(renderer, text_scale, text_scale);
        SDL_RenderDebugText(renderer, (box.x + box.w / 2) / text_scale - tw / 2, (box.y + box.h / 2) / text_scale - 4, label);
        SDL_SetRenderScale(renderer, 1, 1);
    }
    nt::flush();
    // Native touch's drawn front (lane A3): its buttons, labels and frames over the game's pieces.
    if (native_laid && touch_ui) {
        draw_native_front(density);
    }
    // The touch command strip (lane A3): the active tab and a mode that is on lit red, a tab flashing (a building or
    // superweapon ready) lit yellow in its flash, a tab without cameos and a page button with nowhere to go dimmed.
    if (strip_shown()) {
        const float upp = (float)units_per_point();
        for (int i = 0; i < kStripShown; ++i) {
            hostos::Rect r = strip_rect(i);
            SDL_FRect box = {(float)(r.x * density), (float)(r.y * density), (float)(r.w * density), (float)(r.h * density)};
            bool lit = false, flash = false, dim = false;
            if (i < 4) {
                lit = strip_state[0] == i;
                flash = (strip_state[2] >> i) & 1;
                dim = !((strip_state[1] >> i) & 1);
            } else if (i < 7) {
                lit = strip_state[3 + (i - 4)] != 0;
            } else {
                dim = !strip_state[6 + (i - 7)];
            }
            if (lit) SDL_SetRenderDrawColor(renderer, 200, 30, 20, 210);
            else if (flash) SDL_SetRenderDrawColor(renderer, 200, 170, 20, 210);
            else SDL_SetRenderDrawColor(renderer, 0, 0, 0, dim ? 90 : 150);
            SDL_RenderFillRect(renderer, &box);
            SDL_SetRenderDrawColor(renderer, 230, 200, 60, dim ? 90 : 230);
            SDL_RenderRect(renderer, &box);
            const char *label = kStripLabels[i];
            float tw = 8.0f * (float)strlen(label);
            float text_scale = density * std::min(1.25f * upp, ((float)r.w - 6 * upp) / tw);
            SDL_SetRenderScale(renderer, text_scale, text_scale);
            if (dim) SDL_SetRenderDrawColor(renderer, 120, 110, 60, 255);
            SDL_RenderDebugText(renderer, (box.x + box.w / 2) / text_scale - tw / 2, (box.y + box.h / 2) / text_scale - 4, label);
            SDL_SetRenderScale(renderer, 1, 1);
        }
    }
    draw_game_keyboard(density);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

// Menu fill (Enhancements row "Menu fill", lane C12 from the C11 prototype; off by default and
// in the ORIGINAL preset): in the menus the 800x600 panel is centred in a larger picture and
// the rest is black (the game's own bands above 800x600, then the window's letterbox, on a
// wider or a taller screen). Blurred backdrop draws the panel scaled up uniformly to cover the
// whole window, both ways (its overflow cut), blurred (halved four times through small
// textures with linear filtering, then enlarged) and darkened, and the panel over it at the
// picture's scale. Not in play (dialogs in play included), not during a movie: those draw as
// before. RA2_NATIVE_MENU_FILL=backdrop|off overrides the setting (tests). Returns whether it
// drew the picture itself.
SDL_Texture *menu_blur[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
// Wide bands (user report 2026-12-19 from a Xiaomi Mi 9, about 2.2:1: the in-game menu's right band showed the
// sidebar enlarged and blurred beside the real one, read as a duplicate). The backdrop is the whole panel enlarged
// to cover the window, so the wider the bands, the more of the panel's own shapes they show. It is kept where the
// bands are thin; past kBlurBandShare (a band's width, or height, as a share of the window's: a 16:10 window with a
// 4:3 panel the height of the window has 8%, 16:9 12.5%, the Mi 9 19%, 21:9 21%) the bands are filled from the
// panel's edges instead: the panel reduced to 25x19 (its blur chain's fifth step) and drawn outward with its edge
// texels clamped, so each band continues the colour of the panel's edge next to it with no shapes, darkened, and
// darker still toward the window's edge.
constexpr double kBlurBandShare = 0.10;
// In play (the in-game menu and the other in-play dialogs in a box), the bands show the battlefield behind the
// dialog, darkened and softened: the picture as it was before the dialog opened (the texture still holds the
// last game frame when the first picture with a dialog arrives, present_now), copied once at half size.
SDL_Texture *battle_back = nullptr;
int battle_w = 0, battle_h = 0;
bool battle_ok = false;
void snapshot_battlefield()
{
    battle_ok = false;
    if (!texture || !renderer || pic_w <= 0 || pic_h <= 0) return;
    // The map alone (the tactical area: no sidebar, no command bar), so the bands do not show a second sidebar.
    int full[4] = {0, 0, pic_w - kSidebarWidth, pic_h};
    if (!ra2_enh_tactical_rect(full) || full[2] <= 0 || full[3] <= 0) {
        full[0] = full[1] = 0;
        full[2] = SDL_max(1, pic_w - kSidebarWidth);
        full[3] = pic_h;
    }
    // Softened: reduced to an eighth in three halvings (linear), enlarged when drawn.
    static SDL_Texture *steps[2] = {nullptr, nullptr};
    static int step_w[2] = {0, 0}, step_h[2] = {0, 0};
    int w = SDL_max(1, full[2] / 8), h = SDL_max(1, full[3] / 8);
    for (int i = 0; i < 2; ++i) {
        int sw = SDL_max(1, full[2] >> (i + 1)), sh = SDL_max(1, full[3] >> (i + 1));
        if (steps[i] && (step_w[i] != sw || step_h[i] != sh)) {
            SDL_DestroyTexture(steps[i]);
            steps[i] = nullptr;
        }
        if (!steps[i]) {
            steps[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, sw, sh);
            if (!steps[i]) return;
            SDL_SetTextureScaleMode(steps[i], SDL_SCALEMODE_LINEAR);
            step_w[i] = sw;
            step_h[i] = sh;
        }
    }
    if (battle_back && (battle_w != w || battle_h != h)) {
        SDL_DestroyTexture(battle_back);
        battle_back = nullptr;
    }
    if (!battle_back) {
        battle_back = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, w, h);
        if (!battle_back) return;
        SDL_SetTextureScaleMode(battle_back, SDL_SCALEMODE_LINEAR);
        battle_w = w;
        battle_h = h;
    }
    SDL_Texture *old = SDL_GetRenderTarget(renderer);
    SDL_ScaleMode mode_before = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(texture, &mode_before);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    SDL_SetRenderTarget(renderer, steps[0]);
    SDL_FRect src = {(float)full[0], (float)full[1], (float)full[2], (float)full[3]};
    SDL_RenderTexture(renderer, texture, &src, nullptr);
    SDL_SetRenderTarget(renderer, steps[1]);
    SDL_RenderTexture(renderer, steps[0], nullptr, nullptr);
    SDL_SetRenderTarget(renderer, battle_back);
    SDL_RenderTexture(renderer, steps[1], nullptr, nullptr);
    SDL_SetRenderTarget(renderer, old);
    SDL_SetTextureScaleMode(texture, mode_before);
    battle_ok = true;
}
// The panel (game pixels): the menus' and the loading screen's 800x600 at the screen's centre, or the in-play dialogs'
// box at its top left (lane P100).
bool menu_fill_active(double panel[4])
{
    if (!menu_fill_on || !texture) return false;
    int bw = 0, bh = 0;
    if (dialog_box_shown(&bw, &bh)) {
        panel[0] = panel[1] = 0;
        panel[2] = bw;
        panel[3] = bh;
        return true;
    }
    if (!menu_like()) return false;
    panel[0] = (pic_w - 800) / 2;
    panel[1] = (pic_h - 600) / 2;
    panel[2] = 800;
    panel[3] = 600;
    return pic_w >= 800 && pic_h >= 600;
}
bool fill_menu_bands(float density)
{
    double p[4];
    if (!menu_fill_active(p)) return false;
    double scale = picture.w / pic_w;
    double gx0 = p[0], gy0 = p[1], gw = p[2], gh = p[3];                // the panel in game pixels
    double wx0 = picture.x + gx0 * scale, wy0 = picture.y + gy0 * scale; // ... and in window points
    double pw = gw * scale, ph = gh * scale;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    if (ww <= 0 || wh <= 0) return false;
    SDL_FRect whole = {0, 0, (float)(ww * density), (float)(wh * density)};
    SDL_FRect src = {(float)gx0, (float)gy0, (float)gw, (float)gh};
    SDL_FRect panel = {(float)(wx0 * density), (float)(wy0 * density), (float)(pw * density), (float)(ph * density)};
    int bw = 0, bh = 0;
    if (battle_ok && battle_back && dialog_box_shown(&bw, &bh)) {
        // The battlefield behind the in-play dialog: the last game frame covering the window, darkened.
        double cover = SDL_max(ww / (double)battle_w, wh / (double)battle_h);
        double cw = battle_w * cover, ch = battle_h * cover;
        SDL_FRect back = {(float)((ww - cw) / 2 * density), (float)((wh - ch) / 2 * density), (float)(cw * density),
                          (float)(ch * density)};
        SDL_RenderTexture(renderer, battle_back, nullptr, &back);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 200);
        SDL_RenderFillRect(renderer, &whole);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        SDL_RenderTexture(renderer, texture, &src, &panel);
        return true;
    }
    double band = SDL_max(SDL_max(wx0, ww - wx0 - pw) / ww, SDL_max(wy0, wh - wy0 - ph) / wh);
    bool edge = band > kBlurBandShare;
    static const int sizes[5][2] = {{400, 300}, {200, 150}, {100, 75}, {50, 38}, {25, 19}};
    int steps = edge ? 5 : 4;
    for (int i = 0; i < steps; ++i) {
        if (!menu_blur[i]) {
            menu_blur[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, sizes[i][0], sizes[i][1]);
            if (menu_blur[i]) SDL_SetTextureScaleMode(menu_blur[i], SDL_SCALEMODE_LINEAR);
        }
        if (!menu_blur[i]) return false;
    }
    SDL_Texture *old = SDL_GetRenderTarget(renderer);
    SDL_ScaleMode mode_before = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(texture, &mode_before);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    for (int i = 0; i < steps; ++i) {
        SDL_SetRenderTarget(renderer, menu_blur[i]);
        SDL_FRect to = {0, 0, (float)sizes[i][0], (float)sizes[i][1]};
        if (i == 0) {
            SDL_RenderTexture(renderer, texture, &src, &to);
        } else {
            SDL_RenderTexture(renderer, menu_blur[i - 1], nullptr, &to);
        }
    }
    SDL_SetRenderTarget(renderer, old);
    SDL_SetTextureScaleMode(texture, mode_before);
    if (edge) {
        // A 4x4 grid of vertices (the window's edges and the panel's), the reduced panel mapped onto the panel's
        // rectangle and clamped outside it; the colour darkens the fill, more at the window's edges.
        float xs[4] = {0, panel.x, panel.x + panel.w, whole.w}, ys[4] = {0, panel.y, panel.y + panel.h, whole.h};
        const float inner = 0.42f, outer = 0.18f;
        SDL_Vertex v[16];
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) {
                bool out_x = (i == 0 && panel.x > 0.5f) || (i == 3 && panel.x + panel.w < whole.w - 0.5f);
                bool out_y = (j == 0 && panel.y > 0.5f) || (j == 3 && panel.y + panel.h < whole.h - 0.5f);
                float c = inner * (out_x ? outer / inner : 1.0f) * (out_y ? outer / inner : 1.0f);
                if (out_x && out_y) c = outer * 0.7f;
                SDL_Vertex &e = v[j * 4 + i];
                e.position = {xs[i], ys[j]};
                e.color = {c, c, c, 1.0f};
                e.tex_coord = {(xs[i] - panel.x) / panel.w, (ys[j] - panel.y) / panel.h};
            }
        int idx[54], n = 0;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) {
                int a = j * 4 + i, b = a + 1, c = a + 4, d = a + 5;
                int quad[6] = {a, b, c, b, d, c};
                for (int k = 0; k < 6; ++k) idx[n++] = quad[k];
            }
        SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);
        SDL_RenderGeometry(renderer, menu_blur[4], v, 16, idx, n);
        SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
        SDL_RenderTexture(renderer, texture, &src, &panel);
        return true;
    }
    // Cover the whole window at the panel's aspect (4:3), centred: uniform scale, the overflow cut.
    double cover = SDL_max(ww / gw, wh / gh);
    double cw = gw * cover, ch = gh * cover;
    SDL_FRect back = {(float)((ww - cw) / 2 * density), (float)((wh - ch) / 2 * density), (float)(cw * density),
                      (float)(ch * density)};
    SDL_RenderTexture(renderer, menu_blur[3], nullptr, &back);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 150);
    SDL_RenderFillRect(renderer, &whole);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(renderer, texture, &src, &panel);
    return true;
}

// HD vehicles (lane C16; link/native_hd_vehicles.cpp): the screen's 2x unit pixels that still show
// in the picture, laid over it at the picture's scale (the regions' too, so with Map zoom the units
// are sharper, not only larger). hd_argb is the overlay at N times the picture's size (N the HD
// scale, 2 or 3, ra2_hd_scale), transparent but where a unit's Nx pixels show; each new picture clears
// the box it wrote last and writes the new.
extern "C" __attribute__((weak)) int ra2_hd_overlay(const void *, int, int, int, uint32_t *, int (*)[4], int, int *count)
{
    *count = 0;
    return 0;
}
extern "C" __attribute__((weak)) int ra2_hd_scale(void) { return 2; }
SDL_Texture *hd_texture = nullptr;
std::vector<uint32_t> hd_argb;
int hd_w = 0, hd_h = 0, hd_scale = 2;   // hd_scale: the overlay texture's, taken before each overlay
constexpr int kHdAreas = 64;
int hd_areas[kHdAreas][4], hd_area_count = 0;   // the areas written last (1x pixels: x, y, w, h)
bool hd_shown = false;
std::vector<uint32_t> hd_last;   // the overlay as its texture holds it
// Returns whether the overlay shown changed (its areas or their pixels).
bool hd_update(const void *pixels, int width, int height, int pitch)
{
    if (!pixels) return false;      // the last picture again: the overlay stays as it is
    int N = ra2_hd_scale();
    if (hd_w != width || hd_h != height || hd_scale != N) {
        if (hd_texture) SDL_DestroyTexture(hd_texture);
        hd_texture = nullptr;
        hd_argb.assign((size_t)width * height * N * N, 0);
        hd_w = width;
        hd_h = height;
        hd_scale = N;
        hd_area_count = 0;
        hd_shown = false;
    }
    int W = width * N;
    int old_areas[kHdAreas][4], old_count = hd_area_count;
    memcpy(old_areas, hd_areas, sizeof hd_areas);
    for (int k = 0; k < old_count; ++k)
        for (int y = old_areas[k][1] * N; y < (old_areas[k][1] + old_areas[k][3]) * N; ++y)
            memset(&hd_argb[(size_t)y * W + old_areas[k][0] * N], 0, (size_t)old_areas[k][2] * N * sizeof(uint32_t));
    bool any = ra2_hd_overlay(pixels, pitch, width, height, hd_argb.data(), hd_areas, kHdAreas, &hd_area_count) != 0;
    if (!any && !hd_shown) return false;
    if (!hd_texture) {
        hd_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W, height * N);
        hd_upload_all = true;
        if (!hd_texture) return true;
        SDL_SetTextureBlendMode(hd_texture, SDL_BLENDMODE_BLEND);
    }
    SDL_SetTextureScaleMode(hd_texture, picture_scale_mode);
    // Nothing goes up when the overlay is as it was (the same areas, the same pixels in them: hd_last
    // holds what the texture has), as it is in most pictures where the units stand still.
    if (hd_last.size() != hd_argb.size()) {
        hd_last.assign(hd_argb.size(), 0);
        hd_upload_all = true;
    }
    bool changed = hd_upload_all || hd_shown != any || old_count != hd_area_count ||
                   memcmp(old_areas, hd_areas, sizeof(int) * 4 * hd_area_count) != 0;
    for (int k = 0; k < hd_area_count && !changed; ++k)
        for (int y = hd_areas[k][1] * N; y < (hd_areas[k][1] + hd_areas[k][3]) * N && !changed; ++y) {
            size_t i = (size_t)y * W + hd_areas[k][0] * N;
            changed = memcmp(&hd_argb[i], &hd_last[i], (size_t)hd_areas[k][2] * N * sizeof(uint32_t)) != 0;
        }
    hd_shown = any;
    if (!changed) return false;
    // The areas cleared and the areas written go up (the whole texture after a reset).
    auto upload = [&](const int *a) {
        SDL_Rect r = {a[0] * N, a[1] * N, a[2] * N, a[3] * N};
        if (r.w <= 0 || r.h <= 0) return;
        SDL_UpdateTexture(hd_texture, &r, &hd_argb[(size_t)r.y * W + r.x], W * sizeof(uint32_t));
        for (int y = r.y; y < r.y + r.h; ++y)
            memcpy(&hd_last[(size_t)y * W + r.x], &hd_argb[(size_t)y * W + r.x], (size_t)r.w * sizeof(uint32_t));
    };
    if (hd_upload_all) {
        int all[4] = {0, 0, width, height};
        upload(all);
        hd_upload_all = false;
        return true;
    }
    for (int k = 0; k < old_count; ++k) upload(old_areas[k]);
    for (int k = 0; k < hd_area_count; ++k) upload(hd_areas[k]);
    return true;
}

// What draw_overlay draws from, so a picture skipped (present_now) is drawn when only that changed.
uint64_t overlay_key()
{
    uint64_t key = (uint64_t)folded | (uint64_t)touch_ui << 1 | (uint64_t)system_toolbar << 2;
    int first = 0, count = touch_ui && (!system_toolbar || (phone_bar_over_system() && controls == Controls::play)) ? shown_buttons(&first) : 0;
    key = key * 1000003u + (uint64_t)(first + 64);
    key = key * 1000003u + (uint64_t)count;
    for (int k = 0; k < count; ++k) {
        int i = first + k;
        bool on = i >= 0 ? toggles[i].on : i == kKeysButton && (toggles[kKeysToggle].on || text_input_on);
        key = key * 31u + (on ? 2u : 1u);
    }
    // The touch sidebar (lane A3: the button strip, the panels and Native touch's bar): drawn from the game's
    // sidebar state, its credits and power, a button held, a tab's flash (native_panel_key).
    key = key * 1000003u + native_panel_key();
    return key;
}
uint64_t overlay_drawn = 0;     // overlay_key() at the last drawing
bool presents_frozen = false;   // the combined app's swap (lane Y5): the last frame stays
// A mod's splash picture (Mental Omega's logo), drawn over the game's start-up frames while they are still black
// (the game reads its archives and rules meanwhile) and never again after its first picture: Splash=<file> in the
// mod's mod.ini, else splash.png, else Resources/splashScreen.png (a Windows launcher's, Mental Omega's client's).
// A PNG, centred in the game picture's place, at most 60% of its width and 40% of its height. Drawn with the game's
// frames, so it takes their layout (drawn at the window's making it showed in a quarter of an iPad's screen).
std::string mod_splash_path()
{
    const char *dir = ra2port::mod_dir();
    if (!dir || !*dir) return std::string();
    std::string root = dir;
    std::vector<std::string> names;
    if (FILE *f = fopen((root + "/mod.ini").c_str(), "r")) {
        char line[512];
        while (fgets(line, sizeof line, f)) {
            char *p = line;
            while (*p == ' ' || *p == '\t') ++p;
            if (strncasecmp(p, "Splash", 6) != 0) continue;
            p += 6;
            while (*p == ' ' || *p == '\t') ++p;
            if (*p != '=') continue;
            ++p;
            while (*p == ' ' || *p == '\t') ++p;
            size_t n = strcspn(p, ";\r\n");
            while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) --n;
            std::string name(p, n);
            for (char &c : name) if (c == '\\') c = '/';
            if (!name.empty() && name.find("..") == std::string::npos) names.push_back(name);
        }
        fclose(f);
    }
    names.push_back("splash.png");
    names.push_back("Resources/splashScreen.png");
    for (const std::string &name : names) {
        std::string path = root + "/" + name;
        if (access(path.c_str(), R_OK) == 0) return path;
    }
    return std::string();
}

int splash_state = 0;     // 0: not looked for, 1: shown while the frames are black, 2: done
SDL_Texture *splash_texture = nullptr;
int splash_w = 0, splash_h = 0;

// Whether the splash goes over this frame (it ends for good at the game's first frame with anything in it).
bool splash_wanted(const void *pixels, int width, int height, int pitch)
{
    if (splash_state == 2) return false;
    if (splash_state == 0) {
        splash_state = 2;
        std::string path = mod_splash_path();
        if (path.empty()) return false;
        SDL_Surface *picture = SDL_LoadPNG(path.c_str());
        if (!picture) {
            fprintf(stderr, "host: mod splash %s not read: %s\n", path.c_str(), SDL_GetError());
            return false;
        }
        splash_texture = SDL_CreateTextureFromSurface(renderer, picture);
        splash_w = picture->w;
        splash_h = picture->h;
        SDL_DestroySurface(picture);
        if (!splash_texture) return false;
        SDL_SetTextureScaleMode(splash_texture, SDL_SCALEMODE_LINEAR);
        splash_state = 1;
        fprintf(stderr, "host: mod splash %s (%dx%d)\n", path.c_str(), splash_w, splash_h);
    }
    const unsigned char *row = (const unsigned char *)pixels;
    bool blank = row != nullptr;
    for (int y = 0; blank && y < height; ++y, row += pitch)
        for (int x = 0; x < width * 2; ++x)
            if (row[x]) { blank = false; break; }
    if (!blank) {
        SDL_DestroyTexture(splash_texture);
        splash_texture = nullptr;
        splash_state = 2;
        fprintf(stderr, "host: mod splash ends (the game's first picture)\n");
    }
    return blank;
}

void draw_splash(const SDL_FRect &area)
{
    if (!splash_texture || area.w <= 0 || area.h <= 0) return;
    float scale = area.w * 0.6f / splash_w;
    if (splash_h * scale > area.h * 0.4f) scale = area.h * 0.4f / splash_h;
    SDL_FRect at = {area.x + (area.w - splash_w * scale) / 2, area.y + (area.h - splash_h * scale) / 2,
                    splash_w * scale, splash_h * scale};
    SDL_RenderTexture(renderer, splash_texture, nullptr, &at);
}

void present_now(const void *pixels, int width, int height, int pitch)
{
    if (in_background || !renderer) return;     // iOS: no drawing in the background
    if (presents_frozen) return;
    last_present_ms = SDL_GetTicks();
    if (!texture || tex_w != width || tex_h != height) {
        battle_ok = false;
        if (texture) SDL_DestroyTexture(texture);
        // The game's resolution (its DirectDraw display mode): the window
        // takes that size (in points; fullscreen keeps the display) and the
        // mouse maps onto those pixels.
        pic_w = width;
        pic_h = height;
        // A mode the player chose (start-up, Options): its height is the lines widescreen keeps.
        // At Zoom gestures' render scale the picture is the mode made twice as tall above the command bar: the lines
        // are the mode's own (lane P102: kept scaled, they asked for a twice-as-large mode, which was scaled again).
        if (!widescreen_own_change) {
            int scale = ra2_enh_render_scale();
            widescreen_lines = scale > 1 && height > 32 ? (height - 32) / scale + 32 : height;
        }
        widescreen_own_change = false;
        fit_window(width, height);
        update_layout();
        SDL_PixelFormat format = picture_texture_format();
        texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STREAMING, width, height);
        texture_wide = format != SDL_PIXELFORMAT_RGB565;
        picture_upload_all = true;
        if (texture) SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);     // opaque, as the RGB565 texture was
        // Sharp pixels at any scale (Retina 2x, fullscreen's fractional fit), unless the
        // Picture scaling enhancement chose another mode.
        if (texture) SDL_SetTextureScaleMode(texture, picture_scale_mode);
        tex_w = width;
        tex_h = height;
    }
    // The split layout follows the game: the window is refitted when the sidebar surface's
    // height changes for this picture (a game starting), the layout when a dialog in play
    // opens or closes.
    {
        double ratio = 1.0;
        bool possible = ra2_enh_sidebar_split(pic_h, &ratio);
        if (possible != split_fitted) {
            fit_window(pic_w, pic_h);
            layout_dirty = true;
        }
        if (split_wanted(&ratio) != split_on) layout_dirty = true;
        // The menus' scale (lane Y11b) follows the game: a menu shown or gone, a game starting.
        static int menu_state = -1;
        int box_w = 0, box_h = 0;
        int menu_now = (menu_like() ? 1 : 0) | (ra2port_menu_shown() ? 2 : 0);
        if (dialog_box_shown(&box_w, &box_h)) menu_now |= 4 | box_w << 3 | box_h << 15;
        // The battlefield behind the in-play dialogs (Menu fill): a menu opening in play, before this picture replaces
        // the last game frame in the texture.
        if (!ra2_enh_game_in_play()) battle_ok = false;
        else if (menu_fill_on && (menu_now & 2) && menu_state >= 0 && !(menu_state & 2)) snapshot_battlefield();
        if (menu_now != menu_state) {
            menu_state = menu_now;
            layout_dirty = true;
        }
        // The zoom layout follows the game too: a game starting or loading, a dialog, a movie.
        double show[4];
        int full[4];
        bool zoom = !ra2port_menu_shown() && !ra2port::movie_playing() && ra2_enh_map_shown(pic_w, pic_h, show, full);
        if (zoom != zoom_on || (zoom && ra2_enh_map_generation() != zoom_generation)) layout_dirty = true;
        // The window's size and usable area as they are now, twice a second: a size read while the window was still
        // changing (an iPad starting fullscreen read 1560x354 points, the picture drawn in a corner until the app
        // went to the background and back) sends no resize event to correct it.
        static Uint64 size_checked_ms = 0;
        Uint64 now_ms = SDL_GetTicks();
        if (!layout_dirty && window && now_ms - size_checked_ms >= 500) {
            size_checked_ms = now_ms;
            int ww = 0, wh = 0;
            SDL_GetWindowSize(window, &ww, &wh);
            hostos::Rect now = hostos::Rect{0, 0, (double)ww, (double)wh};
            void *native = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
            hostos::Rect r;
            if (native && hostos::usable_rect(native, &r) && r.w > 0 && r.h > 0) now = r;
            if (fabs(now.x - usable.x) > 0.5 || fabs(now.y - usable.y) > 0.5 || fabs(now.w - usable.w) > 0.5 || fabs(now.h - usable.h) > 0.5) {
                fprintf(stderr, "host: window now %.0fx%.0f points (the layout had %.0fx%.0f): laid out again\n", now.w, now.h, usable.w, usable.h);
                layout_dirty = true;
            }
        }
    }
    // The touch sidebar (lane A3) is laid out once play shows a sidebar, and taken away with it (a dialog, the menus).
    if (touch_ui && ra2_enh_panel_points() > 0) {
        int none[12], box_w = 0, box_h = 0;
        bool want = ra2_enh_game_in_play() && !ra2port_menu_shown() && !ra2port::movie_playing() &&
                    !dialog_box_shown(&box_w, &box_h) && ra2_native_sidebar_layout(none, 0) >= 0;
        if (want != panel_laid) layout_dirty = true;
    }
    if (native_laid) {   // Native touch: the command bar opened or closed (its thumb), its extension follows
        int bar[4 * 16];
        if (ra2_native_command_bar_buttons(bar, 16) != np.bar_buttons) layout_dirty = true;
    }
    bool layout_changed = layout_dirty;
    if (layout_dirty) update_layout();
    bool picture_changed = pixels && texture && upload_picture(pixels, width, height, pitch);
    bool hd_changed = hd_update(pixels, width, height, pitch);
    // The game's picture again, unchanged (the game presents every pass of its loop; in play often
    // twice or more for one picture, and at a menu or a pause the same picture on and on), with the
    // overlay and the layout as they were: the window already shows it, so it is not drawn again.
    // The host's own changes (a setting, the layout) draw through redraw(), which always draws; the touch controls
    // drawn over the picture are drawn again when they change (overlay_key).
    static const bool always_draw = getenv("RA2_NATIVE_WINDOW_DUMP") != nullptr;
    uint64_t overlay = overlay_key();
    if (pixels && !picture_changed && !hd_changed && !layout_changed && overlay == overlay_drawn && !always_draw && !drawable_waiting &&
        picture_drawn)
        return;
    overlay_drawn = overlay;
    // No drawing while the window's drawable has no size (lane P32: a renderer made on the window
    // the combined app keeps, after a swap, before the window has its size back, or with no screen
    // to draw on): Metal's next drawable for a zero-height layer aborts the process ("texture
    // height zero"). The picture is kept in the texture and drawn when the size comes back (the
    // window's pixel-size event, pump_events).
    {
        int ow = 0, oh = 0;
        if (!SDL_GetCurrentRenderOutputSize(renderer, &ow, &oh) || ow <= 0 || oh <= 0) {
            if (!drawable_waiting) fprintf(stderr, "host: the window's drawable is %dx%d: drawing waits for its size\n", ow, oh);
            drawable_waiting = true;
            return;
        }
        if (drawable_waiting) fprintf(stderr, "host: the window's drawable is %dx%d again: drawing resumes\n", ow, oh);
        drawable_waiting = false;
    }
    float density = pixel_density();
    bool splash = splash_wanted(pixels, width, height, pitch);
    // The picture (with_hd: and the HD vehicles' overlay; RA2_NATIVE_HD_COMPARE dumps it both ways).
    auto draw_picture = [&](bool with_hd) {
        bool hd_was = hd_shown;
        if (!with_hd) hd_shown = false;
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_FRect dst = {(float)(picture.x * density), (float)(picture.y * density), (float)(picture.w * density), (float)(picture.h * density)};
        int box_w = 0, box_h = 0;
        if (texture && !regions.empty() && dialog_box_shown(&box_w, &box_h) && fill_menu_bands(density)) {
            // The in-play dialogs' box with Menu fill's Blurred backdrop (lane P100): drawn with its bands.
        } else if (texture && !regions.empty()) {
            // Split or zoomed: each region of the picture at its own scale (the map view larger
            // with the zoom, the sidebar column's rows that its surface holds filling the height).
            draw_native_back(density);
            SDL_ScaleMode mode_before = SDL_SCALEMODE_NEAREST;
            SDL_GetTextureScaleMode(texture, &mode_before);
            for (size_t ri = 0; ri < regions.size(); ++ri) {
                const Region &r = regions[ri];
                // Native touch's pieces (the bar, the radar, the cameos) sharp, whole game pixels enlarged.
                if (native_laid && ri == np.first_region) {
                    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
                    draw_native_bar_back(density);
                }
                if (r.style == 1) continue;   // Native touch's handle covers the thumb
                SDL_FRect src = {(float)r.sx, (float)r.sy, (float)r.sw, (float)r.sh};
                SDL_FRect to = {(float)(r.dx * density), (float)(r.dy * density), (float)(r.dw * density), (float)(r.dh * density)};
                SDL_BlendMode blend_before = SDL_BLENDMODE_NONE;
                if (r.style == 2) {
                    SDL_GetTextureBlendMode(texture, &blend_before);
                    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_ADD);
                }
                SDL_RenderTexture(renderer, texture, &src, &to);
                if (r.style == 2) {
                    // The button's own backdrop (black for the Allies, a grey-blue fade for the Soviets) taken back
                    // off, row by row: its first column (no icon there) stretched over it and subtracted.
                    static const SDL_BlendMode subtract = SDL_ComposeCustomBlendMode(
                        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_REV_SUBTRACT,
                        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
                    if (SDL_SetTextureBlendMode(texture, subtract)) {
                        SDL_FRect column = {src.x, src.y, 1, src.h};
                        SDL_RenderTexture(renderer, texture, &column, &to);
                    }
                    SDL_SetTextureBlendMode(texture, blend_before);
                }
                if (hd_shown && hd_texture) {
                    float N = (float)hd_scale;
                    SDL_FRect src2 = {src.x * N, src.y * N, src.w * N, src.h * N};
                    SDL_RenderTexture(renderer, hd_texture, &src2, &to);
                }
            }
            SDL_SetTextureScaleMode(texture, mode_before);
        } else if (texture && !fill_menu_bands(density)) {
            SDL_RenderTexture(renderer, texture, nullptr, &dst);
            if (hd_shown && hd_texture) SDL_RenderTexture(renderer, hd_texture, nullptr, &dst);
        }
        if (splash) draw_splash(dst);
        draw_overlay(density);
        hd_shown = hd_was;
    };
    draw_picture(true);
    // RA2_NATIVE_WINDOW_DUMP=<file> (test runs): every 2 s, the whole window
    // as drawn (device pixels: the scaling, letterbox and fullscreen) to
    // <file>.<n>.bmp; RA2_NATIVE_WINDOW_DUMP_MS=<ms> sets another period (0: every present).
    static const char *window_dump = getenv("RA2_NATIVE_WINDOW_DUMP");
    static const char *window_dump_period = getenv("RA2_NATIVE_WINDOW_DUMP_MS");
    static Uint64 window_dump_ms = 0;
    static int window_dump_count = 0;
    if (!window_dump_to.empty()) {     // the step server's screenshot (lane P21): this picture to that file
        if (SDL_Surface *shot = SDL_RenderReadPixels(renderer, nullptr)) {
            SDL_SaveBMP(shot, window_dump_to.c_str());
            SDL_DestroySurface(shot);
        }
        window_dump_to.clear();
    }
    if (window_dump && *window_dump && (window_dump_count == 0 || window_dump_now ||
            SDL_GetTicks() - window_dump_ms >= (Uint64)(window_dump_period ? atoi(window_dump_period) : 2000))) {
        window_dump_ms = SDL_GetTicks();
        // RA2_NATIVE_WINDOW_DUMP_LOG=1 (test runs, lane N21): every picture's number logged, so a test
        // can place each in the run's log.
        static const bool window_dump_log = getenv("RA2_NATIVE_WINDOW_DUMP_LOG") != nullptr;
        if (window_dump_now || window_dump_log) fprintf(stderr, "host: window dump %d\n", window_dump_count);
        window_dump_now = false;
        if (SDL_Surface *shot = SDL_RenderReadPixels(renderer, nullptr)) {
            char name[1024];
            snprintf(name, sizeof name, "%s.%d.bmp", window_dump, window_dump_count++);
            SDL_SaveBMP(shot, name);
            SDL_DestroySurface(shot);
            // RA2_NATIVE_HD_COMPARE=1 (HD vehicles, lane C16): the same picture without the 2x overlay
            // beside it, <file>.<n>.1x.bmp, for before/after comparisons of one frame.
            static const bool hd_compare = getenv("RA2_NATIVE_HD_COMPARE") != nullptr;
            if (hd_compare && hd_shown) {
                draw_picture(false);
                if (SDL_Surface *plain = SDL_RenderReadPixels(renderer, nullptr)) {
                    snprintf(name, sizeof name, "%s.%d.1x.bmp", window_dump, window_dump_count - 1);
                    SDL_SaveBMP(plain, name);
                    SDL_DestroySurface(plain);
                }
                draw_picture(true);
            }
        }
    }
    SDL_RenderPresent(renderer);
    picture_drawn = true;
}

// The last picture again (a toggle changed, the layout moved, folded).
void redraw()
{
    if (SDL_IsMainThread() && texture) present_now(nullptr, tex_w, tex_h, 0);
}
}
// The step server's screenshot (lane P21, ra2/glue/stepserver_native.inc; test scaffolding): the last picture drawn,
// as the window shows it, to a BMP file. 1 when written from this (the main) thread.
extern "C" int ra2port_screenshot(const char *path)
{
    if (!SDL_IsMainThread() || !texture || !renderer) return 0;
    window_dump_to = path;
    present_now(nullptr, tex_w, tex_h, 0);
    return window_dump_to.empty() ? 1 : 0;
}
namespace {

void set_relative_cursor(bool show)
{
    if (show) SDL_ShowCursor(); else SDL_HideCursor();
}

// Audio: an SDL3 playback stream (stereo, signed 16-bit) that asks the port's
// DirectSound mixer for every block the device consumes.
void (*audio_mix)(short *out, int frames) = nullptr;
SDL_AudioStream *audio_stream = nullptr;
void SDLCALL audio_callback(void *, SDL_AudioStream *stream, int additional, int)
{
    short block[2048 * 2];
    while (additional > 0) {
        int frames = additional / 4;
        if (frames > 2048) frames = 2048;
        if (frames <= 0) break;
        audio_mix(block, frames);
        SDL_PutAudioStreamData(stream, block, frames * 4);
        additional -= frames * 4;
    }
}
bool open_audio(int rate, void (*mix)(short *out, int frames))
{
    // One line on stderr either way (user report 2026-11-09, M20: no sound in
    // play): the SDL driver and device, or why none opened.
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        fprintf(stderr, "audio: SDL audio init failed: %s\n", SDL_GetError());
        return false;
    }
    audio_mix = mix;
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, rate};
    SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, nullptr);
    if (!stream) {
        fprintf(stderr, "audio: no playback device (driver %s): %s\n", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "none", SDL_GetError());
        return false;
    }
    SDL_ResumeAudioStreamDevice(stream);
    audio_stream = stream;
    const char *device = SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(stream));
    fprintf(stderr, "audio: playing on \"%s\" (driver %s, %d Hz stereo)\n", device ? device : "default", SDL_GetCurrentAudioDriver(), rate);
    return true;
}

// Scripted input (--input-script=<file>, RA2_NATIVE_INPUT_SCRIPT; test runs):
// one event per line, "<frame> <action> <args>", run when that Main_Loop
// frame begins, through the same SDL event path as a player's input. A point
// P is "X Y" in game pixels or "@ID[:n][+dx,dy]": the screen pixel of the
// human player's n-th object of type ID (default the first), moved by dx, dy
// cells (the skirmish harness answers, link/harness_input.cpp).
//   move P | ldown P | lup P | rdown P | rup P
//   click P        move, then left down and up on the next two frames
//   rclick P       the same with the right button
//   drag P0 P1     move, left down, move, left up on four frames
//   key NAME       key down and up (SDL key names: A, Return, Escape, F1...)
//   keydown NAME | keyup NAME
// '#' starts a comment. A first field "t<ms>" instead of a frame plays the
// event that many milliseconds after the window opened (menus and dialogs,
// where no Main_Loop frame runs; Scout1119, M14); the order of the lines is
// kept within each kind. "d<k>+<ms>" plays it that many milliseconds after
// the k-th dialog was shown (counting every dialog the game shows); "s<k>+<ms>"
// that many milliseconds after the menu had settled once the k-th was shown (no
// work, input or repaint for 250 ms: its slide-in done; USER32 exposure_check, C5).
// Timed lines play in the order written.
struct Scripted { int frame; SDL_Event event; std::string spec; int ms = -1; int dialog = 0; };   // dialog < 0: "s<k>"
extern "C" long long ra2port_dialog_shown_ms(int k);
extern "C" long long ra2port_dialog_settled_ms(int k);
extern "C" long long ra2port_now_ms(void);
std::vector<Scripted> script;
size_t script_next = 0;
std::vector<Scripted> *script_out = &script;   // where parsed lines go (the file's script, or the step server's live lines)

int script_ms = -1;     // the line being read is timed ("t<ms>"): its events' offset
int script_dialog = 0;  // ... after the k-th dialog was shown ("d<k>+<ms>"), or settled (-k, "s<k>+<ms>")
Uint64 script_start = 0;
void script_parse_line(char *line);
void script_sort(std::vector<Scripted> &list, size_t from);
void script_mouse_event(int frame, Uint32 type, float x, float y, std::string const &spec, Uint8 button)
{
    Scripted s = {frame, {}, spec};
    if (script_ms >= 0) { s.ms = script_ms + (frame - 1000000) * 60; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
    s.event.type = type;
    if (type == SDL_EVENT_MOUSE_MOTION) {
        s.event.motion.which = script_mouse;
        s.event.motion.x = x;
        s.event.motion.y = y;
    } else {
        s.event.button.which = script_mouse;
        s.event.button.button = button;
        s.event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        s.event.button.clicks = 1;
        s.event.button.x = x;
        s.event.button.y = y;
    }
    script_out->push_back(s);
}

void script_key_event(int frame, bool down, const char *name)
{
    // "cmd+NAME", "alt+NAME": the key with that modifier (fullscreen and quit
    // shortcuts in test runs).
    SDL_Keymod mod = SDL_KMOD_NONE;
    for (;;) {
        if (!strncasecmp(name, "cmd+", 4)) { mod |= SDL_KMOD_LGUI; name += 4; }
        else if (!strncasecmp(name, "alt+", 4)) { mod |= SDL_KMOD_LALT; name += 4; }
        else break;
    }
    // '_' stands for a space in SDL key names ("Left_Ctrl"; M25: Ctrl+number groups).
    std::string spaced(name);
    for (char &c : spaced) if (c == '_') c = ' ';
    SDL_Keycode key = SDL_GetKeyFromName(spaced.c_str());
    if (key == SDLK_UNKNOWN) {
        fprintf(stderr, "input-script: unknown key %s\n", name);
        return;
    }
    Scripted s = {frame, {}, std::string()};
    if (script_ms >= 0) { s.ms = script_ms + (frame - 1000000) * 60; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
    s.event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    s.event.key.key = key;
    s.event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
    s.event.key.down = down;
    s.event.key.mod = mod;
    s.event.key.which = script_keyboard;
    script_out->push_back(s);
}

// A point at tokens[i]: "@spec" (one token) or "X Y" (two).
struct Point { float x = 0, y = 0; std::string spec; bool ok = false; };
Point script_point(std::vector<std::string> const &tokens, size_t &i)
{
    Point p;
    if (i < tokens.size() && tokens[i][0] == '@') {
        p.spec = tokens[i++].substr(1);
        p.ok = true;
    } else if (i + 1 < tokens.size()) {
        char *end1 = nullptr, *end2 = nullptr;
        p.x = strtof(tokens[i].c_str(), &end1);
        p.y = strtof(tokens[i + 1].c_str(), &end2);
        p.ok = *end1 == 0 && *end2 == 0;
        i += 2;
    }
    return p;
}

void load_script()
{
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    const char *path = getenv("RA2_NATIVE_INPUT_SCRIPT");
    if (!path || !*path) return;
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "input-script: cannot open %s\n", path);
        return;
    }
    char line[256];
    while (fgets(line, sizeof line, f)) script_parse_line(line);
    fclose(f);
    script_sort(script, 0);
    script_ms = -1;
    fprintf(stderr, "input-script: %zu events from %s\n", script.size(), path);
}

// One script line (load_script's, and the step server's live lines: ra2port_script_add).
void script_parse_line(char *line)
{
    {
        if (char *hash = strchr(line, '#')) *hash = 0;
        std::vector<std::string> tokens;
        for (char *t = strtok(line, " \t\r\n"); t; t = strtok(nullptr, " \t\r\n")) tokens.push_back(t);
        if (tokens.size() < 2) return;
        // Timed lines keep the frame arithmetic below (click: +1, +2) as 60 ms steps.
        script_ms = tokens[0][0] == 't' ? atoi(tokens[0].c_str() + 1) : -1;
        script_dialog = 0;
        if (tokens[0][0] == 'd' || tokens[0][0] == 's') {   // d<k>+<ms> / s<k>+<ms>: shown / settled
            script_dialog = atoi(tokens[0].c_str() + 1) * (tokens[0][0] == 's' ? -1 : 1);
            const char *plus = strchr(tokens[0].c_str(), '+');
            script_ms = plus ? atoi(plus + 1) : 0;
        }
        int frame = script_ms >= 0 ? 1000000 : atoi(tokens[0].c_str());
        std::string const action = tokens[1];
        size_t i = 2;
        bool ok = true;
        if (action == "blur" || action == "focus") {
            // blur / focus: the window loses or regains the focus (another app
            // in front; test scaffolding, Scout1209).
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = action == "blur" ? SDL_EVENT_WINDOW_FOCUS_LOST : SDL_EVENT_WINDOW_FOCUS_GAINED;
            script_out->push_back(s);
            return;
        }
        if (action == "leave") {
            // leave: the pointer leaves the window (SDL's mouse-leave; lane P48's tests: across the title bar to the
            // window's controls).
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
            script_out->push_back(s);
            return;
        }
        if (action == "resign" || action == "background" || action == "foreground") {
            // resign / background / foreground: the iOS lifecycle as SDL reports it (the scene
            // resigns active, enters the background, becomes active again; test scaffolding,
            // lane C22: a network game's background on the Mac, with RA2_NATIVE_TEST_BACKGROUND_SECONDS).
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = action == "resign" ? SDL_EVENT_WILL_ENTER_BACKGROUND
                           : action == "background" ? SDL_EVENT_DID_ENTER_BACKGROUND : SDL_EVENT_DID_ENTER_FOREGROUND;
            script_out->push_back(s);
            return;
        }
        if (action == "toolbar") {
            // toolbar ITEM: the touch controls' item as its button sends it (toolbar_tapped;
            // 3 is A-Move, -2 the Skip button, -3 the Keys button; lane C8's tests, as
            // RA2_NATIVE_TOOLBAR_TAPS on iOS). A hidden control's tap does nothing.
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = kScriptedToolbar;
            s.event.user.code = tokens.size() >= 3 ? atoi(tokens[2].c_str()) : -1;
            ok = (s.event.user.code >= 0 && s.event.user.code <= kHideItem) || s.event.user.code == kSkipButton
                 || s.event.user.code == kKeysButton
                 || (s.event.user.code <= kStripBase && s.event.user.code > kStripBase - kStripItems)    // the sidebar's drawn buttons
                 || (s.event.user.code <= kKbBase && s.event.user.code > kKbBase - kKbKeys);             // the game keyboard's keys
            if (ok) script_out->push_back(s);
            if (!ok) fprintf(stderr, "input-script: cannot read line %d %s\n", frame, action.c_str());
            return;
        }
        if (action == "dump") {
            // dump: the last picture drawn again and written to RA2_NATIVE_WINDOW_DUMP whatever its
            // period (lane C16's tests: a dialog idle in its own loop presents nothing new; timed
            // "tMS dump" lines play there too).
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = kScriptedDump;
            script_out->push_back(s);
            return;
        }
        if (action == "exitgame") {
            // exitgame: the game ends as the main menu's Exit Game and its question's OK end it
            // (ra2port::request_game_exit, the toggle's path without the toggle): WinMain returns
            // (lane P106's tests: the combined app back to its launcher).
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = kScriptedExitGame;
            script_out->push_back(s);
            return;
        }
        if (action == "window" || action == "minimize" || action == "restore" || action == "maximize") {
            // window W H / minimize / restore / maximize: the window's size changed as the player's
            // window controls change it, through SDL (lane P48's tests: the map after a resize).
            Scripted s = {frame, {}, action};   // the action in spec (window.data1/2 hold the size)
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = kScriptedWindow;
            if (action == "window") {
                ok = tokens.size() >= 4;
                s.event.window.data1 = ok ? atoi(tokens[2].c_str()) : 0;
                s.event.window.data2 = ok ? atoi(tokens[3].c_str()) : 0;
                ok = ok && s.event.window.data1 > 0 && s.event.window.data2 > 0;
            }
            if (ok) script_out->push_back(s);
            else fprintf(stderr, "input-script: cannot read line %d %s\n", frame, action.c_str());
            return;
        }
        if (action == "mapcheck") {
            // mapcheck: the window mapping checked both ways over the tactical area (lane C16's tests).
            Scripted s = {frame, {}, std::string()};
            s.event.type = kScriptedMapCheck;
            script_out->push_back(s);
            return;
        }
        if (action == "zoom") {
            // zoom FACTOR X Y: the zoom gestures' step (the wheel's, a pinch's) by FACTOR about the
            // game pixel X, Y (lane C16's tests).
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            s.event.type = kScriptedZoom;
            ok = tokens.size() >= 4;
            if (ok) {
                s.event.wheel.y = strtof(tokens[2].c_str(), nullptr);
                size_t at = 3;
                Point anchor = script_point(tokens, at);     // "X Y" or "@ID..." (resolved when played)
                ok = anchor.ok;
                s.spec = anchor.spec;
                s.event.wheel.mouse_x = anchor.x;
                s.event.wheel.mouse_y = anchor.y;
                if (ok) script_out->push_back(s);
            }
            if (!ok) fprintf(stderr, "input-script: cannot read line %d %s\n", frame, action.c_str());
            return;
        }
        if (action == "quit" || action == "wheel") {
            // quit: what Cmd+Q sends (SDL_EVENT_QUIT). wheel DX DY [X Y]: a
            // trackpad scroll of that many SDL units at the game pixel X, Y.
            Scripted s = {frame, {}, std::string()};
            if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
            if (action == "quit") s.event.type = SDL_EVENT_QUIT;
            else if (tokens.size() >= 4) {
                s.event.type = SDL_EVENT_MOUSE_WHEEL;
                s.event.wheel.which = script_mouse;
                s.event.wheel.x = strtof(tokens[2].c_str(), nullptr);
                s.event.wheel.y = strtof(tokens[3].c_str(), nullptr);
                s.event.wheel.mouse_x = tokens.size() >= 6 ? strtof(tokens[4].c_str(), nullptr) : 300.0f;
                s.event.wheel.mouse_y = tokens.size() >= 6 ? strtof(tokens[5].c_str(), nullptr) : 300.0f;
            } else ok = false;
            if (ok) script_out->push_back(s);
        } else if (action == "tdown" || action == "tmove" || action == "tup") {
            // tdown|tmove|tup X Y [finger]: a touch at game pixel X, Y (finger 1 by default;
            // the touch gestures' tests, Scout1248).
            Point a = script_point(tokens, i);
            ok = a.ok;
            if (ok) {
                Scripted s = {frame, {}, a.spec};   // @ID points resolve when played (Scout1295)
                if (script_ms >= 0) { s.ms = script_ms; s.frame = 0x7FFFFFFF; s.dialog = script_dialog; }
                s.event.type = action == "tdown" ? SDL_EVENT_FINGER_DOWN : action == "tmove" ? SDL_EVENT_FINGER_MOTION : SDL_EVENT_FINGER_UP;
                s.event.tfinger.touchID = script_touch;
                s.event.tfinger.fingerID = i < tokens.size() ? (SDL_FingerID)atoi(tokens[i].c_str()) : 1;
                s.event.tfinger.x = a.x;
                s.event.tfinger.y = a.y;
                script_out->push_back(s);
            }
        } else if (action == "key" || action == "keydown" || action == "keyup") {
            if (tokens.size() < 3) ok = false;
            else {
                if (action != "keyup") script_key_event(frame, true, tokens[2].c_str());
                if (action != "keydown") script_key_event(action == "key" ? frame + 1 : frame, false, tokens[2].c_str());
            }
        } else if (action == "drag") {
            Point a = script_point(tokens, i), b = script_point(tokens, i);
            ok = a.ok && b.ok;
            if (ok) {
                script_mouse_event(frame, SDL_EVENT_MOUSE_MOTION, a.x, a.y, a.spec, 0);
                script_mouse_event(frame + 1, SDL_EVENT_MOUSE_BUTTON_DOWN, a.x, a.y, a.spec, SDL_BUTTON_LEFT);
                script_mouse_event(frame + 2, SDL_EVENT_MOUSE_MOTION, b.x, b.y, b.spec, 0);
                script_mouse_event(frame + 3, SDL_EVENT_MOUSE_BUTTON_UP, b.x, b.y, b.spec, SDL_BUTTON_LEFT);
            }
        } else {
            Point a = script_point(tokens, i);
            ok = a.ok;
            if (!ok) {
            } else if (action == "move") script_mouse_event(frame, SDL_EVENT_MOUSE_MOTION, a.x, a.y, a.spec, 0);
            else if (action == "ldown") script_mouse_event(frame, SDL_EVENT_MOUSE_BUTTON_DOWN, a.x, a.y, a.spec, SDL_BUTTON_LEFT);
            else if (action == "lup") script_mouse_event(frame, SDL_EVENT_MOUSE_BUTTON_UP, a.x, a.y, a.spec, SDL_BUTTON_LEFT);
            else if (action == "rdown") script_mouse_event(frame, SDL_EVENT_MOUSE_BUTTON_DOWN, a.x, a.y, a.spec, SDL_BUTTON_RIGHT);
            else if (action == "rup") script_mouse_event(frame, SDL_EVENT_MOUSE_BUTTON_UP, a.x, a.y, a.spec, SDL_BUTTON_RIGHT);
            else if (action == "click" || action == "rclick") {
                Uint8 button = action == "rclick" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
                script_mouse_event(frame, SDL_EVENT_MOUSE_MOTION, a.x, a.y, a.spec, 0);
                script_mouse_event(frame + 1, SDL_EVENT_MOUSE_BUTTON_DOWN, a.x, a.y, a.spec, button);
                script_mouse_event(frame + 2, SDL_EVENT_MOUSE_BUTTON_UP, a.x, a.y, a.spec, button);
            } else ok = false;
        }
        if (!ok) fprintf(stderr, "input-script: cannot read line %d %s\n", frame, action.c_str());
    }
}

// Stable by frame from index `from`: the order within a frame is the script's.
void script_sort(std::vector<Scripted> &list, size_t from)
{
    for (size_t i = from + 1; i < list.size(); ++i) {
        for (size_t k = i; k > from && list[k - 1].frame > list[k].frame; --k) {
            Scripted t = list[k - 1];
            list[k - 1] = list[k];
            list[k] = t;
        }
    }
}

// The step server's live input (lane P21, ra2/glue/stepserver_native.inc; test scaffolding): one script line
// without its frame field, played from loop frame `frame` through the same SDL event path as the file's
// lines (frame-keyed actions only: no t/d/s timing). Returns the events queued.
std::vector<Scripted> live_script;
size_t live_next = 0;
}
extern "C" int ra2port_script_add(int frame, const char *text)
{
    char line[320];
    snprintf(line, sizeof line, "%d %s", frame, text);
    size_t before = live_script.size();
    script_out = &live_script;
    script_ms = -1;
    script_dialog = 0;
    script_parse_line(line);
    script_out = &script;
    script_sort(live_script, live_next);
    return (int)(live_script.size() - before);
}
namespace {

void play(Scripted &s, int number);
std::vector<size_t> timed;      // indices of timed events, in order
size_t timed_next = 0;
void frame(int number)
{
    release_held_buttons();
    // Every 30 s of play, the frame rate and (iOS) memory and thermal state in the log
    // (Scout1248).
    {
        static Uint64 since = 0;
        static int frames = 0;
        Uint64 now = SDL_GetTicks();
        if (!since) since = now;
        ++frames;
        if (now - since >= 30000) {
            std::string device = hostos::device_report();
            fprintf(stderr, "host: stats: %.1f frames/s%s%s\n", frames * 1000.0 / (double)(now - since), device.empty() ? "" : ", ", device.c_str());
            since = now;
            frames = 0;
        }
    }
    // Periodic checkpoints while a game runs (Scout1248): the game side saves at the end
    // of this Main_Loop pass.
    if (checkpoints && checkpoint_period_ms) {
        Uint64 now = SDL_GetTicks();
        if (!last_checkpoint_ms) last_checkpoint_ms = now;
        else if (now - last_checkpoint_ms >= checkpoint_period_ms) {
            last_checkpoint_ms = now;
            ra2port::request_checkpoint();
        }
    }
    // The toolbar's queued game commands, and the one-shot modes' release.
    if (!pending_commands.empty()) {
        std::vector<const char *> run;
        run.swap(pending_commands);
        for (const char *name : run)
            fprintf(stderr, "host: command %s %s\n", name, ra2_native_command(name) ? "run" : "not in this build");
    }
    if (mode_release_ms && SDL_GetTicks() >= mode_release_ms) {
        mode_release_ms = 0;
        release_modes();
    }
    if (kb_release_ms && SDL_GetTicks() >= kb_release_ms) kb_release_held();
    // Trackpad panning collected since the last frame (pump_events).
    int dx = (int)pan_dx, dy = (int)pan_dy;
    if (pan_last_ms && SDL_GetTicks() - pan_last_ms > 250) {
        pan_dx = pan_dy = pan_wheel = 0;    // the remainder of a finished gesture
        pan_last_ms = 0;
    } else if (dx || dy) {
        pan_dx -= dx;
        pan_dy -= dy;
        if (!ra2_native_scroll_map((int)pointer_x, (int)pointer_y, dx, dy)) {
            // No map pan in this build: 40 pixels of vertical motion make one
            // wheel notch (the sidebar scroll), fingers up scrolling it up.
            pan_wheel -= dy;
            HWND w = ra2port::main_window();
            for (; pan_wheel >= 40 || pan_wheel <= -40; pan_wheel += pan_wheel > 0 ? -40 : 40) {
                int delta = pan_wheel > 0 ? 120 : -120;
                ra2port::post_message(w, 0x020A, (WPARAM)((delta & 0xFFFF) << 16), mouse_lparam(pointer_x, pointer_y));
            }
        }
    }
    load_script();
    while (script_next < script.size() && script[script_next].frame <= number) {
        play(script[script_next++], number);
    }
    bool played = false;
    while (live_next < live_script.size() && live_script[live_next].frame <= number) {
        if (getenv("RA2_NATIVE_STEP_TRACE")) fprintf(stderr, "step-input: frame %d plays event %u (for %d) %s\n", number, live_script[live_next].event.type, live_script[live_next].frame, live_script[live_next].spec.c_str());
        play(live_script[live_next++], number);
        played = true;
    }
    // RA2_NATIVE_SCRIPT_ONLY=1 (lane P21, the step server's runs): the events played now reach the game's queue now, not at
    // the next PeekMessage pump (at most one a millisecond, user32.cpp): an uncapped loop runs frames faster than that, so
    // the frame a click landed in depended on the machine's speed and a recorded run did not replay the same.
    if (played || (script_next > 0 && script[script_next - 1].frame == number)) {
        static const bool script_only = getenv("RA2_NATIVE_SCRIPT_ONLY") && *getenv("RA2_NATIVE_SCRIPT_ONLY") == '1';
        if (script_only) pump_events();
    }
}
// Timed events (pump_events: menus and dialogs as well as the game).
void play_timed()
{
    load_script();
    if (!script_start) {
        script_start = SDL_GetTicks();
        for (size_t i = 0; i < script.size(); ++i) if (script[i].ms >= 0) timed.push_back(i);
    }
    // Timed events play in script order, each when due.
    Uint64 now = SDL_GetTicks() - script_start;
    while (timed_next < timed.size()) {
        Scripted &s = script[timed[timed_next]];
        if (s.dialog) {
            long long shown = s.dialog > 0 ? ra2port_dialog_shown_ms(s.dialog) : ra2port_dialog_settled_ms(-s.dialog);
            if (shown < 0 || ra2port_now_ms() - shown < s.ms) break;
        } else if ((Uint64)s.ms > now) {
            break;
        }
        fprintf(stderr, "input-script: t%llu event %u (steady %lld ms)\n", (unsigned long long)now, s.event.type, ra2port_now_ms());
        play(script[timed[timed_next++]], -1);
    }
}
void play(Scripted &s, int number)
{
    Uint32 id = window ? SDL_GetWindowID(window) : 0;
    {
        SDL_Event e = s.event;
        if (e.type == kScriptedToolbar) {
            fprintf(stderr, "input-script: frame %d: toolbar item %d\n", number, (int)e.user.code);
            toolbar_tapped((int)e.user.code);
            return;
        }
        if (e.type == kScriptedExitGame) {
            fprintf(stderr, "input-script: frame %d: exit game\n", number);
            ra2port::request_game_exit();
            return;
        }
        if (e.type == kScriptedDump) {
            window_dump_now = true;
            redraw();
            return;
        }
        if (e.type == kScriptedWindow) {
            if (!window) return;
            int w = e.window.data1, h = e.window.data2;
            if (s.spec == "window") {
                if (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) SDL_RestoreWindow(window);
                SDL_SetWindowSize(window, w, h);
            } else if (s.spec == "minimize") SDL_MinimizeWindow(window);
            else if (s.spec == "restore") SDL_RestoreWindow(window);
            else SDL_MaximizeWindow(window);
            SDL_SyncWindow(window);
            int ww = 0, wh = 0;
            SDL_GetWindowSize(window, &ww, &wh);
            fprintf(stderr, "input-script: frame %d: %s %dx%d: window now %dx%d points\n", number, s.spec.c_str(), w, h, ww, wh);
            return;
        }
        if (e.type == kScriptedMapCheck) {
            // Every 7th game pixel of the tactical area to the window and back: the largest error and
            // the pixels that would come back as another (the click lands where it is shown).
            int full[4];
            if (!ra2_enh_tactical_rect(full)) { fprintf(stderr, "input-script: frame %d: mapcheck: no game\n", number); return; }
            // Zoomed, the pixels shown: the part of the view standing for the tactical area.
            int x0 = full[0], y0 = full[1], x1 = full[0] + full[2], y1 = full[1] + full[3];
            if (zoom_on) {
                x0 = (int)ceil(zoom_show[0]);
                y0 = (int)ceil(zoom_show[1]);
                x1 = (int)(zoom_show[0] + zoom_show[2]);
                y1 = (int)(zoom_show[1] + zoom_show[3]);
            }
            double worst = 0;
            int other = 0, checked = 0;
            for (int y = y0; y < y1; y += 7)
                for (int x = x0; x < x1; x += 7) {
                    float wx = 0, wy = 0, bx = 0, by = 0;
                    game_to_window((float)x, (float)y, &wx, &wy);
                    window_to_game(wx, wy, &bx, &by);
                    double err = SDL_max(fabs(bx - x), fabs(by - y));
                    if (err > worst) worst = err;
                    if ((int)bx != x || (int)by != y) ++other;
                    ++checked;
                }
            fprintf(stderr, "host: mapcheck at map zoom %.3f: %d pixels, largest error %.5f, %d come back as another\n", map_zoom,
                    checked, worst, other);
            return;
        }
        if (e.type == kScriptedZoom) {
            if (!s.spec.empty()) {
                int px = 0, py = 0;
                if (!script_resolve_point(s.spec.c_str(), &px, &py)) {
                    fprintf(stderr, "input-script: frame %d: no point for @%s\n", number, s.spec.c_str());
                    return;
                }
                e.wheel.mouse_x = (float)px;
                e.wheel.mouse_y = (float)py;
            }
            float wx = 0, wy = 0;
            game_to_window(e.wheel.mouse_x, e.wheel.mouse_y, &wx, &wy);
            bool took = zoom_at(e.wheel.y, wx, wy);
            fprintf(stderr, "input-script: frame %d: zoom %.3f at %.0f,%.0f%s\n", number, e.wheel.y, e.wheel.mouse_x,
                    e.wheel.mouse_y, took ? "" : " (not over the map in play, or Zoom gestures off)");
            return;
        }
        if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) {
            e.key.windowID = id;
        } else if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_WINDOW_FOCUS_GAINED
                   || e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
            e.window.windowID = id;
            e.window.data1 = kScriptedFocus;
        } else if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WILL_ENTER_BACKGROUND || e.type == SDL_EVENT_DID_ENTER_BACKGROUND
                   || e.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        } else if (e.type == SDL_EVENT_FINGER_DOWN || e.type == SDL_EVENT_FINGER_MOTION || e.type == SDL_EVENT_FINGER_UP) {
            e.tfinger.windowID = id;
            int px = 0, py = 0;
            if (!s.spec.empty()) {
                // @SPEC/dx,dy: dx, dy game pixels from the point, as for the mouse (lane P108: a tap
                // just off a command-bar button). @shown:SPEC[/dx,dy]: the point as the screen shows
                // it at the base scale (the command bar's), taken through the window to the game pixel
                // a finger there gives: with the map zoomed, a point above the bar is in the zoomed view.
                std::string spec = s.spec;
                bool shown = spec.compare(0, 6, "shown:") == 0;
                if (shown) spec.erase(0, 6);
                int ox = 0, oy = 0;
                size_t slash = spec.find('/');
                if (slash != std::string::npos) {
                    sscanf(spec.c_str() + slash + 1, "%d,%d", &ox, &oy);
                    spec.resize(slash);
                }
                if (!script_resolve_point(spec.c_str(), &px, &py)) {
                    fprintf(stderr, "input-script: frame %d: no point for @%s\n", number, s.spec.c_str());
                    return;
                }
                e.tfinger.x = (float)(px + ox);
                e.tfinger.y = (float)(py + oy);
                if (shown && pic_h > 0) {
                    double scale = picture.h / pic_h;
                    float gx = 0, gy = 0;
                    window_to_game((float)(picture.x + e.tfinger.x * scale), (float)(picture.y + e.tfinger.y * scale), &gx, &gy);
                    fprintf(stderr, "input-script: frame %d: @%s shown at %.0f,%.0f is game pixel %.0f,%.0f\n", number,
                            s.spec.c_str(), e.tfinger.x, e.tfinger.y, gx, gy);
                    e.tfinger.x = gx;
                    e.tfinger.y = gy;
                }
            }
        } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
            e.wheel.windowID = id;
        } else {
            float x = e.type == SDL_EVENT_MOUSE_MOTION ? e.motion.x : e.button.x;
            float y = e.type == SDL_EVENT_MOUSE_MOTION ? e.motion.y : e.button.y;
            if (!s.spec.empty()) {
                // @SPEC/dx,dy: dx, dy game pixels from the point (test scaffolding:
                // a click that moves a little, as a trackpad's does; Scout1209).
                std::string spec = s.spec;
                int ox = 0, oy = 0;
                size_t slash = spec.find('/');
                if (slash != std::string::npos) {
                    sscanf(spec.c_str() + slash + 1, "%d,%d", &ox, &oy);
                    spec.resize(slash);
                }
                int px = 0, py = 0;
                if (!script_resolve_point(spec.c_str(), &px, &py)) {
                    fprintf(stderr, "input-script: frame %d: no point for @%s\n", number, s.spec.c_str());
                    return;
                }
                x = (float)(px + ox);
                y = (float)(py + oy);
            }
            // RA2_NATIVE_SCRIPT_AS_USER=1 (test scaffolding, M27): the event as a player's mouse
            // makes it, in window coordinates (converted back by the pump like a real event).
            static bool as_user = getenv("RA2_NATIVE_SCRIPT_AS_USER") != nullptr;
            if (as_user && renderer) {
                float wx = x, wy = y;
                game_to_window(x, y, &wx, &wy);
                x = wx;
                y = wy;
                if (e.type == SDL_EVENT_MOUSE_MOTION) e.motion.which = 0; else e.button.which = 0;
            }
            if (e.type == SDL_EVENT_MOUSE_MOTION) { e.motion.windowID = id; e.motion.x = x; e.motion.y = y; }
            else { e.button.windowID = id; e.button.x = x; e.button.y = y; }
        }
        SDL_PushEvent(&e);
        // As a player's keyboard: a printable key also types its character (SDL text input).
        static bool as_user_keys = getenv("RA2_NATIVE_SCRIPT_AS_USER") != nullptr;
        if (as_user_keys && e.type == SDL_EVENT_KEY_DOWN && e.key.key >= 0x20 && e.key.key < 0x7F) {
            static char text[2];
            text[0] = (char)e.key.key;
            text[1] = 0;
            SDL_Event t = {};
            t.type = SDL_EVENT_TEXT_INPUT;
            t.text.windowID = id;
            t.text.text = text;
            SDL_PushEvent(&t);
        }
    }
}

// Host::wait: the main thread is about to sleep; show the frame it left in the
// primary (presents from other threads stay deferred to the main thread).
void wait_begins()
{
    if (SDL_IsMainThread()) present_deferred();
}

// Host::keep_alive: SDL_PumpEvents moves the system's events into SDL's queue
// (the window answers, no spinning cursor) without translating them: the game
// reads them at its next PeekMessage, in order, as Windows queued input while
// the original was busy.
void keep_alive()
{
    if (SDL_IsMainThread()) SDL_PumpEvents();
}

// Host::held: the port's pause hold began or ended (Scout1247). The audio device stops
// with it (the mixer's play cursors stand still, as the game's clocks do) and starts again.
// Resume at start (lane I): the system may end the app while it is in the background.
// When going to the background saved a checkpoint (a game was running), a marker file
// says so; coming back removes it. The next start finds it only when the app was ended
// in the background (main.cpp offers the checkpoint then).
uint64_t checkpoint_before_background = 0;
std::string resume_marker() { return hostos::settings_dir() + "/resume.pending"; }
void game_held(bool on)
{
    if (audio_stream) {
        if (on) SDL_PauseAudioStreamDevice(audio_stream);
        else SDL_ResumeAudioStreamDevice(audio_stream);
    }
    fprintf(stderr, "host: game %s\n", on ? "held (paused)" : "running again");
    if (on && in_background && checkpoints && ra2port::last_checkpoint_saved_ns() != checkpoint_before_background) {
        if (FILE *f = fopen(resume_marker().c_str(), "w")) {
            fputs("CHECKPT.SAV\n", f);
            fclose(f);
            fprintf(stderr, "host: resume marker written (checkpoint saved on the way to the background)\n");
        }
    }
}

// The game's own icon on its window (lane C15d: the class icon from the user's game.exe,
// read at run time): the title bar and the taskbar on Windows. The Mac and iOS apps keep
// their bundle icons (an SDL window icon would replace the Dock's). Linux (lane L7) has no
// bundle and no icon in the repo, so its window takes game.exe's icon as Windows does.
void set_window_icon(void *host_window, const uint32_t *argb, int width, int height)
{
#if defined(_WIN32) || defined(__linux__)
    SDL_Window *w = (SDL_Window *)host_window;
    SDL_Surface *icon = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_ARGB8888, (void *)argb, width * 4);
    if (w && icon) {
        if (!SDL_SetWindowIcon(w, icon)) fprintf(stderr, "host: window icon: %s\n", SDL_GetError());
        else fprintf(stderr, "host: window icon %dx%d from game.exe\n", width, height);
    }
    SDL_DestroySurface(icon);
#else
    (void)host_window;
    (void)argb;
    (void)width;
    (void)height;
#endif
}

const ra2port::Host sdl_host = {create_window, pump_events, present, set_relative_cursor, open_audio, frame, wait_begins, keep_alive, game_held,
                                set_window_icon};

// Lifecycle (Scout1248): SDL calls this as each event is queued, so going to the
// background takes effect before the game reads its queue again: a checkpoint is asked
// for, the pause is requested and nothing more is drawn.
bool SDLCALL lifecycle_watch(void *, SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_RENDER_TARGETS_RESET: case SDL_EVENT_RENDER_DEVICE_RESET:
        picture_upload_all = hd_upload_all = true;     // the textures' pixels may be gone: the next picture goes up whole
        picture_drawn = false;
        break;
    case SDL_EVENT_WILL_ENTER_BACKGROUND: case SDL_EVENT_DID_ENTER_BACKGROUND:
        // A network game (lane C22): the resign active (WILL_ENTER_BACKGROUND, from the scene's
        // sceneWillResignActive) leaves it running; the real background (DID_ENTER_BACKGROUND)
        // runs it on the system's background time (background_tick).
        if (!in_background && ra2_native_network_game()) {
            if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
                if (!net_inactive) fprintf(stderr, "host: inactive (network game: the game runs on)\n");
                net_inactive = true;
                break;
            }
            in_background = true;
            background_runs = true;
            background_leaving = false;
            bool asked = background_asked = background_time_begin();
            double left = background_time_left();
            fprintf(stderr, "host: background (network game: the game runs on; background time %s%s)\n",
                    asked ? "asked" : "not available", left >= 0 ? (" " + std::to_string((int)left) + " s").c_str() : "");
            update_pause();
            break;
        }
        if (!in_background) {
            fprintf(stderr, "host: background\n");
            in_background = true;
            checkpoint_before_background = ra2port::last_checkpoint_saved_ns();
            if (checkpoints) ra2port::request_checkpoint();
            update_pause();
        }
        break;
    case SDL_EVENT_WILL_ENTER_FOREGROUND: case SDL_EVENT_DID_ENTER_FOREGROUND:
        if (net_inactive && !in_background) fprintf(stderr, "host: active again (network game)\n");
        net_inactive = false;
        if (in_background) {
            fprintf(stderr, "host: foreground%s\n", background_runs ? " (network game ran on)" : "");
            in_background = false;
            picture_upload_all = hd_upload_all = true;
            picture_drawn = false;
            background_runs = false;
            background_leaving = false;
            hostos::background_task_end();
            if (checkpoints && remove(resume_marker().c_str()) == 0) fprintf(stderr, "host: resume marker removed (back in the foreground)\n");
            layout_dirty = true;
            update_pause();
        }
        break;
    default:
        break;
    }
    return true;
}
void audio_interruption(bool on)
{
    fprintf(stderr, "host: audio interruption %s\n", on ? "began" : "ended");
    audio_interrupted = on;
    update_pause();
}
}  // namespace

// The enhancements' display settings (platform/sdl/enhancements.cpp applies them).
// Picture scaling: 0 sharp (SDL_SCALEMODE_PIXELART, the original look), 1 nearest, 2 smooth.
void ra2_host_set_picture_scaling(int mode)
{
    picture_scale_mode = mode == 1 ? SDL_SCALEMODE_NEAREST : mode == 2 ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_PIXELART;
    if (texture) SDL_SetTextureScaleMode(texture, picture_scale_mode);
    redraw();
}
void ra2_host_set_vsync(bool on)
{
    if (picture_vsync == on) return;
    picture_vsync = on;
    if (renderer) SDL_SetRenderVSync(renderer, on ? 1 : 0);
}
// Menu fill: 0 off (the original look), 1 blurred backdrop, 2 scale to fit (lane Y11b); RA2_NATIVE_MENU_FILL=backdrop|fit|off
// overrides it (tests, the C11 prototype's variable).
void ra2_host_set_menu_fill(int mode)
{
    if (const char *env = getenv("RA2_NATIVE_MENU_FILL")) {
        if (!strcmp(env, "backdrop")) mode = 1;
        else if (!strcmp(env, "fit")) mode = 2;
        else if (!strcmp(env, "off")) mode = 0;
    }
    bool on = mode == 1, fit = mode == 2;
    if (on != menu_fill_on || fit != menu_scale_fit)
        fprintf(stderr, "host: menu fill %s\n", on ? "blurred backdrop" : fit ? "scale to fit" : "off");
    menu_fill_on = on;
    menu_scale_fit = fit;
    layout_dirty = true;
    redraw();
}
void ra2_host_set_fullscreen(bool on) { set_fullscreen(on); }
bool ra2_host_is_fullscreen() { return is_fullscreen(); }
// A touch host (iOS): fullscreen is decided by the display (the Fullscreen row shows Automatic).
// Not a Linux desktop whose touch screen turned the touch controls on (touch_auto, lane L13): the
// mouse and keyboard are still there, and the page keeps their rows and words.
bool ra2_host_touch() { return (touch_ui && !touch_auto) || SDL_HasScreenKeyboardSupport(); }
// Enhancements > Long press time (enhancements.cpp apply): the touch gestures' hold (touch.cpp).
void ra2_host_set_touch_hold(int ms) { touch::set_hold_ms(ms); }
// Enhancements > One-shot orders (enhancements.cpp apply): Fire, Move and A-Move off after one touch
// on the map (release_modes); Add stays on either way.
void ra2_host_set_touch_oneshot(bool on)
{
    if (on != oneshot_orders) fprintf(stderr, "touch: one-shot orders %s\n", on ? "on" : "off");
    oneshot_orders = on;
}

void ra2_install_sdl_host()
{
    ra2port::set_host(&sdl_host);
    if (const char *v = getenv("RA2_NATIVE_FOCUS_PAUSE")) pause_on_focus_loss = *v == '1';
    if (const char *v = getenv("RA2_NATIVE_IGNORE_FOCUS")) ignore_system_focus = *v == '1';
    // Touches make their own gestures (touch.cpp), never SDL's mouse.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    // Nor the other way round (issue 56): on Android and iOS SDL makes a finger of a mouse's left button too, so a press
    // was a touch as well: a drag panned the map in place of the selection box.
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    // An Apple Pencil is a mouse (its hover moves the cursor, its tip is the left button), never a
    // finger as well: SDL sent each tip both ways, and the gesture's tap clicked a second time
    // after the mouse's click (user report: the pencil clicked by itself).
    SDL_SetHint(SDL_HINT_PEN_TOUCH_EVENTS, "0");
    touch_ui = SDL_HasScreenKeyboardSupport();
    if (const char *v = getenv("RA2_NATIVE_TOUCH_UI")) touch_ui = *v == '1', touch_at_first_touch = false;
    if (touch_ui) touch_at_first_touch = false;
    if (const char *v = getenv("RA2_NATIVE_CHECKPOINT_SECONDS")) {
        checkpoint_period_ms = (Uint64)atoi(v) * 1000u;
        checkpoints = true;
    }
    SDL_AddEventWatch(lifecycle_watch, nullptr);
    hostos::watch_audio_interruptions(audio_interruption);
}
// Mac app (main.cpp): start in fullscreen; what to save before a quit ends the
// process.
void ra2_sdl_host_options(bool app, bool fullscreen, void (*on_quit)())
{
    app_mode = app;
    // Widescreen (lane Y8): the Mac app's game mode follows its window (iOS picks it from the
    // screen at start: app_mode.hpp game_resolution).
#if defined(__APPLE__)
    widescreen = app && !SDL_HasScreenKeyboardSupport();     // the Mac app (Windows keeps its modes)
#endif
    want_fullscreen = fullscreen;
    before_exit = on_quit;
    pause_on_focus_loss = app;
}
// The touch app (iOS, main.cpp; Scout1248): checkpoints when it goes to the background and
// every `checkpoint_seconds` of play.
// The app's step at the main menu (main.cpp: a restart waiting for it, tests).
void ra2_sdl_host_main_menu_handler(void (*idle)())
{
    main_menu_idle = idle;
}
void ra2_sdl_host_touch_options(int checkpoint_seconds)
{
    checkpoints = true;
    if (!getenv("RA2_NATIVE_CHECKPOINT_SECONDS")) checkpoint_period_ms = (Uint64)checkpoint_seconds * 1000u;
}
// The app's own window becomes the game's (iOS: made before the game starts, for
// the import; Scout1247).
void ra2_sdl_host_use_window(SDL_Window *made) { window = made; }
// The combined app (lane Y5; engine_api.h): the game toggle freezes the picture while the game
// ends itself; when it has, the window stays for the other engine and what this engine made
// with SDL goes (the renderer with its textures, the audio stream, the event watch), since the
// next engine's host makes its own and this one's code must no longer be called.
void ra2_sdl_host_freeze(bool on) { presents_frozen = on; }
void *ra2_sdl_host_window() { return window; }
void ra2_sdl_host_release()
{
    SDL_RemoveEventWatch(lifecycle_watch, nullptr);
    if (audio_stream) SDL_DestroyAudioStream(audio_stream);
    audio_stream = nullptr;
    if (window) SDL_StopTextInput(window);
    // The touch controls over the window (iOS: the toolbar, Keys and Skip) go with the game: the next
    // engine shows its own, and the launcher (lane P106: back to it after Exit Game) has none.
    hostos::toolbar_show(false);
    hostos::keys_button_show(false);
    hostos::skip_button_show(false);
    // The touches' own gestures (ra2_install_sdl_host) were this game's: SDL's mouse from touches is
    // back on for whatever the window shows next (the launcher takes fingers itself either way).
    SDL_ResetHint(SDL_HINT_TOUCH_MOUSE_EVENTS);
    SDL_ResetHint(SDL_HINT_MOUSE_TOUCH_EVENTS);
    if (renderer) SDL_DestroyRenderer(renderer);   // its textures with it
    renderer = nullptr;
    texture = nullptr;
    fprintf(stderr, "host: released for the next engine (window kept)\n");
}
// The window's fullscreen state at exit (remembered in the settings).
// The latched state, not a live query (Scout1250): at the quit the window is gone or already
// restored to windowed, and the live answer then is false whatever the player had. The latch is
// kept current by set_fullscreen and by the window's own enter/leave events, which is every way
// the state changes; the window's live flag is folded in while it exists, so a fullscreen the
// host never saw (a window manager's) still counts.
bool ra2_sdl_host_fullscreen() { return fullscreen_latched || is_fullscreen(); }

// Lane C18: the left button's last press was a touch's (link/native_modern_controls.cpp).
extern "C" int ra2_host_touch_click(void) { return left_press_touch ? 1 : 0; }
// The games' message list away from rounded corners (message_inset; ra2/glue/zoom_native.inc, yr/glue/yr_map_zoom.cpp).
extern "C" void ra2_enh_message_inset(int tac_x, int tac_y, int tac_w, int tac_h, int *dx, int *dy)
{
    message_inset(tac_x, tac_y, tac_w, tac_h, dx, dy);
}

// Widescreen (lane Y8, user report 2026-11-16; link/native_widescreen.cpp asks at the shell's idle
// step): the game mode for the window's aspect, when it differs from the current one (cur_w x
// cur_h) and the window has settled (no resize for 300 ms). The lines are the player's (the
// height of the mode the player last chose: start-up, Options); the width that many lines times
// the window's aspect, a multiple of 8, with the sidebar column's extra width given back when the
// Game interface size shows it larger (as the iOS app's start does); a window squarer than 4:3
// keeps 800 wide and grows taller (app_mode.hpp game_resolution's rule). Off unless the Mac app
// (or RA2_NATIVE_WIDESCREEN=1, tests); never in play.
void widescreen_mode(int lines, double aspect, int &tw, int &th)
{
    th = lines;
    int sidebar = ra2_enh_sidebar_rows_for(th);
    double ratio = sidebar > 0 && sidebar < th ? (double)th / sidebar : 1.0;
    // (w - 168) + 168 * ratio == lines * aspect: the map at one scale, the sidebar column at ratio.
    tw = ((int)((th * aspect - kSidebarWidth * (ratio - 1)) / 8 + 0.5)) * 8;
    if (tw < 800) {
        tw = 800;
        th = ((int)((800 + kSidebarWidth * (ratio - 1)) / aspect + 0.5)) & ~1;
        if (th < lines) th = lines;
    }
}
// Set Game Resolution's modes on a widescreen host (lane P99, user report 2026-12-03: only 4:3 modes
// were listed, and a 4:3 pick was widened again to the window's aspect during the mode's trial,
// leaving the Options screen laid out for the old mode): the usual line counts, each at the width
// widescreen_mode gives it for the window's aspect, so the mode the player picks is the one the
// window keeps (no second change). Line counts above the display's own pixel rows are left out (as
// DirectDraw lists only the modes the display has). The port lists them in place of its fixed
// modes (port/src/ddraw_dsound.cpp EnumDisplayModes); updated at every shell idle step (below).
extern "C" void ra2port_set_display_modes(const int *pairs, int count);   // port/src/ddraw_dsound.cpp
void update_widescreen_modes()
{
    int ww = 0, wh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    if (ww <= 0 || wh <= 0) return;
    int rows = 0;
    if (SDL_DisplayID display = SDL_GetDisplayForWindow(window)) {
        if (const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(display))
            rows = (int)(mode->h * (mode->pixel_density > 0 ? mode->pixel_density : 1.0f) + 0.5f);
    }
    static const int kLines[] = {480, 600, 720, 768, 900, 1024, 1080, 1200, 1440};
    int pairs[2 * (sizeof kLines / sizeof kLines[0])];
    int count = 0;
    double aspect = (double)ww / wh;
    for (int lines : kLines) {
        if (rows > 0 && lines > rows && lines > 600) continue;
        int tw = 0, th = 0;
        widescreen_mode(lines, aspect, tw, th);
        pairs[2 * count] = tw;
        pairs[2 * count + 1] = th;
        ++count;
    }
    static int last[2 * (sizeof kLines / sizeof kLines[0])], last_count = -1;
    if (count == last_count && !memcmp(pairs, last, sizeof(int) * 2 * count)) return;
    memcpy(last, pairs, sizeof(int) * 2 * count);
    last_count = count;
    ra2port_set_display_modes(pairs, count);
}
// (The game side asks nothing while a mode's trial is under way: ra2/glue/ownrdraw_native.inc, lane P99.)
extern "C" int ra2_host_widescreen_target(int cur_w, int cur_h, int *w, int *h)
{
    if (!widescreen_on() || !window) return 0;
    update_widescreen_modes();
    if (ra2_enh_game_in_play() || ra2port::movie_playing()) return 0;
    if (SDL_GetTicks() - window_resized_ms < 300 || cur_w <= 0 || cur_h <= 0) return 0;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    if (ww <= 0 || wh <= 0) return 0;
    int lines = widescreen_lines > 0 ? widescreen_lines : cur_h;
    double aspect = (double)ww / wh;
    int tw, th;
    widescreen_mode(lines, aspect, tw, th);
    if (tw == cur_w && th == cur_h) return 0;
    // A 4:3 window (within a pixel) keeps the player's mode: the original's frames.
    if (fabs(aspect - (double)cur_w / cur_h) * cur_h < 1.0 && cur_h == lines) return 0;
    *w = tw;
    *h = th;
    widescreen_own_change = true;
    fprintf(stderr, "host: widescreen: window %dx%d points, %d lines: %dx%d\n", ww, wh, lines, tw, th);
    return 1;
}

// The step server's transport (lane P21, ra2/glue/stepserver_native.inc; test scaffolding): a Unix socket the game
// serves commands on while it is paused, one client at a time (ra2/tools/ra2_step.py). Each reply line ends in '\n';
// the game side ends each reply with a line ".". POSIX only: elsewhere no server (the replay needs none).
#ifndef _WIN32
#include <sys/socket.h>
#include <sys/un.h>
#include <errno.h>
namespace {
int step_listener = -1;
int step_client = -1;
std::string step_pending;
}
extern "C" int ra2port_step_listen(const char *path)
{
    struct sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof address.sun_path) return 0;
    strcpy(address.sun_path, path);
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    if (bind(fd, (struct sockaddr *)&address, sizeof address) != 0 || listen(fd, 4) != 0) {
        close(fd);
        return 0;
    }
    step_listener = fd;
    return 1;
}
// Without a connected client: wait for the next one (connected_only 0), or answer -2 at once (1: the game is over and runs
// on to its score screen once the last client's commands are answered).
extern "C" int ra2port_step_getline_ex(char *buffer, int size, int connected_only);
extern "C" int ra2port_step_getline(char *buffer, int size) { return ra2port_step_getline_ex(buffer, size, 0); }
extern "C" int ra2port_step_getline_ex(char *buffer, int size, int connected_only)
{
    if (step_listener < 0) return -1;
    for (;;) {
        size_t newline = step_pending.find('\n');
        if (newline != std::string::npos) {
            std::string line = step_pending.substr(0, newline);
            step_pending.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            snprintf(buffer, (size_t)size, "%s", line.c_str());
            return (int)strlen(buffer);
        }
        if (step_client < 0) {
            if (connected_only) return -2;
            step_client = accept(step_listener, nullptr, nullptr);
            if (step_client < 0 && errno == EINTR) continue;   // a signal (a debugger attaching) is not the end of serving
            if (step_client < 0) return -1;
#ifdef SO_NOSIGPIPE
            int one = 1;     // a client gone before its reply must not end the game (SIGPIPE)
            setsockopt(step_client, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
            step_pending.clear();
        }
        char chunk[512];
        ssize_t got = read(step_client, chunk, sizeof chunk);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) {
            close(step_client);
            step_client = -1;
            continue;
        }
        step_pending.append(chunk, (size_t)got);
    }
}
extern "C" void ra2port_step_reply(const char *text)
{
    if (step_client < 0) return;
    std::string out(text);
    if (out.empty() || out.back() != '\n') out += '\n';
    for (size_t sent = 0; sent < out.size();) {
        ssize_t n = write(step_client, out.data() + sent, out.size() - sent);
        if (n <= 0) return;
        sent += (size_t)n;
    }
}
#else
extern "C" int ra2port_step_listen(const char *) { return 0; }
extern "C" int ra2port_step_getline(char *, int) { return -1; }
extern "C" int ra2port_step_getline_ex(char *, int, int) { return -1; }
extern "C" void ra2port_step_reply(const char *) {}
#endif
extern "C" void ra2port_exit_now(int code)
{
    fflush(stdout);
    fflush(stderr);
    _exit(code);
}
// Host-path file access for the step server (lane P21): the game units' fopen resolves names against the game and
// write folders (port/src/crt.cpp ra2_fopen); the step server's record, replay and planning files are the host's
// paths as given.
extern "C" int ra2port_host_write_file(const char *path, const void *data, int size, int append)
{
    FILE *f = fopen(path, append ? "ab" : "wb");
    if (!f) return 0;
    size_t wrote = fwrite(data, 1, (size_t)size, f);
    fclose(f);
    return wrote == (size_t)size;
}
extern "C" char *ra2port_host_read_file(const char *path, int *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return nullptr;
    std::string all;
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) all.append(chunk, n);
    fclose(f);
    char *out = (char *)malloc(all.size() + 1);
    memcpy(out, all.data(), all.size());
    out[all.size()] = 0;
    if (size) *size = (int)all.size();
    return out;
}
