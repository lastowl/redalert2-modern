// SPDX-License-Identifier: GPL-3.0-or-later
// RA2_NATIVE_DAMAGE_LOG (diagnostics, off by default): every hit that lowers an object's strength.
//
//   RA2_NATIVE_DAMAGE_LOG=1  ObjectClass::Take_Damage logs, after the strength is lowered,
//     `dmg <frame> <victim type> h<house>:<country> @<cell x>,<y> s<old>-><new> d<damage> wh=<warhead> dist=<lep>
//      [forced] src=<type> h<house> @<cell> r<cells away>|src=none [killer=h<house>] via=<callers>`
//     (via: the first callers outside the Take_Damage chain, for a hit with no source; module+offset as well,
//     so atos can name what dladdr cannot). Once a frame (yr_native_harness_frame) every techno's strength is
//     compared with what it was: a drop that no Take_Damage logged is `dmg-untracked ...` (code that writes
//     Strength itself).
//   RA2_NATIVE_DAMAGE_LOG=2  the callers for every hit, not only the sourceless ones.
#include "always.h"
#include "globals.h"
#include "object.h"
#include "objtype.h"
#include "techno.h"
#include "techtype.h"
#include "house.h"
#include "houstype.h"
#include "warhead.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" void ra2port_callers(char * text, size_t size, int most, const char * skip);   // port/src/debug_callers.cpp

namespace Unsorted { extern int CurrentFrame; }

namespace {
int level()
{
	static int on = -1;
	if (on < 0) {
		char const * env = getenv("RA2_NATIVE_DAMAGE_LOG");
		on = env != NULL ? atoi(env) : 0;
		if (env != NULL && on <= 0) on = 1;
	}
	return(on);
}

// The strength after the last logged hit or frame check, by object (open addressing; the units' dialect
// cannot build the standard containers). Rebuilt each frame from Technos.
struct Seen { ObjectClass const * key; int strength; };
struct SeenTable {
	Seen * slots = NULL;
	unsigned capacity = 0, used = 0;
	unsigned Hash(ObjectClass const * p) const { uintptr_t v = (uintptr_t)p; v ^= v >> 17; v *= 0x9E3779B1u; return((unsigned)(v ^ (v >> 13))); }
	Seen * Find(ObjectClass const * p) const
	{
		if (slots == NULL) return(NULL);
		for (unsigned i = Hash(p) & (capacity - 1);; i = (i + 1) & (capacity - 1)) {
			if (slots[i].key == p) return(&slots[i]);
			if (slots[i].key == NULL) return(NULL);
		}
	}
	void Put(ObjectClass const * p, int strength)
	{
		if ((used + 1) * 2 >= capacity) {
			Seen * old = slots;
			unsigned old_capacity = capacity;
			capacity = capacity ? capacity * 2 : 1024;
			slots = (Seen *)calloc(capacity, sizeof(Seen));
			used = 0;
			for (unsigned i = 0; i < old_capacity; ++i) if (old[i].key != NULL) Put(old[i].key, old[i].strength);
			free(old);
		}
		for (unsigned i = Hash(p) & (capacity - 1);; i = (i + 1) & (capacity - 1)) {
			if (slots[i].key == p) { slots[i].strength = strength; return; }
			if (slots[i].key == NULL) { slots[i].key = p; slots[i].strength = strength; ++used; return; }
		}
	}
	void Clear() { if (slots != NULL) memset(slots, 0, capacity * sizeof(Seen)); used = 0; }
};
SeenTable seen, seen_next;

char const * Object_Name(ObjectClass const * object)
{
	ObjectTypeClass const * type = object != NULL ? object->Class_Of() : NULL;
	return(type != NULL ? type->Name() : "?");
}

void House_Text(char * text, size_t size, HouseClass const * house)
{
	if (house == NULL) { snprintf(text, size, "h-"); return; }
	snprintf(text, size, "h%d:%s", (int)house->HeapID, house->Class != NULL ? house->Class->Name() : "?");
}

HouseClass const * Owner(ObjectClass const * object)
{
	return(object != NULL ? object->Owner_HouseClass() : NULL);
}

}	// namespace

bool yr_damage_log_on(void) { return(level() > 0); }

// ObjectClass::Take_Damage, the strength lowered (yr/fixups.json).
void yr_damage_log(ObjectClass * victim, int oldstrength, int damage, int distance, WarheadTypeClass const * warhead,
	TechnoClass * source, HouseClass * killer, bool forced)
{
	if (level() <= 0 || victim == NULL) return;
	Coord at = victim->Center_Coord();
	char victim_house[64], source_text[160] = "src=none", killer_text[64] = "", via[1024] = "";
	House_Text(victim_house, sizeof victim_house, Owner(victim));
	if (source != NULL) {
		char house[64];
		House_Text(house, sizeof house, source->House);
		Coord from = source->Center_Coord();
		int dx = (from.X - at.X) / 256, dy = (from.Y - at.Y) / 256;
		int away = (int)(source->Center_Coord().Distance_To(at) / 256);
		(void)dx; (void)dy;
		snprintf(source_text, sizeof source_text, "src=%s %s @%d,%d r%d%s", Object_Name(source), house, from.X / 256, from.Y / 256,
			away, source->IsActive ? "" : " (inactive)");
	}
	if (killer != NULL) {
		char house[64];
		House_Text(house, sizeof house, killer);
		snprintf(killer_text, sizeof killer_text, " killer=%s", house);
	}
	if (source == NULL || level() >= 2) ra2port_callers(via, sizeof via, 4, "Take_Damage|yr_damage_log");
	fprintf(stderr, "dmg %d %s %s @%d,%d s%d->%d d%d wh=%s dist=%d%s %s%s%s%s\n", Unsorted::CurrentFrame, Object_Name(victim), victim_house,
		at.X / 256, at.Y / 256, oldstrength, victim->Strength, damage, warhead != NULL ? warhead->Name() : "none", distance,
		forced ? " forced" : "", source_text, killer_text, via[0] ? " via=" : "", via);
	seen.Put(victim, victim->Strength);
}

// Once a game frame (yr_native_harness_frame): strength drops no Take_Damage logged.
void yr_damage_log_frame(void)
{
	if (level() <= 0) return;
	seen_next.Clear();
	for (int i = 0; i < Technos.Count(); ++i) {
		TechnoClass * techno = Technos[i];
		if (techno == NULL) continue;
		Seen const * last = seen.Find(techno);
		if (last != NULL && techno->Strength < last->strength) {
			Coord at = techno->Center_Coord();
			char house[64];
			House_Text(house, sizeof house, techno->House);
			fprintf(stderr, "dmg-untracked %d %s %s @%d,%d s%d->%d%s\n", Unsorted::CurrentFrame, Object_Name(techno), house, at.X / 256,
				at.Y / 256, last->strength, techno->Strength, techno->IsInLimbo ? " (limbo)" : "");
		}
		seen_next.Put(techno, techno->Strength);
	}
	SeenTable swap = seen;
	seen = seen_next;
	seen_next = swap;
}
