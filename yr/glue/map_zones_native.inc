// SPDX-License-Identifier: GPL-3.0-or-later

// ---------------------------------------------------------------------------------------------
// NATIVE glue (lane Y3), appended to the map unit: MapClass::Place_Down and Pick_Up, which map.h
// declares and the tree calls (aircraft.cpp, foot.cpp) but which have no function of their own in
// gamemd.exe (none in data/manifest.csv, where every function is matched); the text TibSun's
// (TibSun archive code/map.cpp; SPDX GPL-3.0-or-later, Copyright 2025 Electronic Arts Inc. and
// OpenTS contributors, EA's GPL section 7 terms; THIRD_PARTY.md); native changes are marked
// NATIVE. Never part of an exact build. (Lane P91 retired the drafts of Update_Cell_Zone, Is_Fogged
// and the unused Cell_Threat: upstream e6d7bf2b defines the first two exactly, as it did
// Is_Same_Cell_Zone at 5d9f1c00.)
// ---------------------------------------------------------------------------------------------

// (LastAdjacentZone and BridgeSideFacings, TibSun's file-level helpers the functions below use, are upstream's
// since 3b739e32, map.cpp; lane P113.)

// (MapClass::Is_Same_Cell_Zone, TibSun's text, retired by lane P90: matched upstream at 5d9f1c00.)

void MapClass::Place_Down(Cell const & cell, ObjectClass * object)
{
	if (!object) return;
	if (cell.X < 0 || cell.Y < 0 || cell.X >= MAP_CELL_W || cell.Y >= MAP_CELL_H) {	// NATIVE (lane Y12): a cell off the cell array (the original's Is_Valid reads past it) is logged and left alone (lane Y12's LTNK in Allied 2 and Soviet 7 was YR's turn tracks 67-71 missing from the drive locomotor's table: fixed by lane Y16, hdr/drive.h's fixup)
		Coord where = object->Center_Coord();
		static int logged = 0;
		if (logged++ < 5) fprintf(stderr, "place-down: %s at cell %d,%d (coord %d,%d,%d) is off the map\n", object->Class_Of()->Name(), cell.X, cell.Y, where.X, where.Y, where.Z);
		return;
	}

	if (object->Class_Of()->IsFootprint && object->In_Which_Layer() == LAYER_GROUND)  {
		Cell xlist[32];
		List_Copy(object->Occupy_List(), ARRAY_SIZE(xlist), xlist);
		Cell const * list = xlist;
		while (*list != REFRESH_EOL) {
			Cell newcell = cell + *list++;
			if (Is_Valid(newcell)) {
				(*this)[newcell].Occupy_Down(object, object->IsOnBridge);
				(*this)[newcell].Recalc_Attributes();
			}
		}
	}
}

void MapClass::Pick_Up(Cell const & cell, ObjectClass * object)
{
	if (!object) return;
	if (cell.X < 0 || cell.Y < 0 || cell.X >= MAP_CELL_W || cell.Y >= MAP_CELL_H) {	// NATIVE (lane Y12): as Place_Down
		Coord where = object->Center_Coord();
		static int logged = 0;
		if (logged++ < 5) fprintf(stderr, "pick-up: %s at cell %d,%d (coord %d,%d,%d) is off the map\n", object->Class_Of()->Name(), cell.X, cell.Y, where.X, where.Y, where.Z);
		return;
	}

	if (object->Class_Of()->IsFootprint && object->In_Which_Layer() == LAYER_GROUND)  {
		Cell xlist[32];
		List_Copy(object->Occupy_List(), ARRAY_SIZE(xlist), xlist);
		Cell const * list = xlist;
		while (*list != REFRESH_EOL) {
			Cell newcell = cell + *list++;
			if (Is_Valid(newcell)) {
				(*this)[newcell].Occupy_Up(object, object->IsOnBridge);
				(*this)[newcell].Recalc_Attributes();
			}
		}
	}
}

