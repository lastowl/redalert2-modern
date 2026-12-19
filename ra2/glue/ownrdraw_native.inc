// SPDX-License-Identifier: GPL-3.0-or-later
// ---------------------------------------------------------------------------------------------
// NATIVE (lane P8, branch ports-on-rebuild): appended to the generated ownrdraw unit (fixups.json "append").
// NOT original code; never part of an exact build.
//
// The touch app's on-screen keyboard (main's native/link/native_text_entry.cpp, lane C14): the host raises the keyboard
// while text can be typed: a Win32 edit control has the focus (port/src/user32.cpp), or Westwood's "NewEdit" control
// (New_Edit_Proc, RA2 0x005F22A0: the skirmish and lobby player-name fields), asked here by its window class.
// ---------------------------------------------------------------------------------------------
// Lane P13: the rebuild's player-name fields are the dialog's Edit hidden and replaced by a ListBox whose GWL_USERDATA
// holds {"NewEdit", style} (Subclass's Edit branch, fixups.json's pointer-sized row; as Yuri's Revenge's, yr_app_hooks.cpp),
// so the focus is also such a list box (one-game-ios-sim-menus: "the player name field did not raise the keyboard").
extern "C" intptr_t ra2port_get_window_ptr(const volatile void *window, int index);   // port/src/user32.cpp
extern "C" int ra2_native_new_edit_focused(void)
{
	HWND focus = GetFocus();
	if (!focus || !IsWindowVisible(focus)) return 0;
	char name[32];
	if (!GetClassNameA(focus, name, sizeof(name))) return 0;
	if (strcmp(name, "NewEdit") == 0) return 1;
	if (strcmp(name, "ListBox") != 0) return 0;
	intptr_t const *link = (intptr_t const *)ra2port_get_window_ptr(focus, -21);   // GWL_USERDATA
	return link && link[0] && strcmp((char const *)link[0], "NewEdit") == 0;
}

// ---------------------------------------------------------------------------------------------
// Mac widescreen (main's native/link/native_widescreen.cpp, lane Y8, user report 2026-11-16; not original behaviour): the
// shell's idle step (Title_Screen_Restore, every menu loop's; fixups.json) first asks the host whether the window's aspect
// wants another game mode (host.cpp ra2_host_widescreen_target; off unless the host turns widescreen on: the Mac app,
// RA2_NATIVE_WIDESCREEN=1 in tests) and changes it as the Options dialog does (Change_Display_Mode). The statics' movies
// (the main menu's animated backdrop) draw on the surfaces the change makes again, so they are stopped first and started
// again after (main's Native_Static_Movies_Stop/Restart): each static's movie name is recorded when it starts (the static's
// WM_USER+228, fixups.json) and dropped when it stops or the static is destroyed (the port has no IsWindow).
// ---------------------------------------------------------------------------------------------
#include "options.h"
extern "C" int ra2_host_widescreen_target(int width, int height, int * w, int * h);
bool Change_Display_Mode(int width, int height);   // mainopt.cpp

namespace {
struct RB_Static_Movie { HWND window; char name[64]; };
RB_Static_Movie rb_static_movies[16];
}

void RB_Static_Movie_Name(HWND window, char const * name)
{
	int free_slot = -1;
	for (int i = 0; i < 16; i++) {
		if (rb_static_movies[i].window == window) {
			if (name == NULL) { rb_static_movies[i].window = NULL; return; }
			snprintf(rb_static_movies[i].name, sizeof(rb_static_movies[i].name), "%s", name);
			return;
		}
		if (free_slot < 0 && rb_static_movies[i].window == NULL) free_slot = i;
	}
	if (name == NULL || free_slot < 0) return;
	rb_static_movies[free_slot].window = window;
	snprintf(rb_static_movies[free_slot].name, sizeof(rb_static_movies[free_slot].name), "%s", name);
}

// Lane P99 (user report 2026-12-03: after Set Game Resolution the Options screen drew over the old mode's layout): the
// mode prompt (Mode_Prompt_Dialog) and the trial's "keep this mode?" (Test_Display_Mode_Dialog) both run the shell's idle
// step with IDD_OPT_CONFIRM_MODE on top. A change here then (the trial's 4:3 mode widened to the window's aspect) left
// the Options dialog's own steps after the trial on stale numbers: Options.ScreenWidth/Height and
// Relayout_Interface_Art(TempOptions...) were the trial's mode, not the screen's, and a cancelled trial "restored" the
// widened mode. No change while a trial's dialog is on top; the next idle step after it (the Options dialog's own)
// makes it with every dialog laid out again by Change_Display_Mode. The host now lists the modes at the window's aspect
// (host.cpp update_widescreen_modes), so a picked mode is normally kept as it is.
static int const RB_CONFIRM_MODE_DIALOG = 217;   // IDD_OPT_CONFIRM_MODE (language.h)

// Lane P102 (a player's report after 0.1.2: no zooming out below 1x). Zoom gestures' render scale (glue/zoom_native.inc
// RB_Render_Size: the screen twice the window's in its map column, what lets the map zoom out to 0.5x) was taken only
// where a mode is set: at the start and at Set Game Resolution. Two faults followed. (1) Trackpad and wheel zoom turned
// on in the Enhancements page took effect only at the app's next start, so the gestures zoomed in but stopped at 1x
// going out. (2) With it on and the Mac's widescreen, this check compared the scaled screen (1880x1504 for 1024x768)
// with the window's mode, asked for a widened mode and Change_Display_Mode scaled that again: the menus changed mode
// at every idle step, for ever. The check now works on the mode's own size (the scaled screen's map column and
// height less the command bar divided by the scale, as RB_Dialog_Screen does; the host keeps the lines unscaled too,
// host.cpp present_now), and a render scale that no longer matches the setting is put right here, in the menus, by
// setting the same mode again (Change_Display_Mode takes the scale).
extern "C" int ra2_enh_render_scale(void);
extern "C" int ra2_enh_zoom_gestures(void);
extern "C" int ra2_enh_render_scale_on(void);   // platform/sdl/enhancements.cpp
bool ra2_enh_game_in_play();   // platform/sdl/enhancements.cpp: a game frame ran since the scenario started

void RB_Widescreen_Check(void)
{
	int w = 0, h = 0;
	if (WS_Top_Window_ID() == RB_CONFIRM_MODE_DIALOG) return;
	int scale = ra2_enh_render_scale();
	int cur_w = VideoModeWidth, cur_h = VideoModeHeight;
	if (scale > 1) {
		cur_w = (cur_w - 168) / scale + 168;
		cur_h = (cur_h - 32) / scale + 32;
	}
	if (ra2_host_widescreen_target(cur_w, cur_h, &w, &h)) {
		fprintf(stderr, "widescreen: %dx%d -> %dx%d for the window\n", cur_w, cur_h, w, h);
	} else {
		if (ra2_enh_game_in_play() || cur_w <= 0 || cur_h <= 0) return;
		int wanted = ra2_enh_render_scale_on() && cur_w >= 800 && cur_h >= 600 ? 2 : 1;
		if (wanted == scale) return;
		w = cur_w;
		h = cur_h;
		fprintf(stderr, "zoom: render scale %d -> %d for Zoom gestures: the mode %dx%d set again\n", scale, wanted, w, h);
	}
	RB_Static_Movie playing[16];
	int count = 0;
	for (int i = 0; i < 16; i++) {
		if (rb_static_movies[i].window != NULL) playing[count++] = rb_static_movies[i];
	}
	for (int k = 0; k < count; k++) SendMessage(playing[k].window, WM_USER + 226, 0, 0);
	bool changed = Change_Display_Mode(w, h);
	for (int j = 0; j < count; j++) SendMessage(playing[j].window, WM_USER + 228, 0, (LPARAM)playing[j].name);
	if (!changed) {
		fprintf(stderr, "widescreen: Change_Display_Mode %dx%d failed\n", w, h);
		return;
	}
	LogicalSurface = HiddenSurface;
	Options.ScreenWidth = w;
	Options.ScreenHeight = h;
	if ((w != 640 && w != 800 && w != 1024) || h > 768) Options.AllowHiResModes = true;
}
