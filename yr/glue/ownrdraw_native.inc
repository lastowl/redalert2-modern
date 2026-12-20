// SPDX-License-Identifier: GPL-3.0-or-later

// ---------------------------------------------------------------------------------------------
// NON-EXACT NATIVE DRAFTS (lane Y3), appended to the owner-draw unit. Behaviour code for the
// native build; never part of an exact build.
// ---------------------------------------------------------------------------------------------

namespace OwnerDraw {
BOOL CALLBACK InitCompactDialogControlsProc(HWND window, LPARAM lparam);
BOOL CALLBACK ClassifyLayoutBand(HWND window, LPARAM lparam);
BOOL CALLBACK SendTransitionCompleteToCustomTextChildProc(HWND window, LPARAM lparam);
bool __fastcall TrySetDialogLayoutBand1(HWND dialog);
bool __fastcall TrySetDialogLayoutBand2(HWND dialog);
void __fastcall UpdateControlPosition(HWND dialog, LPARAM lparam);
}
void __fastcall Remove_Modeless_Dialog(HWND window);
WideWstring FUN_00603FC0(HWND window, HWND control, WORD low, WORD high);
WideWstring FUN_00603F60(HWND window, HWND control);
WideWstring FUN_00604060(HWND window, HWND control);
namespace OwnerDraw { extern HWND CurrentDialogHwnd; }
namespace Unsorted { extern int WSDialogCount; }

// UI::StandardWndProc, YR 0x00622B50 (1,482 bytes, unmatched in ra2-decomp): the dialog procedure
// every owner-drawn dialog procedure calls first. From gamemd.exe's code (its RA2 counterpart is
// the default dialog procedure 0x005FFB00, native/drafts/005ffb00.cpp): WM_DESTROY drops the
// modeless record and the dialog count and gives the focus back to the main window; WM_PAINT
// paints through OwnerDraw::Paint unless the record skips drawing (+0xBC), then plays a pending
// campaign-menu transition (+0xBE); WM_NCHITTEST feeds the tooltip control (0x695) the text of
// the child under the cursor (0x4E8/0x4E9 requests, else the control's label); WM_DRAWITEM,
// WM_ERASEBKGND, the WM_CTLCOLOR* brushes, 0x497 and 0x4EC as gamemd.exe handles them;
// WM_INITDIALOG prepares, scales, lays out and centres the dialog. The x86 jump table on
// message - 2 (0x006230DC/0x006230F0) is the switch below.
namespace UI {
}

// (OwnerDraw::DefaultHandler, YR 0x00610CA0, lane Y3's draft from TibSun's CtrlProc and gamemd.exe, retired by
// lane P90: matched upstream at 5d9f1c00. Its two native changes are yr/fixups.json rows on upstream's text.)
// NATIVE (lane P64): upstream ac45ee9e names every WinData field (src/ownrdraw.cpp); the drafts'
// raw 32-bit offsets are those fields, here by name (natively the pointers before them are 8 bytes).
static inline void *Yr_WinData_Field(OwnerDraw::WinData *d, int off)
{
	switch (off) {
	case 0x70: return &d->StaticDrawMode;
	case 0x7C: return &d->StaticOwnsShape;
	case 0x80: return &d->StaticTextRevealCount;
	case 0x84: return &d->StaticTextRevealDelay;
	case 0x88: return &d->StaticTextRevealStep;
	case 0x8C: return &d->StaticColorAdjust;
	case 0x90: return &d->StaticSoundIndex;
	case 0x94: return &d->StaticFrameCount;
	case 0x98: return &d->StaticCurrentFrame;
	case 0x9C: return &d->StaticLastFrameTick;
	case 0xA0: return &d->StaticFrameDelayMs;
	case 0xA8: return &d->StaticAnimationRunning;
	case 0xC4: return &d->ButtonTimerActive;
	case 0xC5: return &d->ButtonAlternateFrame;
	case 0xC8: return &d->alpha;
	case 0xCC: return &d->UseItemColorOverrides;
	case 0xCD: return &d->disabled;
	case 0xD0: return &d->ComboBoxMaxVisibleDropItems;
	case 0xD5: return &d->HasTopPanelAnimation;
	case 0xD6: return &d->HasButtonAnimation;
	case 0xD7: return &d->HasMainScreenAnimation;
	case 0x110: return &d->ComboBox.itemColors[0];
	case 0x1E8: return &d->font;
	case 0x1EC: return &d->bkMode;
	case 0x1F0: return &d->bkColor;
	case 0x1F4: return &d->textColor;
	case 0x1FC: return &d->animState;
	}
	fprintf(stderr, "yr-native: WinData offset 0x%X has no field\n", off);
	abort();
}

// OwnerDraw::OwnerDrawButtonHandler, YR 0x00612B70 (3,168 bytes, unmatched in ra2-decomp; RA2
// counterpart 0x005F0320): the push button. From gamemd.exe's code with the tree's matched sibling
// AutoRadioButtonHandler (0x00616980, the same three-piece PCX art, TibSun's ButtonCtrlProc) for
// its kind-0 paint. The button's kind (+0xB0, Dialog.LayoutBand, which ClassifyLayoutBand sets)
// picks the art: kinds 1-3 draw a frame of the small-button, side-button or close-button shape
// through its drawer (kind 1 frames 2 / 3 lit / 4 pressed, kinds 2-3 frames 0 / 2 lit / 1 pressed);
// kind 0 the image (+0x14, pressed +0x18) or the b?e_li/mi/ri PCX pieces with the click sound.
// A disabled shape button's text takes the side's colour (txtlabel2.cpp's RGBs, through the
// hicolor format). Message 0x4DC flashes the button (+0xC4) by a one-second timer toggling the
// lit flag (+0xC5); a press plays GUIMainButtonSound. The button state is +0xE8.
#define YR_REC_FLASH(data) ((data)->ButtonTimerActive)
#define YR_REC_LIT(data) ((data)->ButtonAlternateFrame)
namespace OwnerDraw {
ConvertClass * GetSmallButtonAnimConvert(void);
ConvertClass * GetSideButtonConvert(void);
extern SHPStruct *SmallButtonAnimShape;
extern SHPStruct *SideButtonShape;
extern SHPStruct *CloseButtonShape;
extern int PrimaryTextColor;
int __fastcall DrawWideText(Surface * surface, wchar_t const * text, LTRBStruct * rect, BitFont * font, unsigned color, int style, int p5, int p6, int p7, int p8);
}
ConvertClass * __fastcall FUN_0072B050(void);
Point2D __fastcall FUN_0072A9C0(Rect const * rect);
void __fastcall FUN_00621B80(Rect * rect, Surface * surface, unsigned short color, int alpha);
extern RGBClass DAT_00B0F9FC;
extern RGBClass DAT_00B0FB14;
extern RGBClass DAT_00B0FB19;
extern RGBClass DAT_00B0FA94;

// OwnerDraw::StaticHandler, YR 0x006153E0 (4,032 bytes, unmatched in ra2-decomp; RA2 counterpart
// 0x005F2B50, whose behaviour rewrite in native/link/behaviour_m14_ownerdraw.cpp follows its
// decompile): the label/picture control. From gamemd.exe's code: the record's kind (+0x70):
// 0 text, 1 typed text (characters shown +0x80, step +0x88, period +0x84, typing sound +0x90),
// 2 a picture (+0x14, centred, magenta transparent), 3 a shape frame, 4 an animated shape (shape
// +0x78 through drawer +0x74, frame +0x98 of +0x94; 0x4D3 starts it at Control_Volume's period,
// 0x4D4 stops it, 0x4D5/0x4D6 set/get the frame, 0x4D7 names the window told of each frame);
// kinds 2-4 wait +0xA0 ms from +0x9C. The first paint saves the background under the control
// (+0x10); 0x4B1 sets a fill colour (+0xB4/+0xB8); 0x498 the text colour (+0xEC). Movies: 0x4E4
// by name, 0x4DF by Movies index, a MovieHandle (+0x58) on the background surface advanced by
// timer 0x65 every 34 ms; 0x4E3 loops it, 0x4E0/0x4E1 pause/resume, 0x4E2 stops, 0x4F0 blits.
// NATIVE: the record's pointer fields in this range (+0x58, +0x60, +0x74, +0x78, +0xA4) are
// pointer-sized, kept by window in a side table as the RA2 tree's rewrite does; the other fields
// are reached at their 32-bit offsets through the record's Dialog view (YR_REC).
#include "movies.h"
#include "shapeset.h"
void FUN_004068E0(char const *format, ...);
#define YR_REC(type, data, off) (*(type *)Yr_WinData_Field((data), (off)))
namespace OwnerDraw { extern int DisabledTextColor; }
int Control_Volume(HWND dialog, HWND control);
MovieHandle * __fastcall OwnerDraw_InitMovieHandle(char const * name, Surface * surface, Rect * bounds);
extern DynamicVectorClass<char const *> Movies;

namespace {
unsigned short YR_Hicolor(unsigned color)
{
	return (unsigned short)DSurface::Build_Hicolor_Pixel(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF);
}
}

// (OwnerDraw::ResetControlDrawModeAndTimerProc, YR 0x0060A5B0, and FUN_0060B950, YR 0x0060B950, the drafts from
// gamemd.exe's code, retired by lane P90: both matched upstream at 5d9f1c00, whose helpers return the static's drawer
// and shape as pointers. The declarations below are the ones the drafts further down still use.)
ConvertClass *YR_FUN_0072E280(void) __asm__("__Z12FUN_0072E280v");
ConvertClass *YR_FUN_0072D450(void) __asm__("__Z12FUN_0072D450v");

// FUN_0060C0C0, YR 0x0060C0C0 (987 bytes, unmatched in ra2-decomp): UpdateControlPosition's
// per-control callback (lparam: the layout offset). From gamemd.exe's code: each control of the
// current dialog is placed by the first layout rule that claims it (FUN_00608500's explicit
// rectangle, the owner-drawn or plain FUN_00608CD0 / FUN_00609730 groups, the tooltip bar 0x695,
// the 0xE2 dialog's 0x71D, the listed dialogs' FUN_0060B7A0), else kept where it is relative to
// its parent; then FUN_0060B950 applies the dialog's nudges.
bool __fastcall FUN_00608500(HWND parent, HWND child, Rect *out);
void __fastcall FUN_0060AF50(HWND window, RECT *rect);
bool __fastcall FUN_00608CD0(HWND parent, HWND child);
bool FUN_00609730(HWND dialog, HWND control);
void __fastcall FUN_0060B000(HWND window, Point2D const &size);
void __fastcall FUN_0060B1D0(HWND window, Point2D const &size);
void __fastcall FUN_0060B350(HWND window);
void __fastcall FUN_0060B420(HWND window);
void __fastcall FUN_0060B550(HWND window);
void __fastcall FUN_0060B610(HWND window);
void __fastcall FUN_0060B7A0(HWND window);
bool Is_Owner_Draw_Message(unsigned int msg);

// DrawCampaignMenuTransition, YR 0x006071E0 (3,553 bytes, unmatched in ra2-decomp): slides the
// dialog's frame pieces in (reverse) or out, one piece after another, then tells the dialog 0x4EC
// (in) or 0x4ED (out). The RA2 tree's matched counterpart OwnerDraw::unknown_5e5150
// (src/recovered/ownrdraw.cpp, RA2 0x005E5150) with gamemd.exe's code read for the YR globals:
// the drawers FUN_0072E280 / GetSmallButtonAnimConvert / FUN_0072D450, the shapes DAT_00B0F9DC
// (top panel), DAT_00B0FAF8 / DAT_00B0FAC0 (side panel and its slide), SmallButtonAnimShape (the
// button rows), DAT_00B0FB00 / DAT_00B0FB34 (main screen piece), the piece count DAT_00B0FA20,
// the layout rectangles DAT_00B0FC10..DAT_00B0FC28, the record flags +0xD5..+0xD7, the visible
// button counts FUN_0060A180 / FUN_0060A250, and ShellButtonSlideSound.
BOOL CALLBACK FUN_0060A180(HWND window, LPARAM lparam);
BOOL CALLBACK FUN_0060A250(HWND window, LPARAM lparam);
void __fastcall FUN_00406F70(void);
extern int DAT_00AC1CAC;
extern int DAT_00AC4894;
extern int DAT_00B0FA20;
extern Rect *DAT_00B0FC10;
extern Rect *DAT_00B0FC14;
extern Rect *DAT_00B0FC18;
extern Rect *DAT_00B0FC1C;
extern Rect *DAT_00B0FC20;
extern Rect *DAT_00B0FC28;
extern SHPStruct *YR_Shape_B0F9DC __asm__("_DAT_00B0F9DC");
extern SHPStruct *YR_Shape_B0FAF8 __asm__("_DAT_00B0FAF8");
extern SHPStruct *YR_Shape_B0FAC0 __asm__("_DAT_00B0FAC0");
extern SHPStruct *YR_Shape_B0FB00 __asm__("_DAT_00B0FB00");
extern SHPStruct *YR_Shape_B0FB34 __asm__("_DAT_00B0FB34");

namespace {
inline int YR_Slide_Phase(int delta)
{
	if (delta < 0) {
		return -1;
	}
	if (delta >= 6) {
		return -2;
	}
	return delta;
}

inline void YR_Draw_Piece(ConvertClass *drawer, SHPStruct *shape, int frame, Point2D const &point, Rect const &window)
{
	Draw_Shape(*AlternateSurface, *drawer, (ShapeSet const *)shape, frame, point, window, SHAPE_WIN_REL);
}
}

void __fastcall DrawCampaignMenuTransition(HWND dialog, bool reverse)
{
	OwnerDraw::WinData *record = Find_Data(dialog);
	bool has_d7 = record ? YR_REC(bool, record, 0xD7) : false;
	record = Find_Data(dialog);
	bool has_d6 = record ? YR_REC(bool, record, 0xD6) : false;
	record = Find_Data(dialog);
	bool has_d5 = record ? YR_REC(bool, record, 0xD5) : false;

	ConvertClass *drawer = YR_FUN_0072E280();
	ConvertClass *drawer_b = OwnerDraw::GetSmallButtonAnimConvert();
	SHPStruct *shape_button = OwnerDraw::SmallButtonAnimShape;
	SHPStruct *shape_top = YR_Shape_B0F9DC;
	SHPStruct *shape_side = YR_Shape_B0FAF8;
	SHPStruct *shape_side_slide = YR_Shape_B0FAC0;
	ConvertClass *drawer_c = YR_FUN_0072D450();
	SHPStruct *shape_main = YR_Shape_B0FB00;
	int count = DAT_00B0FA20;
	Rect window = AlternateSurface->Get_Rect();
	Rect rect_side_slide = *DAT_00B0FC20;
	Rect rect_top = *DAT_00B0FC14;
	Rect rect_side = *DAT_00B0FC18;
	Rect rect_rows = *DAT_00B0FC10;
	Rect rect_main = *DAT_00B0FC1C;

	RECT client;
	Get_Display_Rect(dialog, &client);
	RECT screen;
	GetWindowRect(dialog, &screen);
	int dx = screen.left - client.left;
	int dy = screen.top - client.top;

	int x = rect_rows.X;
	int y = rect_rows.Y;
	int width = rect_rows.Width;
	int height = rect_rows.Height * count;
	if (has_d5) {
		x = rect_side.X;
		width = rect_side.Width;
		y = rect_side.Y;
		height += rect_rows.Y;
	}
	Rect from(x, y, width, height);
	Rect to = from;
	to.X += dx;
	to.Y += dy;
	Rect from_main = rect_main;
	Rect to_main = from_main;
	to_main.X += dx;
	to_main.Y += dy;

	int dir = reverse ? -1 : 1;
	int base_rows = reverse ? 10 : 5;
	int base_empty = reverse ? 16 : 11;
	int base_top = reverse ? 6 : 1;
	int base_side = reverse ? 5 : 0;
	int base_main = reverse ? 5 : 0;

	DAT_00AC1CAC = 0;
	EnumChildWindows(dialog, FUN_0060A180, 0);
	int buttons = DAT_00AC1CAC;
	int last = count - 1;
	int top = rect_rows.Y;
	if (has_d6) {
		top += rect_rows.Height;
	}
	DAT_00AC4894 = 0;
	EnumChildWindows(dialog, FUN_0060A250, 0);
	bool any = DAT_00AC4894 >= 1;
	if (!any) {
		last++;
	}

	int pieces = count + 3;
	int limit = pieces - 2;
	int *order = new int[pieces];
	int value = 1;
	for (int i = 0; i < limit; i++) {
		order[i] = value++;
	}
	order[pieces - 1] = 0;
	order[limit] = value + 1;
	order[pieces - 3] = 0;
	int steps = 0;
	for (int j = 0; j < pieces; j++) {
		if (steps <= order[j]) {
			steps = order[j];
		}
	}
	steps += 6;

	for (int step = 0; step < steps; step++) {
		if (has_d6) {
			Point2D point = FUN_0072A9C0(&rect_top);
			int phase = YR_Slide_Phase(step - order[pieces - 3]);
			if (phase == -1) {
				YR_Draw_Piece(drawer, shape_top, reverse ? 6 : 0, point, window);
			} else if (phase == -2 && !reverse) {
				YR_Draw_Piece(drawer, shape_top, 6, point, window);
			}
		}
		if (has_d5) {
			Point2D point = FUN_0072A9C0(&rect_side);
			int phase = YR_Slide_Phase(step - order[pieces - 2]);
			if (phase == -1) {
				YR_Draw_Piece(drawer, shape_side, !reverse, point, window);
			} else if (phase == -2) {
				YR_Draw_Piece(drawer, shape_side, reverse != 0, point, window);
			} else {
				point = FUN_0072A9C0(&rect_side_slide);
				YR_Draw_Piece(drawer, shape_side, 1, point, window);
				point = FUN_0072A9C0(&rect_side);
				YR_Draw_Piece(drawer, shape_side_slide, phase * dir + base_side, point, window);
			}
		}
		if (has_d6) {
			Point2D point = FUN_0072A9C0(&rect_top);
			int phase = YR_Slide_Phase(step - order[pieces - 3]);
			if (phase == -2) {
				if (reverse) {
					YR_Draw_Piece(drawer, shape_top, 0, point, window);
				}
			} else {
				YR_Draw_Piece(drawer, shape_top, phase * dir + base_top, point, window);
			}
		}
		int k;
		for (k = 0; k < buttons; k++) {
			Point2D point(rect_rows.X, k * rect_rows.Height + top);
			int phase = YR_Slide_Phase(step - order[k]);
			if (phase == -1) {
				YR_Draw_Piece(drawer_b, shape_button, reverse ? 10 : 1, point, window);
			} else if (phase == -2) {
				YR_Draw_Piece(drawer_b, shape_button, reverse ? 1 : 10, point, window);
			} else {
				YR_Draw_Piece(drawer_b, shape_button, phase * dir + base_rows, point, window);
			}
		}
		for (k = buttons; k < last; k++) {
			Point2D point(rect_rows.X, k * rect_rows.Height + top);
			int phase = YR_Slide_Phase(step - order[k]);
			if (phase == -1) {
				YR_Draw_Piece(drawer_b, shape_button, reverse ? 10 : 0, point, window);
			} else if (phase == -2) {
				YR_Draw_Piece(drawer_b, shape_button, reverse ? 0 : 10, point, window);
			} else {
				YR_Draw_Piece(drawer_b, shape_button, phase * dir + base_empty, point, window);
			}
		}
		if (any) {
			Point2D point(rect_rows.X, DAT_00B0FC28->Y - rect_rows.Height);
			int phase = YR_Slide_Phase(step - order[count - 1]);
			if (phase == -1) {
				YR_Draw_Piece(drawer_b, shape_button, reverse ? 10 : 1, point, window);
			} else if (phase == -2) {
				YR_Draw_Piece(drawer_b, shape_button, reverse ? 1 : 10, point, window);
			} else {
				YR_Draw_Piece(drawer_b, shape_button, phase * dir + base_rows, point, window);
			}
		}
		if (has_d7) {
			Point2D point = FUN_0072A9C0(&rect_main);
			int phase = YR_Slide_Phase(step - order[pieces - 1]);
			if (phase == -1) {
				if (!reverse && VideoModeWidth >= DAT_007F5BE4) {
					point.X += 0x50;
				}
				YR_Draw_Piece(drawer_c, reverse ? YR_Shape_B0FB34 : shape_main, 0, point, window);
			} else if (phase == -2) {
				if (reverse && VideoModeWidth >= DAT_007F5BE4) {
					point.X += 0x50;
				}
				YR_Draw_Piece(drawer_c, reverse ? shape_main : YR_Shape_B0FB34, 0, point, window);
			} else {
				if (VideoModeWidth >= DAT_007F5BE4) {
					point.X += 0x50;
				}
				YR_Draw_Piece(drawer_c, shape_main, phase * dir + base_main, point, window);
			}
		}
		VisibleSurface->Lock();
		AlternateSurface->Lock();
		VisibleSurface->Blit_From(to, *AlternateSurface, from, false, true);
		if (has_d7) {
			VisibleSurface->Blit_From(to_main, *AlternateSurface, from_main, false, true);
		}
		AlternateSurface->Unlock();
		VisibleSurface->Unlock();
		FUN_00406F70();
		Sleep(30);
	}
	delete [] order;
	if (reverse) {
		VocClass::PlayGlobal(Rule->ShellButtonSlideSound, 1.0f, 0x2000);
		while (MouseCursor->Get_Mouse_State()) {
			MouseCursor->Show_Mouse();
		}
		SendMessage(dialog, 0x4EC, 0, 0);
	} else {
		SendMessage(dialog, 0x4ED, 0, 0);
	}
}
