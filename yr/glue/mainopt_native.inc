// SPDX-License-Identifier: GPL-3.0-or-later
// ---------------------------------------------------------------------------------------------
// NON-EXACT NATIVE DRAFT (lane Y8): the shell Options dialog's procedure (template 0xD5), gamemd.exe
// 0x0055FDB0, unmatched in the YR tree (a link-closure trap: the main menu's Options crashed).
// Written from gamemd.exe's code with the RA2 twin's behaviour row as the text (native/link/
// behaviour_m22_options.cpp, Main_Options_Proc 0x00542590): the same controls and messages; YR's
// resolution box sets the mode without RA2's test dialog. Behaviour code for the native build;
// never part of an exact build. NATIVE: the Enhancements button (id 0x7F80, appended to the
// template by the port, port/src/native_dialogs.cpp) opens the Enhancements page below.
// ---------------------------------------------------------------------------------------------
#include "winfix.h"
#include "misc.h"

extern HWND DAT_00B73550;                                // the main window (ownrdraw.cpp)
int FUN_00407000(void);                                  // wpaudio: a sound device is available
void Yr_Run_Enhancements(HWND options);                  // below (NATIVE)
void Yr_Enhancements_Button_Text(HWND options);
bool WS_Save_Dialog_Values(HWND dialog);                 // 0x00608070: a dialog's buttons slide out (ownrdraw.cpp)
bool __fastcall RunOpenAnimationIfNeeded(HWND dialog);   // 0x00608260: and slide in

static int *Options_Modes = NULL;                        // 0x00ABCF58: EnumDisplayModes' width/height pairs
static bool Options_Ready = false;                       // 0x00ABCF54: the sliders are set up
static int Options_Initial_Mode = -1;                    // 0x0082A27C: the box's first selection
static char const * const Options_Detail_Names[3] = {"TXT_LOW", "TXT_MEDIUM", "TXT_HIGH"};     // 0x0082A248
static char const * const Options_Difficulty_Names[3] = {"TXT_EASY", "TXT_NORMAL", "TXT_HARD"};   // 0x0082A254
static char const * const Options_Scroll_Names[7] = {"TXT_SLOWEST", "TXT_SLOWER", "TXT_SLOW", "TXT_MEDIUM",
	"TXT_FAST", "TXT_FASTER", "TXT_FASTEST"};                                                  // 0x0082A260

// ---------------------------------------------------------------------------------------------
// NATIVE ADDITION (lane Y8; not in the original game): the Enhancements page in Yuri's Revenge,
// RA2's native/link/native_enhancements.cpp (lane C3, C7) on the YR tree's dialog code. The port
// gives the page's template under the Options dialog's id while it is created (ra2port_native_page),
// so the game's own dialog code draws it with the Options look; the rows and what they change are
// the host's (platform/sdl/enhancements.cpp, ra2_enh_*). Rows whose code is RA2's only (Game
// interface size, Map zoom, Zoom gestures, HD vehicles: yr/README.md, lane Y8) are left off
// the page (the presets still set them in the shared settings; Yuri's Revenge does not read them).
// ---------------------------------------------------------------------------------------------
extern "C" void ra2port_native_page(int on);          // port/src/native_dialogs.cpp
extern "C" void ra2port_native_page_rows(int rows);   // the same: the rows the template holds
extern "C" int ra2_enh_rows(void);
extern "C" const char *ra2_enh_label(int);
extern "C" const char *ra2_enh_help(int);
extern "C" int ra2_enh_automatic(int);
extern "C" int ra2_enh_value_count(int);
extern "C" const char *ra2_enh_value_name(int, int);
extern "C" int ra2_enh_value_index(int);
extern "C" void ra2_enh_set_value(int, int);
extern "C" const char *ra2_enh_preset(void);
extern "C" void ra2_enh_begin(void);
extern "C" void ra2_enh_set_preset(int);
extern "C" void ra2_enh_accept(void);
// The Mod settings page (lane C16): the same dialog made again with its own rows (ra2_enh_take_reopen, ra2_enh_poll),
// its title, heading and middle buttons the host's; after an accept that restarts the game from the main menu the
// Options dialog closes too (ra2_enh_take_close_options).
extern "C" int ra2_enh_take_reopen(void);
extern "C" int ra2_enh_poll(void);
extern "C" int ra2_enh_take_close_options(void);
extern "C" const char *ra2_enh_title(void);
extern "C" const char *ra2_enh_heading(void);
extern "C" const char *ra2_enh_button_label(int);
extern "C" void ra2_enh_button(int);
extern "C" int ra2_enh_ok(void);
extern "C" int ra2_enh_cancel(void);
extern "C" int ra2_enh_test_open_options(void);

namespace {
const int kEnhRows = 16;            // rows the template can have (port/src/native_dialogs.cpp: eleven, more on a touch host)
const int kEnhLabel = 0x7F20, kEnhDropdown = 0x7F10, kEnhPresetText = 0x7F40;
const int kEnhOriginal = 0x7F00, kEnhEnhanced = 0x7F01, kEnhOk = 0x7F02, kEnhCancel = 0x7F03;
const int kEnhBalanced = 0x7F04;   // the preset between Original and Enhanced (port/src/native_dialogs.cpp)
const int kEnhHint = 0x695, kEnhTitle = 0x694, kEnhHeading = 0x7F7E, kEnhRowHelp = 0x7F70;
int enh_hint_row = -1;            // a shown row (index into enh_shown), -1: the page

// The host's rows this game shows (indices into ra2_enh_*): every row (lane N18 shared Map zoom and the
// zoom row, lane N19 Game interface size and HD vehicles: glue/yr_map_zoom.cpp, yr_interface_size.cpp,
// yr_hd_vehicles.cpp; until then Yuri's Revenge left Red Alert 2's only rows off).
int enh_shown[32];
int enh_count = 0;
void Enh_Pick_Rows()
{
	enh_count = 0;
	for (int i = 0; i < ra2_enh_rows() && enh_count < kEnhRows; ++i) enh_shown[enh_count++] = i;
}

void Enh_Set_Wide(HWND dialog, int id, wchar_t const *text)
{
	HWND control = GetDlgItem(dialog, id);
	if (control) SendMessageA(control, 0x4B2, 0, (LPARAM)text);
}
void Enh_Set_Text(HWND dialog, int id, char const *text)
{
	wchar_t wide[256];
	int n = 0;
	for (; text && text[n] && n < 255; ++n) wide[n] = (unsigned char)text[n];
	wide[n] = 0;
	Enh_Set_Wide(dialog, id, wide);
}
void Enh_Fill(HWND dialog)
{
	for (int i = 0; i < enh_count; ++i) {
		HWND combo = GetDlgItem(dialog, kEnhDropdown + i);
		if (!combo) continue;
		int row = enh_shown[i];
		for (int k = 0; k < ra2_enh_value_count(row); ++k) SendMessageA(combo, 0x4BC, 0, (LPARAM)ra2_enh_value_name(row, k));
		EnableWindow(combo, !ra2_enh_automatic(row));
	}
}
void Enh_Refresh(HWND dialog)
{
	for (int i = 0; i < kEnhRows; ++i) {
		if (i >= enh_count) {
			ShowWindow(GetDlgItem(dialog, kEnhLabel + i), SW_HIDE);
			ShowWindow(GetDlgItem(dialog, kEnhDropdown + i), SW_HIDE);
			continue;
		}
		Enh_Set_Text(dialog, kEnhLabel + i, ra2_enh_label(enh_shown[i]));
		HWND combo = GetDlgItem(dialog, kEnhDropdown + i);
		if (combo) SendMessageA(combo, CB_SETCURSEL, ra2_enh_value_index(enh_shown[i]), 0);
	}
	Enh_Set_Text(dialog, kEnhPresetText, ra2_enh_preset());
	Enh_Set_Text(dialog, kEnhHint, ra2_enh_help(-1));
	Enh_Set_Text(dialog, kEnhRowHelp, enh_hint_row >= 0 ? ra2_enh_help(enh_shown[enh_hint_row]) : "");
}
BOOL CALLBACK Yr_Enhancements_Proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	int handled = UI::StandardWndProc(window, message, wparam, lparam);
	if (handled) return handled;
	int *result = (int *)ra2port_get_dialog_user(window);
	switch (message) {
		case 0x497:
			Enh_Set_Text(window, kEnhTitle, ra2_enh_title());
			Enh_Set_Text(window, kEnhHeading, ra2_enh_heading());
			Enh_Set_Wide(window, kEnhOk, StringTable::LoadString("GUI:Ok", NULL, __FILE__, __LINE__));
			Enh_Set_Wide(window, kEnhCancel, StringTable::LoadString("GUI:Cancel", NULL, __FILE__, __LINE__));
			Enh_Set_Text(window, kEnhOriginal, ra2_enh_button_label(0));   // Original, Balanced, Enhanced (the Mod settings page: its Adds)
			Enh_Set_Text(window, kEnhBalanced, ra2_enh_button_label(1));
			Enh_Set_Text(window, kEnhEnhanced, ra2_enh_button_label(2));
			if (!*ra2_enh_button_label(0)) ShowWindow(GetDlgItem(window, kEnhOriginal), SW_HIDE);
			if (!*ra2_enh_button_label(1)) ShowWindow(GetDlgItem(window, kEnhBalanced), SW_HIDE);
			if (!*ra2_enh_button_label(2)) ShowWindow(GetDlgItem(window, kEnhEnhanced), SW_HIDE);
			Enh_Fill(window);
			Enh_Refresh(window);
			return 0;
		case WM_COMMAND: {
			int id = wparam & 0xFFFF;
			int code = (int)(wparam >> 16);
			if (id >= kEnhDropdown && id < kEnhDropdown + enh_count) {
				if (code != CBN_SELCHANGE) return 0;
				enh_hint_row = id - kEnhDropdown;
				ra2_enh_set_value(enh_shown[enh_hint_row], (int)SendMessageA(GetDlgItem(window, id), CB_GETCURSEL, 0, 0));
				if (ra2_enh_take_reopen()) { if (result) *result = 2; }
				else Enh_Refresh(window);
				return 0;
			}
			if (code != 0) return 0;
			if (id == kEnhOriginal || id == kEnhBalanced || id == kEnhEnhanced) {
				ra2_enh_button(id == kEnhEnhanced ? 2 : id == kEnhBalanced ? 1 : 0);   // the column's order
				enh_hint_row = -1;
				if (ra2_enh_take_reopen()) { if (result) *result = 2; }
				else Enh_Refresh(window);
			} else if (id == kEnhOk) {
				if (result) *result = ra2_enh_ok() ? 1 : 2;
			} else if (id == kEnhCancel) {
				if (result) *result = ra2_enh_cancel() ? 0 : 2;
			}
			return 0;
		}
	}
	return 0;
}
}  // namespace

// Runs the page over the Options dialog, as the Options dialog's runner runs its own pages:
// created, shown, the shell's idle steps until Ok or Cancel, closed. Around it the Options dialog's
// buttons slide out and back in, as RA2's page does (link/native_enhancements.cpp; lane N18, user
// report 2026-11-19: YR's page appeared with the Options column still in place): the original's own
// in-place transition, the Choose Map dialog's Create Random Map button (netshare_native.inc 0x583):
// the slide out (0x00608070, the pinned tree's WS_Save_Dialog_Values; GUIMoveOutSound) and the
// dialog hidden, then shown again, its next paint sliding its column in (RunOpenAnimationIfNeeded).
void Yr_Run_Enhancements(HWND options)
{
	int result = -1;
	enh_hint_row = -1;
	ra2_enh_begin();
	Enh_Pick_Rows();
	if (options) {
		bool slid = WS_Save_Dialog_Values(options);
		fprintf(stderr, "enhancements: the Options column %s\n", slid ? "slid out" : "did not slide out");
		ShowWindow(options, SW_HIDE);
	}
	// result 2: the page's rows changed (the Mod settings page opened or closed, another mod, an Add done): the
	// page is made again with them.
	do {
		result = -1;
		Enh_Pick_Rows();
		ra2port_native_page_rows(enh_count);
		ra2port_native_page(1);
		HWND dialog = UI::BeginDialog(0xD5, (DLGPROC)Yr_Enhancements_Proc, 0);
		ra2port_native_page(0);
		if (!dialog) {
			if (options) ShowWindow(options, SW_SHOW);
			return;
		}
		ra2port_set_dialog_user(dialog, &result);
		OwnerDraw::Display_Dialog(dialog);
		while (result < 0) {
			if (UI::Updated() == true) break;
			Title_Screen_Restore();
			int poll = ra2_enh_poll();     // an Add finished meanwhile (iOS: the Files picker); a test's Ok
			if (poll) result = poll;
		}
		UI::EndDialog(dialog);
		if (result == 2) enh_hint_row = -1;
	} while (result == 2);
	if (options) {
		RunOpenAnimationIfNeeded(options);
		ShowWindow(options, SW_SHOW);
		InvalidateRect(options, NULL, FALSE);
		// The game starts again from the main menu for the mod chosen: the Options dialog's Back (0x686).
		if (result == 1 && ra2_enh_take_close_options()) PostMessageA(options, WM_COMMAND, 0x686, 0);
	}
	fprintf(stderr, "enhancements: page closed (%s)\n", result == 1 ? "accept" : "cancel");
}

void Yr_Enhancements_Button_Text(HWND options)
{
	Enh_Set_Text(options, 0x7F80, "Enhancements");
	// Tests (RA2_NATIVE_TEST_OPEN_MODS): the Options dialog's Enhancements button pressed once, the Mod settings page next.
	if (ra2_enh_test_open_options()) PostMessageA(options, WM_COMMAND, 0x7F80, 0);
}
