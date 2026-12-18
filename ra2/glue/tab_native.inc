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
