// SPDX-License-Identifier: GPL-3.0-or-later
// The host's app hooks for yr-native (lane Y7; platform/sdl/host.cpp declares weak defaults, the
// RA2 game's strong ones are native/link/app_hooks.cpp): the touch layer's map pan and the
// settings' save, written against the YR tree's own classes.
//   ra2_native_scroll_map: a swipe over the tactical view (touch.cpp; trackpad panning on the Mac)
//     moves the view by the fingers' pixels: Tactical::Get_Tactical_Position (gamemd.exe
//     0x006D6170) and Set_Tactical_Position (0x006D6000, which clamps to the map and flags the
//     redraw), as the RA2 hook does with RA2's (0x006A67B0, 0x006A6640). Without it a swipe over
//     the map turned the wheel.
//   ra2_native_team_button_at (lane Y15): the command-bar team button (1-3) under a game pixel,
//     else 0, for the touch host's hold on a team button (platform/sdl/touch.cpp): the bar's buttons
//     (tab.cpp FUN_006CFD40, gamemd.exe's button of a command; Team01..Team03 commands
//     DAT_00B0CC20..DAT_00B0CD28) while the bar is open (TabClass::ThumbActive), as the RA2 hook.
//   ra2_native_command: the touch toolbar's Stop, Scatter and Base (platform/sdl/host.cpp):
//     a command of AllCommands by unique name.
//   ra2_native_save_settings: RA2MD.INI saved as the main menu's Exit Game does
//     (GameOptionsClass::Save_Settings).
//   yr_native_main_loop / yr_native_play_over (fixups.json, conquer.cpp's game loop): the host's
//     per-frame work and in-play mark, as the RA2 game's Main_Loop seam gives them
//     (link/harness_skirmish.cpp): ra2_enh_in_play (the touch toolbar shows in play only) and
//     ra2port_frame (the host's frame: the touch layer's held buttons and pans, the input
//     script's frame-numbered lines, the frame-rate line). Main_Loop's result is returned as is.
#include "always.h"
#include "geometry.h"
#include "tactical.h"
#include "_tactica.h"
#include "goptions.h"
#include "globals.h"
#include "mainloop.h"
#include "saveload.h"
#include "mouse.h"
#include "shapebtn.h"
#include "shapeset.h"
#include "convert.h"
#include "scenario.h"
#include "session.h"
#include "multiplayer.h"
#include "command.h"
#include "_command.h"
#include "conquer.h"
#include "loaddlg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" void ra2_enh_in_play(int on);   // platform/sdl/enhancements.cpp
extern "C" void ra2port_frame(int frame);  // port/src/run_progress.cpp
extern "C" void ra2port_progress(const char *milestone, const char *detail);   // port/src/run_progress.cpp
extern "C" int ra2port_skirmish_frames(void);                                   // the same: --frames=N

// The pan does nothing while the game ignores the player's input (IgnoreInput, gamemd.exe 0x00A8ED9C, the
// variable ra2-decomp also names UserInputLocked: a mission's locked intro, the LOCK_INPUT trigger action 0x006E2660 ->
// Lock_Scenario_Input 0x00684240, until its unlock), as the original's own edge and drag scrolling refuse then
// (ScrollClass::Scroll_AI 0x00692F30); it is taken (1) and dropped, not turned into sidebar wheel notches (lane N32,
// Red Alert 2's lane N31 carried over).
extern "C" int ra2_native_scroll_map(int, int, int dx, int dy)
{
    Tactical *tactical = TacticalMap;
    if (!tactical) return 0;
    if (IgnoreInput) {
        static int last = -1000;
        if (Frame - last > 30 || Frame < last) fprintf(stderr, "scroll: input locked (frame %d): the pan is ignored\n", Frame);
        last = Frame;
        return 1;
    }
    Point2D view = tactical->Get_Tactical_Position();
    view.X += dx;
    view.Y += dy;
    tactical->Set_Tactical_Position(view);
    return 1;
}

extern MouseClass Map;
extern int DAT_00B0CC20;   // tab.cpp: the Team01 command
extern int DAT_00B0CD28;   // tab.cpp: the Team03 command
ShapeButtonClass * __fastcall FUN_006CFD40(int button);   // tab.cpp (gamemd.exe 0x006CFD40)

extern "C" int ra2_native_team_button_at(int x, int y)
{
	if (!Map.ThumbActive) return 0;
	for (int command = DAT_00B0CC20; command >= 0 && command <= DAT_00B0CD28; command++) {
		ShapeButtonClass * button = FUN_006CFD40(command);
		if (button && button->Is_Enabled() && x >= button->X && x < button->X + button->Width &&
			y >= button->Y && y < button->Y + button->Height) {
			return command - DAT_00B0CC20 + 1;
		}
	}
	return 0;
}

// Lane P108: the touch host's command-bar snap (platform/sdl/host.cpp touch_snap), as the RA2 game's
// (ra2/glue/tab_native.inc, zoom_native.inc).
//   ra2_native_command_bar_buttons: the rectangles (X, Y, Width, Height, game pixels) of the bar's buttons a
//     click can reach now: the commands' buttons (FUN_006CFD40, TabClass::Get_Button) in the gadget list (shown
//     while the bar is open; a greyed one is listed too, so a tap beside it is not sent to its neighbour) and the
//     thumb shown (ButtonA, the close thumb, on the open bar; ButtonB, the open thumb, on the closed one).
//   ra2_native_object_at: would a click at this game pixel take a techno (Tactical::Get_Selectable_Object,
//     the click's own pick; terrain objects do not count)? Its RTTI + 1, else 0 (also outside the view).
struct CommandBarStatics {   // tab.cpp
	static ShapeButtonClass Buttons[25];
	static ShapeButtonClass ButtonA;
	static ShapeButtonClass ButtonB;
};
extern Rect TacticalRect;   // the view rectangle (DSurface::ViewBounds)
static bool Bar_In_Gadget_List(GadgetClass const * gadget)
{
	for (GadgetClass * g = GScreenClass::Buttons; g != NULL; g = (GadgetClass *)g->Get_Next()) {
		if (g == gadget) return true;
	}
	return false;
}
extern "C" int ra2_native_command_bar_buttons(int * rects, int max)
{
	ShapeButtonClass * found[12];
	int count = 0;
	if (Map.ThumbActive) {
		for (int command = 0; command < 11; command++) {
			ShapeButtonClass * button = FUN_006CFD40(command);
			bool twice = false;
			for (int k = 0; k < count; k++) twice = twice || found[k] == button;
			if (button != NULL && !twice && Bar_In_Gadget_List(button)) found[count++] = button;
		}
	}
	ShapeButtonClass * thumb = Map.ThumbActive ? &CommandBarStatics::ButtonA : &CommandBarStatics::ButtonB;
	if (Bar_In_Gadget_List(thumb)) found[count++] = thumb;
	int n = 0;
	for (; n < count && n < max; n++) {
		rects[4 * n + 0] = found[n]->X;
		rects[4 * n + 1] = found[n]->Y;
		rects[4 * n + 2] = found[n]->Width;
		rects[4 * n + 3] = found[n]->Height;
	}
	return n;
}
extern "C" int ra2_native_object_at(int x, int y)
{
	Tactical * tactical = TacticalMap;
	Rect const & view = TacticalRect;
	if (tactical == NULL || x < view.X || y < view.Y || x >= view.X + view.Width || y >= view.Y + view.Height) return 0;
	ObjectClass * object = tactical->Get_Selectable_Object(Point2D(x - view.X, y - view.Y));
	return object != NULL && object->Is_Techno() ? object->What_Am_I() + 1 : 0;
}

// Test scaffolding (lane N3): an input script's point "@cmd=<command>" is the middle of the command
// bar's button for that command (ra2port_set_point_resolver, port/src/run_progress.cpp; the host
// asks it for any point that is not "@team=N"). Known commands: the bar's buttons the tests press.
// "@node=N" is the N-th planned node (yr_harness_node_point); "@thumb" the middle of the bar's thumb
// button shown now (the close thumb while the bar is open, the open thumb while it is closed); "@unit=ID" the
// player's first techno of type ID on the view.
extern int DAT_00B0CB38;   // tab.cpp: the TypeSelect command
extern int DAT_00B0CB3C;   // tab.cpp: the Beacon command
extern int DAT_00B0CC1C;   // tab.cpp: the PlanningMode command
extern "C" int yr_harness_node_point(int n, int *x, int *y);   // glue/yr_harness.cpp: "@node=N" (lane N23)
extern "C" int yr_harness_thumb_point(int *x, int *y);           // glue/yr_harness.cpp: "@thumb" (lane N27)
extern "C" int yr_harness_unit_point(char const *id, int *x, int *y);   // glue/yr_harness.cpp: "@unit=ID" (lane P19)
extern "C" int yr_step_resolve_point(char const *spec, int *x, int *y);  // glue/yr_stepserver.cpp: "@^ID", "@=X,Y" ... (lane P50)
static int Resolve_Bar_Point(const char *spec, int *x, int *y)
{
	if (!strncmp(spec, "unit=", 5)) return yr_harness_unit_point(spec + 5, x, y);
	if (!strncmp(spec, "node=", 5)) return yr_harness_node_point(atoi(spec + 5), x, y);
	if (!strcmp(spec, "thumb")) return yr_harness_thumb_point(x, y);
	if (strncmp(spec, "cmd=", 4)) return yr_step_resolve_point(spec, x, y);   // glue/yr_stepserver.cpp (lane P50)
	if (!Map.ThumbActive) return 0;
	int command = -1;
	if (!strcmp(spec + 4, "TypeSelect")) command = DAT_00B0CB38;
	else if (!strcmp(spec + 4, "Beacon")) command = DAT_00B0CB3C;
	else if (!strcmp(spec + 4, "PlanningMode")) command = DAT_00B0CC1C;
	ShapeButtonClass * button = command >= 0 ? FUN_006CFD40(command) : NULL;
	if (button == NULL || !button->Is_Enabled()) {
		fprintf(stderr, "input-script: no command bar button for %s (command %d)\n", spec, command);
		return 0;
	}
	*x = button->X + button->Width / 2;
	*y = button->Y + button->Height / 2;
	return 1;
}
extern "C" void ra2port_set_point_resolver(int (*resolver)(const char *spec, int *x, int *y));   // port/src/run_progress.cpp
static int const bar_point_registered = (ra2port_set_point_resolver(Resolve_Bar_Point), 0);

// The touch app's on-screen keyboard for the game's own text entry (lane N3; the RA2 game's hooks are
// native/link/native_text_entry.cpp, the host's weak defaults platform/sdl/host.cpp). Not original code.
//   ra2_native_new_edit_focused: Yuri's Revenge's player-name fields are a dialog's Edit that
//     OwnerDraw's FUN_0060F320 (gamemd.exe 0x0060F320) hides and replaces with a ListBox carrying a
//     NewEditLink ("NewEdit") in its GWL_USERDATA, drawn and typed into by OwnerDraw::NewEditHandler.
//     The focus is such a list box and it is shown. (The user's Duo report, 2026-11-19: the keyboard
//     did not come up in the skirmish name field; port/src/user32.cpp answered only for windows of
//     the classes Edit and NewEdit.)
//   ra2_native_message_edit_open: the edit line the game draws in the message list for chat and
//     beacon text (Session.Messages, MessageListClass::IsEdit) is open.
struct NewEditLink {   // ownrdraw.cpp (gamemd.exe 0x0060F320)
	const char *className;
	LONG style;
};
extern "C" intptr_t ra2port_get_window_ptr(const volatile void *window, int index);   // port/src/user32.cpp
extern "C" int ra2_native_new_edit_focused(void)
{
	HWND focus = GetFocus();
	if (!focus || !IsWindowVisible(focus)) return 0;
	NewEditLink const *link = (NewEditLink const *)ra2port_get_window_ptr(focus, -21);   // GWL_USERDATA
	return link && link->className && !strcmp(link->className, "NewEdit");
}
extern "C" int ra2_native_message_edit_open(void)
{
	return Session.Messages.Is_Edit() ? 1 : 0;
}

extern "C" void ra2_native_save_settings(void)
{
    Options.Save_Settings();
}

// Test harness (lane Y9; RA2's link/harness_save.cpp, test scaffolding, never game behaviour):
// RA2_NATIVE_SAVE_AT=<frame>[,<file>] saves the game at that loop frame as the options menu's
// Save ends in (Save_Game), under <file> (default SAVE0001.SAV) in the game's write folder.
static void yr_native_harness_save(int frame)
{
    static int at = -2;
    static char file[64] = "SAVE0001.SAV";
    if (at == -2) {
        at = -1;
        if (char const *env = getenv("RA2_NATIVE_SAVE_AT")) {
            at = atoi(env);
            if (char const *comma = strchr(env, ',')) snprintf(file, sizeof file, "%s", comma + 1);
        }
    }
    if (at < 0 || frame != at) return;
    bool saved = Save_Game(file, L"Native harness save", false);
    char detail[128];
    snprintf(detail, sizeof detail, "frame %d: %s %s", frame, saved ? "saved" : "save failed", file);
    fprintf(stderr, "harness-save: %s\n", detail);
    ra2port_progress("harness-save", detail);
}

// RA2_NATIVE_LOAD_AT=<frame>,<file> (issue 15 part 1.3, test scaffolding): loads <file> mid-game as the in-game
// options menu's Load does (Game_Options_Dialog: LoadOptionsClass's Load_File, then a full redraw), inside the in-game
// menu's dialog loop (Ingame_Menu_Dialog's Yr_Dialog_Screen around it: the in-play dialogs' screen size with Zoom gestures or
// a box), as Red Alert 2's harness (glue/mainloop_native.inc).
void Yr_Dialog_Screen(bool on);   // glue/yr_map_zoom.cpp
static void yr_native_harness_load(int frame)
{
    static int at = -2;
    static char file[64] = "SAVE0001.SAV";
    if (at == -2) {
        at = -1;
        if (char const *env = getenv("RA2_NATIVE_LOAD_AT")) {
            at = atoi(env);
            if (char const *comma = strchr(env, ',')) snprintf(file, sizeof file, "%s", comma + 1);
        }
    }
    if (at < 0 || frame != at) return;
    Yr_Dialog_Screen(true);
    bool loaded = LoadOptionsClass().Load_File(file);
    Map.Flag_To_Redraw(GS_REDRAW_ALL);
    Yr_Dialog_Screen(false);
    char detail[128];
    snprintf(detail, sizeof detail, "frame %d: %s %s", frame, loaded ? "loaded" : "load failed", file);
    fprintf(stderr, "harness-load: %s\n", detail);
    ra2port_progress("harness-load", detail);
}

// The harness's `save <file>` and `load <file>` orders (yr_harness.cpp, test scaffolding): asked for during a
// frame's orders and carried out at the start of the next, where RA2_NATIVE_SAVE_AT and _LOAD_AT are (the mod
// soak: saves and loads again and again while effects are alive, ra2yr-ares tests/run_mod_soak.py).
static char harness_save_file[64], harness_load_file[64];
void yr_native_harness_request(bool load, char const *file)
{
    snprintf(load ? harness_load_file : harness_save_file, sizeof harness_save_file, "%s", file);
}
static void yr_native_harness_requests(int frame)
{
    if (harness_save_file[0]) {
        bool saved = Save_Game(harness_save_file, L"Native harness save", false);
        fprintf(stderr, "harness-save: frame %d: %s %s\n", frame, saved ? "saved" : "save failed", harness_save_file);
        harness_save_file[0] = 0;
    }
    if (harness_load_file[0]) {
        Yr_Dialog_Screen(true);
        bool loaded = LoadOptionsClass().Load_File(harness_load_file);
        Map.Flag_To_Redraw(GS_REDRAW_ALL);
        Yr_Dialog_Screen(false);
        fprintf(stderr, "harness-load: frame %d: %s %s\n", frame, loaded ? "loaded" : "load failed", harness_load_file);
        harness_load_file[0] = 0;
    }
}

void yr_native_harness_frame(int frame);
extern "C" void yr_step_server_frame(int frame);   // glue/yr_stepserver.cpp (lane P50)

void Yr_Map_Zoom_Frame();   // glue/yr_map_zoom.cpp: a zoom gesture's step (lane N18)
void Yr_Map_Zoom_End();     // glue/yr_map_zoom.cpp: play is over (lane N21)
static void Yr_Touch_Sidebar_Frame(void);   // below (lane A3)
bool yr_native_main_loop(void)
{
    static int frames = 0;
    ra2_enh_in_play(1);
    bool over = Main_Loop();
    // Main_Loop returned true (won, lost, restarted or aborted: the game loop's end check runs next):
    // play is over and a zoomed game's last frame is cleared, as Red Alert 2 does at the same point
    // (link/native_map_zoom.cpp Native_Map_Zoom_End). Only marking play over (before lane N21) showed
    // that frame whole until the end check cleared it, or, after Abort Mission, through Do_Abort's
    // wait: the zoomed map small in the screen's top left corner (the user's Duo report, 2026-11-20).
    if (over) Yr_Map_Zoom_End();
    else Yr_Map_Zoom_Frame();
    Yr_Touch_Sidebar_Frame();   // lane A3: the touch command strip's commands
    ra2port_frame(++frames);
    yr_native_harness_save(frames);
    yr_native_harness_load(frames);
    yr_native_harness_requests(frames);
    yr_native_harness_frame(frames);   // yr_harness.cpp: RA2_NATIVE_ORDERS, RA2_NATIVE_FORCE_END (lane Y12)
    yr_step_server_frame(frames);      // yr_stepserver.cpp: the step server (RA2_NATIVE_STEP, _REPLAY; lane P50)
    // --run-to=frames --frames=N (lane Y10, as the RA2 game's Main_Loop seam): N frames of a game
    // started from the menus, or loaded (--load-save: the count starts with the loaded game).
    if (frames == ra2port_skirmish_frames()) {
        char detail[16];
        snprintf(detail, sizeof detail, "%d", frames);
        ra2port_progress("frames", detail);
    }
    return over;
}

void yr_native_play_over(void)
{
    ra2_enh_in_play(0);
}

// port/src/user32.cpp's question after a focus change (lane Y11, as native/link/app_hooks.cpp answers
// it for Red Alert 2): is the game's screen redraw mark still set? Yuri's Revenge's mark is the same
// SurfacesRestored (msengine.cpp sets it on WM_ACTIVATEAPP, init.cpp's menu redraw clears it).
// Without this hook the one-game app's Yuri's Revenge engine had a link-closure trap here and
// aborted whenever the app lost focus in the menus (user report 2026-11-17, the Duo's log).
extern bool SurfacesRestored;
extern "C" int ra2port_game_redraw_pending(void)
{
    return SurfacesRestored ? 1 : 0;
}

// The touch app hides the game's own cursor (lane Y11, user report 2026-11-17: a cursor showed on
// taps in Yuri's Revenge; Red Alert 2's hook is native/link/native_touch_cursor.cpp, Scout1249): one
// extra Hide_Mouse whenever the cursor is shown keeps its nesting count below zero, so the game's
// balanced hide/show pairs leave it hidden. Nothing else changes. The host calls it as it pumps events.
#include "xmouse.h"
extern Mouse *MouseCursor;      // gamemd.exe 0x00887640, WinMain's WWMouseClass
static bool cursor_held_hidden = false;
extern "C" int ra2_native_hide_game_cursor(void)
{
    if (!MouseCursor) return 0;
    if (!MouseCursor->Is_Hidden()) {
        MouseCursor->Hide_Mouse();
        cursor_held_hidden = true;
    }
    return 1;
}

// A mouse on a touch host (issue 56): the one extra hide above undone. There is never more than one: it is made only
// while the cursor is shown, so none was outstanding.
extern "C" int ra2_native_show_game_cursor(void)
{
    if (!MouseCursor) return 0;
    if (cursor_held_hidden) MouseCursor->Show_Mouse();
    cursor_held_hidden = false;
    return 1;
}

// Lane A3 (the touch command strip, platform/sdl/host.cpp): large buttons for the sidebar's tabs, Repair, Sell, Power
// and the cameo column's paging, for a phone's small screen (the user's Mi 9: the sidebar's own buttons about 3 mm).
// NOT original code. The host asks for the state each frame it draws and queues a command; the commands run here at the
// frame seam (yr_native_main_loop, after Main_Loop), as the sidebar's own clicks (SidebarClass::AI 0x006A7780) and the
// keyboard commands (init.cpp Set*TabCommandClass, ToggleRepair/ToggleSell) do them. Power has no button or key in the
// original: DisplayClass::Power_Mode_Control(-1), as the modes' own toggles.
// state: [0] active tab (0 buildings, 1 defences, 2 infantry, 3 vehicles), [1] tabs with cameos (bits), [2] tabs lit
// in their flash (bits), [3] repair on, [4] sell on, [5] power on, [6] the column pages up, [7] down, [8] the cameos from
// the first shown (Native touch).
// Native touch (lane A3, platform/sdl/host.cpp layout_native): SidebarClass::Max_Visible keeps to the cameo rows the
// host's panel shows (fixups.json), 0 from the host for the game's own count. NOT original code.
extern "C" __attribute__((weak)) int ra2_enh_cameo_rows_cap(void) { return 0; }
int Yr_Cameo_Rows(int rows)
{
	int cap = ra2_enh_cameo_rows_cap();
	return cap > 0 && cap < rows ? cap : rows;
}
// Native touch (lane A3, platform/sdl/host.cpp native panel): what the host draws itself. o: the radar's place
// (RadX, RadY, RadWidth, RadHeight, game pixels), the money shown, the power output and drain, the player's side
// (0 Allied, 1 Soviet, 2 Yuri), the radar on (1) or not. Returns 0 out of play. NOT original code.
extern "C" int ra2_native_sidebar_info(int * o)
{
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return 0;
	o[0] = Map.RadarRect.X; o[1] = Map.RadarRect.Y; o[2] = Map.RadarRect.Width; o[3] = Map.RadarRect.Height;
	o[4] = PlayerPtr->Available_Money();
	o[5] = PlayerPtr->Power;
	o[6] = PlayerPtr->Drain;
	o[7] = Scen->PlayerSideIndex;
	o[8] = Map.Is_Radar_Active() ? 1 : 0;
	return 1;
}
static int touch_sidebar_queue[8];
static int touch_sidebar_queued = 0;
extern "C" int ra2_native_sidebar_state(int * s)
{
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return 0;
	int tab = Map.ActiveTabIndex;
	s[0] = tab;
	s[1] = s[2] = 0;
	for (int i = 0; i < 4; i++) {
		if (Map.Column[i].BuildableCount > 0) s[1] |= 1 << i;
		if (SidebarClass::TabButtons[i].IsFlashing() && SidebarClass::TabButtons[i].IsFlashOn()) s[2] |= 1 << i;
	}
	s[3] = Map.IsRepairMode;
	s[4] = Map.IsSellMode;
	s[5] = Map.IsPowerMode;
	bool valid = tab >= 0 && tab < 4;
	s[6] = valid && Map.Column[tab].TopIndex > 0;
	s[7] = valid && Map.Column[tab].BuildableCount > Map.Column[tab].TopIndex * 2 + Map.GetVisibleCameoCount();
	s[8] = valid ? Map.Column[tab].BuildableCount - Map.Column[tab].TopIndex * 2 : 0;   // the cameos from the top shown (Native touch)
	return 1;
}
extern "C" void ra2_native_sidebar_command(int command)
{
	if (touch_sidebar_queued < 8) touch_sidebar_queue[touch_sidebar_queued++] = command;
}
static void Yr_Touch_Sidebar_Frame(void)
{
	int n = touch_sidebar_queued;
	touch_sidebar_queued = 0;
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return;
	for (int k = 0; k < n; k++) {
		int command = touch_sidebar_queue[k];
		if (command >= 0 && command < 4) {
			if (Map.Column[command].BuildableCount > 0) Map.SetTab(command);
		} else if (command == 4) {
			Map.Repair_Mode_Control(-1);
		} else if (command == 5) {
			Map.Sell_Mode_Control(-1);
		} else if (command == 6) {
			Map.Power_Mode_Control(-1);
		} else if (command == 7 || command == 8) {
			Map.Page(command == 7, -1);
		} else if (command == 9 || command == 10) {
			Map.Scroll(command == 9, -1);   // Native touch's scroll column: a row, as the mouse wheel over the strip
		} else if (command == 11) {
			// The sidebar's Diplomacy/Briefing button (Native touch's header): as RadarClass::AI takes its input 0x80F2.
			if (Session.Type != GAME_NORMAL && !((Session.Type == GAME_IPX || Session.Type == GAME_INTERNET) && Session.MPGameMode && Session.MPGameMode->vt_entry_08() && Session.MPGameMode->vt_entry_04())) {
				SpecialDialog = SDLG_SPECIAL;
			} else {
				SpecialDialog = SpecialDialogType(9);
			}
		}
		fprintf(stderr, "touch sidebar: command %d (tab %d, repair %d, sell %d, power %d)\n", command, Map.ActiveTabIndex,
			Map.IsRepairMode, Map.IsSellMode, Map.IsPowerMode);
	}
}

// Native touch's tabs (the user: the original's own tab pictures, not drawn lookalikes): frame `frame` of tab `tab`'s
// picture (TAB0n.SHP, the side's own, as the sidebar loaded it) as RGBA (0xAABBGGRR, 0 where it is transparent) through
// the button's own palette (ShapeDrawer: 16-bit RGB565 pixels). Returns 1 with *w x *h written (the shape's whole
// frame), 0 without the picture or room for it. Read from the game's data at run time: nothing of it is in the repo.
extern "C" int ra2_native_tab_art(int tab, int frame, unsigned * rgba, int max, int * w, int * h)
{
	if (tab < 0 || tab > 3) return 0;
	ShapeButtonClass & button = SidebarClass::TabButtons[tab];
	ShapeSet const * shape = button.Get_Shape_Data();
	ConvertClass const * drawer = button.ShapeDrawer;
	if (shape == NULL || drawer == NULL || drawer->Bytes_Per_Pixel() != 2 || frame < 0 || frame >= shape->Get_Count()) return 0;
	int sw = shape->Get_Width(), sh = shape->Get_Height();
	if (sw <= 0 || sh <= 0 || sw * sh > max) return 0;
	memset(rgba, 0, sizeof(unsigned) * sw * sh);
	*w = sw;
	*h = sh;
	Rect r = shape->Get_Rect(frame);
	unsigned char const * data = (unsigned char const *)shape->Get_Data(frame);
	if (data == NULL) return 1;
	auto put = [&](int x, int y, int index) {
		x += r.X;
		y += r.Y;
		if (index == 0 || x < 0 || y < 0 || x >= sw || y >= sh) return;
		unsigned p = (unsigned)drawer->Convert_Pixel(index) & 0xFFFF;
		unsigned red = (p >> 11) & 31, green = (p >> 5) & 63, blue = p & 31;
		rgba[y * sw + x] = 0xFF000000u | ((blue * 255 / 31) << 16) | ((green * 255 / 63) << 8) | (red * 255 / 31);
	};
	if (shape->Is_RLE_Compressed(frame)) {
		// Each row: its length in bytes (2, the length's own included), then pixels; a 0 and a count is a transparent run.
		for (int y = 0; y < r.Height; y++) {
			int length = data[0] | data[1] << 8;
			if (length < 2) break;
			unsigned char const * p = data + 2, * end = data + length;
			for (int x = 0; p < end;) {
				int c = *p++;
				if (c == 0) {
					if (p < end) x += *p++;
				} else {
					put(x++, y, c);
				}
			}
			data += length;
		}
	} else {
		for (int y = 0; y < r.Height; y++)
			for (int x = 0; x < r.Width; x++) put(x, y, data[y * r.Width + x]);
	}
	return 1;
}


// Lane A3 (the touch sidebar, platform/sdl/host.cpp panel layout): where the sidebar's pieces are in the game's
// picture, for the host to show each larger in a panel (each piece is a region of the picture: taps there map back
// to the game's own buttons, so the cameos' clicks, holds and swipes are the game's). r: the tab row's bounds, the
// Repair button, the Sell button (X, Y, Width, Height in game pixels), then the visible cameo slots' buttons
// (SelectButton of the active strip, slot order). Returns the slots written, -1 out of play.
extern "C" int ra2_native_sidebar_layout(int * r, int max_slots)
{
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return -1;
	int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
	for (int i = 0; i < 4; i++) {
		ShapeButtonClass const & b = SidebarClass::TabButtons[i];
		if (b.X < x0) x0 = b.X;
		if (b.Y < y0) y0 = b.Y;
		if (b.X + b.Width > x1) x1 = b.X + b.Width;
		if (b.Y + b.Height > y1) y1 = b.Y + b.Height;
	}
	r[0] = x0; r[1] = y0; r[2] = x1 - x0; r[3] = y1 - y0;
	ShapeButtonClass const * pieces[2] = { &SidebarClass::Repair, &SidebarClass::Power };   // 101 Repair, 102 Sell
	for (int i = 0; i < 2; i++) {
		r[4 + 4 * i] = pieces[i]->X;
		r[5 + 4 * i] = pieces[i]->Y;
		r[6 + 4 * i] = pieces[i]->Width;
		r[7 + 4 * i] = pieces[i]->Height;
	}
	int tab = Map.ActiveTabIndex >= 0 && Map.ActiveTabIndex < 4 ? Map.ActiveTabIndex : 0;
	int n = Map.GetVisibleCameoCount();
	if (n > max_slots) n = max_slots;
	for (int s = 0; s < n; s++) {
		GadgetClass const & b = SidebarClass::StripClass::SelectButton[tab * 60 + s];
		r[12 + 4 * s] = b.X;
		r[13 + 4 * s] = b.Y;
		r[14 + 4 * s] = b.Width;
		r[15 + 4 * s] = b.Height;
	}
	return n;
}

// ra2_native_command: the touch toolbar's commands, as the RA2 hook (ra2/glue/mainloop_native.inc):
// a keyboard command by its unique name (AllCommands, Execute with key 0). On the game's thread; nothing while input is locked (IgnoreInput).
extern "C" int ra2_native_command(const char * name)
{
	if (!name) return 0;
	if (IgnoreInput) return 1;
	if (!strcmp(name, "Unselect")) {      // the touch toolbar's Clear: as a right click with nothing to cancel
		Unselect_All();
		return 1;
	}
	for (int i = 0; i < AllCommands.Count(); ++i) {
		CommandClass const * command = AllCommands[i];
		if (command && !strcmp(command->Get_Unique_Name(), name)) {
			command->Execute(0);
			return 1;
		}
	}
	return 0;
}
