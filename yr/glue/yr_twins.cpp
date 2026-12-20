// SPDX-License-Identifier: GPL-3.0-or-later
// YR functions ra2-decomp has not matched, written from the RA2 tree's exact counterparts (lane Y1,
// stage 1 onward). NOT EXACT for YR: behaviour code from the RA2 twin (docs/YR_OVERLAP.md), each
// with its RA2 source named. They replace link-closure traps reached on the way to the menu.
#include <windows.h>
#include <mmsystem.h>
#include "stimer.h"

// (SystemTimerClass::operator() and operator int: upstream's stimer.cpp since 3b739e32; lane P113.)
