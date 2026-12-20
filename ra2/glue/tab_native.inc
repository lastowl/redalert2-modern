// SPDX-License-Identifier: GPL-3.0-or-later
// ---------------------------------------------------------------------------------------------
// NATIVE (lane P8, branch ports-on-rebuild): appended to the generated tab unit (fixups.json "append").
// NOT original code; never part of an exact build.
//
// The touch host's question (platform/sdl/host.cpp ra2_native_team_button_at; main's native/link/team_button_hook.cpp,
// lane Y15): which command-bar team button (1-3) is under a game pixel, else 0. A hold there sets the team
// (platform/sdl/touch.cpp): the bar's own buttons, TabClass::Get_Button for the Team01..Team03 commands, while the bar is
// open (IsThumbActive).
// ---------------------------------------------------------------------------------------------
#include "session.h"        // Native touch's Diplomacy/Briefing button (RB_Touch_Sidebar_Frame command 11)
#include "multiplayer.h"

extern "C" int ra2_native_team_button_at(int x, int y)
{
	if (!Map.IsThumbActive) return 0;
	int const commands[3] = { TabClass::Team01Command, TabClass::Team02Command, TabClass::Team03Command };
	for (int i = 0; i < 3; i++) {
		if (commands[i] < 0) continue;
		ShapeButtonClass * button = TabClass::Get_Button(commands[i]);
		if (button && button->Is_Enabled() && x >= button->X && x < button->X + button->Width &&
			y >= button->Y && y < button->Y + button->Height) {
			return TabClass::Team_Number(commands[i]);
		}
	}
	return 0;
}

// Lane P108: the touch host's command-bar snap (platform/sdl/host.cpp touch_snap): the rectangles (X, Y, Width,
// Height in game pixels, four ints each) of the bar's buttons a click can reach now: the commands' buttons
// (TabClass::Get_Button) in the gadget list (Show_Buttons puts them there while the bar is open; a greyed one is
// listed too, so a tap beside it is not sent to its neighbour) and the thumb shown (ThumbOpenButton on the open bar,
// ThumbClosedButton on the closed one). Returns how many were written (at most max).
static bool Tab_In_Gadget_List(GadgetClass const * gadget)
{
	for (GadgetClass * g = GScreenClass::Buttons; g != NULL; g = (GadgetClass *)g->Get_Next()) {
		if (g == gadget) return true;
	}
	return false;
}
extern "C" int ra2_native_command_bar_buttons(int * rects, int max)
{
	ShapeButtonClass * found[TabClass::COMMAND_COUNT + 1];
	int count = 0;
	if (Map.IsThumbActive) {
		for (int command = 0; command < TabClass::COMMAND_COUNT; command++) {
			ShapeButtonClass * button = TabClass::Get_Button(command);
			bool twice = false;
			for (int k = 0; k < count; k++) twice = twice || found[k] == button;
			if (button != NULL && !twice && Tab_In_Gadget_List(button)) found[count++] = button;
		}
	}
	ShapeButtonClass * thumb = Map.IsThumbActive ? &TabClass::ThumbOpenButton : &TabClass::ThumbClosedButton;
	if (Tab_In_Gadget_List(thumb)) found[count++] = thumb;
	int n = 0;
	for (; n < count && n < max; n++) {
		rects[4 * n + 0] = found[n]->X;
		rects[4 * n + 1] = found[n]->Y;
		rects[4 * n + 2] = found[n]->Width;
		rects[4 * n + 3] = found[n]->Height;
	}
	return n;
}

// Lane A3 (the touch command strip, platform/sdl/host.cpp; Yuri's Revenge's twin in yr/glue/yr_app_hooks.cpp): large
// buttons for the sidebar's tabs, Repair, Sell, Power and the cameo column's paging on a phone. NOT original code. The
// host reads the state and queues commands; they run at the frame seam (glue/mainloop_native.inc RB_Main_Loop_Seam), as
// the sidebar's own clicks (SidebarClass::AI 0x0067DC90) and the keyboard commands do them. Power has no button or key
// in the original: DisplayClass::Power_Mode_Control(-1).
// state: [0] active tab, [1] tabs with cameos (bits), [2] tabs lit in their flash (bits), [3] repair on, [4] sell on,
// [5] power on, [6] the column pages up, [7] down, [8] the cameos in the column from the first shown.
// Native touch (lane A3, platform/sdl/host.cpp layout_native): SidebarClass::Max_Visible keeps to the cameo rows the
// host's panel shows (fixups.json), 0 from the host for the game's own count. NOT original code.
extern "C" __attribute__((weak)) int ra2_enh_cameo_rows_cap(void) { return 0; }
int RB_Cameo_Rows(int rows)
{
	int cap = ra2_enh_cameo_rows_cap();
	return cap > 0 && cap < rows ? cap : rows;
}
#include "house.h"
#include "shapebtn.h"
#include "shapeset.h"
#include "convert.h"
#include <string.h>
void RB_Radar_Rect(int * r)
{
	r[0] = Map.RadarRect.X; r[1] = Map.RadarRect.Y; r[2] = Map.RadarRect.Width; r[3] = Map.RadarRect.Height;
}
// Native touch (lane A3, platform/sdl/host.cpp native panel): what the host draws itself. o: the radar's place
// (RadX, RadY, RadWidth, RadHeight, game pixels), the money shown, the power output and drain, the player's side
// (0 Allied, 1 Soviet, 2 Yuri), the radar on (1) or not. Returns 0 out of play. NOT original code.
extern "C" int ra2_native_sidebar_info(int * o)
{
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return 0;
	RB_Radar_Rect(o);
	o[4] = PlayerPtr->Available_Money();
	o[5] = PlayerPtr->Power;
	o[6] = PlayerPtr->Drain;
	o[7] = (Scen->IsGDI ? 0 : 1);
	o[8] = Map.Is_Radar_Active() ? 1 : 0;
	return 1;
}
static int rb_touch_sidebar_queue[8];
static int rb_touch_sidebar_queued = 0;
extern "C" int ra2_native_sidebar_state(int * s)
{
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return 0;
	int tab = Map.ActiveTabIndex;
	s[0] = tab;
	s[1] = s[2] = 0;
	for (int i = 0; i < 4; i++) {
		if (Map.Column[i].BuildableCount > 0) s[1] |= 1 << i;
		if (SidebarClass::TabButton[i].Is_Flashing() && SidebarClass::TabButton[i].Is_Flash_On()) s[2] |= 1 << i;
	}
	s[3] = Map.IsRepairMode;
	s[4] = Map.IsSellMode;
	s[5] = Map.IsPowerMode;
	bool valid = tab >= 0 && tab < 4;
	s[6] = valid && Map.Column[tab].TopIndex > 0;
	s[7] = valid && Map.Column[tab].BuildableCount > Map.Column[tab].TopIndex * 2 + Map.Get_Doubled_Row_Count();
	s[8] = valid ? Map.Column[tab].BuildableCount - Map.Column[tab].TopIndex * 2 : 0;   // the cameos from the top shown (Native touch)
	return 1;
}
extern "C" void ra2_native_sidebar_command(int command)
{
	if (rb_touch_sidebar_queued < 8) rb_touch_sidebar_queue[rb_touch_sidebar_queued++] = command;
}
void RB_Touch_Sidebar_Frame(void)
{
	int n = rb_touch_sidebar_queued;
	rb_touch_sidebar_queued = 0;
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return;
	for (int k = 0; k < n; k++) {
		int command = rb_touch_sidebar_queue[k];
		if (command >= 0 && command < 4) {
			if (Map.Column[command].BuildableCount > 0) Map.Select_Tab(command);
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
	ShapeButtonClass & button = SidebarClass::TabButton[tab];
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


// Lane A3 (the touch sidebar, platform/sdl/host.cpp panel layout; Yuri's Revenge's twin in yr/glue/yr_app_hooks.cpp):
// the tab row's bounds, the Repair button, the Sell button, then the visible cameo slots' buttons, in game pixels.
// Returns the slots written, -1 out of play.
extern "C" int ra2_native_sidebar_layout(int * r, int max_slots)
{
	if (PlayerPtr == NULL || !Map.IsSidebarActive) return -1;
	int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
	for (int i = 0; i < 4; i++) {
		ShapeButtonClass const & b = SidebarClass::TabButton[i];
		if (b.X < x0) x0 = b.X;
		if (b.Y < y0) y0 = b.Y;
		if (b.X + b.Width > x1) x1 = b.X + b.Width;
		if (b.Y + b.Height > y1) y1 = b.Y + b.Height;
	}
	r[0] = x0; r[1] = y0; r[2] = x1 - x0; r[3] = y1 - y0;
	ShapeButtonClass const * pieces[2] = { &SidebarClass::Upgrade, &SidebarClass::Repair };   // 101 Repair, 102 Sell
	for (int i = 0; i < 2; i++) {
		r[4 + 4 * i] = pieces[i]->X;
		r[5 + 4 * i] = pieces[i]->Y;
		r[6 + 4 * i] = pieces[i]->Width;
		r[7 + 4 * i] = pieces[i]->Height;
	}
	int tab = Map.ActiveTabIndex >= 0 && Map.ActiveTabIndex < 4 ? Map.ActiveTabIndex : 0;
	int n = Map.Get_Doubled_Row_Count();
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
