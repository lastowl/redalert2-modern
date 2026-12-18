// SPDX-License-Identifier: GPL-3.0-or-later
// A mod's campaigns from its CnCNet client's battle list (lane C16; not original behaviour). Red Resurrection
// blanks the game's campaign maps (an empty mapsmd03.mix) and its client starts single player missions from
// INI/SPMaps.ini (ClientDefinitions.ini BattleFSFileName=; port/src/mod_game_mode.cpp ra2port_mod_battle_ini):
// a [Battles] list in BATTLEMD.INI's form, header entries (Scenario= empty, Description=-- ... Campaign --) each
// followed by the missions of that campaign. Without this New Campaign started the stock ALL01UMD.MAP, which the
// game could not read, and went back to the main menu.
//
//   - Init_Campaigns 0x0052CB90 (yr/fixups.json): when none of the game's own campaigns the menu offers can be
//     played (each one's map unreadable; DebugOnly= ones aside) and the mod has such a list, the game's are dropped
//     and the list read through the game's own Read_Battle_INI, in [Battles] order (commented lines are not entries). A header takes its campaign's
//     first mission; a mission whose map the game cannot read, and a header left without missions, are dropped.
//     A Description= that is no string table label is shown as written, as the client does. The campaign menu
//     lists them: Ares's CampaignList (its Summary= under the list), else the game's own list (DAT_00A8F7AD).
//     A header row starts its campaign, a mission row that mission (the mission select).
//   - ScenarioClass Do_Win 0x00685670 (yr/fixups.json): a won mission of such a campaign goes on to the map's own
//     NextScenario= (AltNextScenario= with global flag 1 set, as the game's Map_Select_Advance) when the game can
//     read it, else to the next mission of the campaign in [Battles] order; after the campaign's last mission it
//     ends as an EndOfGame= map does (final movie, credits, main menu). The game's map selection (MAPSELMD.INI,
//     which knows none of these maps) is not shown.
// A mod without such a list, or whose own campaigns can be played (Mental Omega's BATTLEMO.INI), keeps the game's,
// less those whose map cannot be read (left out of the menu: picked, one stopped at "unable to read scenario").
// With a mod, a campaign without a title (no Description=, or a label the string table lacks) is titled from the
// client's list, the map's MISSIONMD.INI UIName=, or the map's name (Fix_Titles). A game without a mod is unchanged.
#include "always.h"
#include "campaign.h"
#include "ccfile.h"
#include "ccini.h"
#include "globals.h"
#include "scenario.h"
#include "session.h"
#include "stringtable.h"

#include <stdio.h>
#include <string.h>

extern "C" bool ra2port_mod_battle_ini(char *path, int path_size);
extern "C" const char *ra2port_mod_dir_c(void);
extern unsigned char DAT_00A8F7AD;   // the campaign menu shows its campaign list (Campaign_Choice_Dialog_Proc)

namespace {

bool mod_list = false;                  // the campaigns are the mod's client list
char header_names[128][32];             // its header entries (IniName, as the campaigns name them)
int header_count = 0;
bool quiet = false;                     // logged once: Init_Campaigns runs again at each scenario start

bool Is_Header(CampaignClass const *c)
{
	for (int i = 0; i < header_count; ++i)
		if (!stricmp(header_names[i], c->IniName)) return true;
	return false;
}

bool Map_Readable(char const *name)
{
	return name != NULL && *name != '\0' && CCFileClass(name).Is_Available();
}

// The game's wide text (16 bits here: the host's wcs* functions do not apply) against ASCII.
bool Starts_With(wchar_t const *text, char const *ascii)
{
	for (; *ascii != '\0'; ++text, ++ascii)
		if (*text != (wchar_t)(unsigned char)*ascii) return false;
	return true;
}
bool Ends_With(wchar_t const *text, char const *ascii)
{
	size_t n = 0, k = strlen(ascii);
	while (n < 4096 && text[n] != 0) ++n;   // bounded: clang turns a plain loop into the host's 32-bit wcslen
	return n >= k && Starts_With(text + n - k, ascii);
}

// A DebugOnly= campaign (CampaignClass::Read_INI gives its Description " - for debug/testing"): the menu lists it
// only for debugging (Ares's ShowDebugCampaigns).
bool Debug_Only(CampaignClass const *c)
{
	return Ends_With(c->Description, " - for debug/testing");
}

// UTF-8 (the client's files) to the game's wide text.
void Widen(wchar_t *out, size_t size, char const *in)
{
	size_t n = 0;
	unsigned char const *p = (unsigned char const *)in;
	while (*p != '\0' && n + 1 < size) {
		unsigned c = *p++;
		if (c >= 0xC0 && (*p & 0xC0) == 0x80) {
			int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
			c &= 0x3F >> more;
			while (more-- && (*p & 0xC0) == 0x80) c = (c << 6) | (*p++ & 0x3F);
		}
		out[n++] = (wchar_t)(c > 0xFFFF ? L'?' : c);
	}
	out[n] = L'\0';
}

// A Description= that is no string table label (CampaignClass::Read_INI showed "MISSING:'...'") as written, as the
// client shows it; indent: three spaces before it.
void Literal_Description(CampaignClass *c, CCINIClass &ini, char const *name, bool indent)
{
	char text[512];
	ini.Get_String(name, "Description", "", text, sizeof(text));
	if (text[0] == '\0' || !Starts_With(c->Description, "MISSING:")) return;
	size_t at = indent ? 3 : 0;
	for (size_t i = 0; i < at; ++i) c->Description[i] = L' ';
	Widen(c->Description + at, sizeof(c->Description) / sizeof(c->Description[0]) - at, text);
}

// The rows [start, end) of the campaign the row at index belongs to: from its header (or the list's start) to the
// next header.
void Group_Of(int index, int &start, int &end)
{
	start = index;
	while (start > 0 && !Is_Header(Campaigns[start])) --start;
	end = start + 1;
	while (end < Campaigns.Count() && !Is_Header(Campaigns[end])) ++end;
}

// With a mod running, a campaign of the game's own whose map cannot be read is completed from the client's battle
// list when that has its section (Mental Omega's BATTLEMO.INI lists SFATAL, Fatal Impact, without a section: no
// scenario; its BattleClient.ini has it), else left out of the menu: picked, one stopped at "unable to read scenario"
// and went back to the main menu.
void Drop_Unreadable(CCINIClass *client)
{
	int dropped = 0, completed = 0;
	for (int i = Campaigns.Count() - 1; i >= 0; --i) {
		CampaignClass *c = Campaigns[i];
		if (Map_Readable(c->ScenarioName)) continue;
		if (client != NULL && client->Is_Present(c->Name(), "Scenario")) {
			char name[32];
			strncpy(name, c->Name(), sizeof(name) - 1);
			name[sizeof(name) - 1] = '\0';
			c->Read_INI(*client);
			Literal_Description(c, *client, name, false);
			if (Map_Readable(c->ScenarioName)) {
				if (!quiet) fprintf(stderr, "mod: campaign %s: %s from the client's battle list\n", name, c->ScenarioName);
				++completed;
				continue;
			}
		}
		if (dropped < 8 && !quiet) fprintf(stderr, "mod: campaign %s: map \"%s\" cannot be read, left out of the campaign menu\n", c->Name(), c->ScenarioName);
		++dropped;
		delete c;
	}
	if ((dropped || completed) && !quiet) fprintf(stderr, "mod: %d campaigns completed from the client's battle list, %d without their map left out (%d listed)\n", completed, dropped, Campaigns.Count());
}

// A campaign's title in the menu when it has none (Mental Omega's ALLEND, SOVEND, EPSEND and FOEEND have no
// Description=: four blank rows) or its label is not in the string table (CampaignClass::Read_INI showed
// "MISSING:'...'"): the client battle list's Description= for the same section (a label resolved, else as written),
// else the map's UIName= in MISSIONMD.INI resolved, else the map's file name.
void Fix_Titles(CCINIClass *client)
{
	size_t const size = sizeof(Campaigns[0]->Description) / sizeof(Campaigns[0]->Description[0]);
	CCINIClass *missions = NULL;
	int fixed = 0;
	for (int i = 0; i < Campaigns.Count(); ++i) {
		CampaignClass *c = Campaigns[i];
		if (c->Description[0] != 0 && !Starts_With(c->Description, "MISSING:")) continue;
		bool indent = c->Description[0] == L' ';
		char text[512] = "";
		if (client != NULL) client->Get_String(c->Name(), "Description", "", text, sizeof(text));
		if (text[0] == '\0' && c->ScenarioName[0] != '\0') {
			if (missions == NULL) {
				missions = new CCINIClass;
				CCFileClass file("MISSIONMD.INI");
				if (file.Is_Available()) missions->Load(file, false, false);
			}
			missions->Get_String(c->ScenarioName, "UIName", "", text, sizeof(text));
		}
		wchar_t const *label = text[0] != '\0' ? StringTable::LoadString(text, NULL, __FILE__, __LINE__) : NULL;
		if (label != NULL && !Starts_With(label, "MISSING:")) {
			size_t n = 0;
			for (; label[n] != 0 && n + 1 < size; ++n) c->Description[n] = label[n];
			c->Description[n] = 0;
		} else {
			if (text[0] == '\0') {
				strncpy(text, c->ScenarioName, sizeof(text) - 1);
				char *dot = strrchr(text, '.');
				if (dot != NULL) *dot = '\0';
			}
			if (text[0] == '\0') continue;
			size_t at = indent ? 3 : 0;
			for (size_t k = 0; k < at; ++k) c->Description[k] = L' ';
			Widen(c->Description + at, size - at, text);
		}
		if (fixed < 8 && !quiet) {
			char shown[64];
			size_t n = 0;
			for (; c->Description[n] != 0 && n + 1 < sizeof(shown); ++n) shown[n] = c->Description[n] < 0x80 ? (char)c->Description[n] : '?';
			shown[n] = '\0';
			fprintf(stderr, "mod: campaign %s titled \"%s\"\n", c->Name(), shown);
		}
		++fixed;
	}
	delete missions;
}

}  // namespace

void Yr_Mod_Campaigns(void)
{
	if (ra2port_mod_dir_c() == NULL) return;
	char path[260];
	bool listed = ra2port_mod_battle_ini(path, sizeof(path));
	CCINIClass ini;
	int count = 0;
	if (listed) {
		CCFileClass file(path);
		if (file.Is_Available()) ini.Load(file, false, false);
		count = ini.Entry_Count("Battles");
	}
	if (mod_list && count <= 0) return;   // the list read before (a second call) is kept
	if (!mod_list) {
		bool playable = false;
		for (int i = 0; i < Campaigns.Count() && !playable; ++i) {
			// DebugOnly= ones are not offered by the menu (Red Resurrection keeps ALL02UMD.MAP).
			playable = !Debug_Only(Campaigns[i]) && Map_Readable(Campaigns[i]->ScenarioName);
		}
		if (playable || count <= 0) {
			Drop_Unreadable(count > 0 ? &ini : NULL);   // the mod plays the game's own campaigns
			Fix_Titles(count > 0 ? &ini : NULL);
			quiet = true;
			return;
		}
	}

	// The game's campaigns (their maps unreadable; a second call, as Load Saved Game makes, read them again) go.
	int dropped = 0;
	for (int i = Campaigns.Count() - 1; i >= 0; --i) {
		bool ours = false;
		for (int k = 0; k < count && !ours; ++k) {
			char name[32];
			ini.Get_String("Battles", ini.Get_Entry("Battles", k), "", name, sizeof(name));
			ours = !stricmp(name, Campaigns[i]->IniName);
		}
		if (!ours) {
			delete Campaigns[i];
			++dropped;
		}
	}
	if (dropped && !mod_list) fprintf(stderr, "mod: the game's %d campaigns left out: their maps cannot be read\n", dropped);

	Read_Battle_INI(ini);

	header_count = 0;
	int missions = 0, unreadable = 0;
	CampaignClass *header = NULL;
	bool header_has_mission = false;
	DynamicVectorClass<CampaignClass *> gone;
	for (int k = 0; k < count; ++k) {
		char name[32];
		ini.Get_String("Battles", ini.Get_Entry("Battles", k), "", name, sizeof(name));
		CampaignType type = CampaignClass::From_Name(name);
		if (type == CAMPAIGN_NONE) continue;
		CampaignClass *c = Campaigns[type];
		char scenario[sizeof(c->ScenarioName)];
		ini.Get_String(name, "Scenario", "", scenario, sizeof(scenario));
		// A campaign's missions are indented under its header (the client's list shows them as written).
		Literal_Description(c, ini, name, scenario[0] != '\0' && header != NULL);
		if (scenario[0] == '\0') {
			if (header != NULL && !header_has_mission) gone.Add(header);
			header = c;
			header_has_mission = false;
			if (header_count < (int)(sizeof(header_names) / sizeof(header_names[0]))) {
				strncpy(header_names[header_count], c->IniName, sizeof(header_names[0]) - 1);
				header_names[header_count++][sizeof(header_names[0]) - 1] = '\0';
			}
			continue;
		}
		if (!Map_Readable(c->ScenarioName)) {
			if (unreadable < 8 && !quiet) fprintf(stderr, "mod: campaign mission %s: %s cannot be read, left out\n", name, c->ScenarioName);
			++unreadable;
			gone.Add(c);
			continue;
		}
		++missions;
		if (header != NULL && !header_has_mission) {
			strcpy(header->ScenarioName, c->ScenarioName);
			header_has_mission = true;
		}
	}
	if (header != NULL && !header_has_mission) gone.Add(header);
	for (int i = 0; i < gone.Count(); ++i) {
		bool twice = false;   // an entry listed twice in [Battles]
		for (int j = 0; j < i && !twice; ++j) twice = gone[j] == gone[i];
		if (twice) continue;
		for (int h = 0; h < header_count; ++h) {
			if (!stricmp(header_names[h], gone[i]->IniName)) {
				memmove(header_names[h], header_names[h + 1], sizeof(header_names[0]) * (size_t)(header_count - h - 1));
				--header_count;
				break;
			}
		}
		delete gone[i];
	}
	Fix_Titles(&ini);
	mod_list = true;
	DAT_00A8F7AD = 1;
	if (!quiet) fprintf(stderr, "mod: %d campaigns, %d missions from the client's battle list %s (%d missions without their map)\n",
	        header_count, missions, path, unreadable);
	quiet = true;
}

// Do_Win: 0 not a campaign of the mod's list (the game's map selection follows); 1 the next mission is set
// (Scen->ScenarioName); -1 the campaign is over (or the map ends the game: EndOfGame=).
int Yr_Mod_Campaign_Next(void)
{
	if (!mod_list || Session.Type != GAME_NORMAL) return 0;
	if (Scen->Campaign == CAMPAIGN_NONE || Scen->Campaign < 0 || Scen->Campaign >= Campaigns.Count()) return 0;
	if (Scen->IsEndOfGame) return -1;

	int start, end;
	Group_Of(Scen->Campaign, start, end);
	int current = -1;
	for (int i = start; i < end && current < 0; ++i)
		if (!Is_Header(Campaigns[i]) && !stricmp(Campaigns[i]->ScenarioName, Scen->ScenarioName)) current = i;
	if (current < 0) {
		// A map's own NextScenario= led out of the campaign chosen: the campaign that lists it.
		for (int i = 0; i < Campaigns.Count() && current < 0; ++i)
			if (!Is_Header(Campaigns[i]) && !stricmp(Campaigns[i]->ScenarioName, Scen->ScenarioName)) current = i;
		if (current >= 0) Group_Of(current, start, end);
	}

	char const *named = Scen->GlobalFlags[1].Value ? Scen->AltNextScenarioName : Scen->NextScenarioName;
	char next[sizeof(Scen->ScenarioName)] = "";
	char const *how = "";
	if (Map_Readable(named) && stricmp(named, Scen->ScenarioName) != 0) {
		strncpy(next, named, sizeof(next) - 1);
		how = "the map's next scenario";
	} else if (current >= 0) {
		for (int i = current + 1; i < end && next[0] == '\0'; ++i) {
			if (!Is_Header(Campaigns[i])) {
				strncpy(next, Campaigns[i]->ScenarioName, sizeof(next) - 1);
				how = "the battle list's order";
			}
		}
	}
	if (next[0] == '\0') {
		if (current >= 0 && Campaigns[current]->FinalMovie != VQ_NONE) Campaigns[Scen->Campaign]->FinalMovie = Campaigns[current]->FinalMovie;
		fprintf(stderr, "mod: campaign %s: %s won, the campaign is over\n", Campaigns[start]->Name(), Scen->ScenarioName);
		return -1;
	}
	fprintf(stderr, "mod: campaign %s: %s won, next %s (%s)\n", Campaigns[start]->Name(), Scen->ScenarioName, next, how);
	Scen->Set_Scenario_Name(next);
	return 1;
}

// A campaign's briefing from the mod client's battle list (its LongDescription=, '@' a new line), for Ares's
// CampaignList summary when the campaign's Summary= label is not in the mod's string table (Mental Omega's
// SFATAL: Summary=MAP:DESCFATAL, shown as "MISSING:'MAP:DESCFATAL'") or the entry has none (a header row).
// NULL: no client list, no such section or no LongDescription=. The text stays until the next call.
extern "C" wchar_t const *yr_mod_campaign_briefing(char const *campaign)
{
	static wchar_t briefing[2048];
	if (campaign == NULL || campaign[0] == '\0' || ra2port_mod_dir_c() == NULL) return NULL;
	static CCINIClass *client = NULL;
	static char loaded[260] = "";
	char path[260];
	if (!ra2port_mod_battle_ini(path, sizeof(path))) return NULL;
	if (client == NULL || strcmp(loaded, path) != 0) {
		delete client;
		client = new CCINIClass;
		CCFileClass file(path);
		if (file.Is_Available()) client->Load(file, false, false);
		strncpy(loaded, path, sizeof(loaded) - 1);
		loaded[sizeof(loaded) - 1] = '\0';
	}
	static char text[2048];
	client->Get_String(campaign, "LongDescription", "", text, sizeof(text));
	bool any = false;
	for (char *p = text; *p != '\0'; ++p) {
		if (*p == '@') *p = '\n';
		if (*p != ' ' && *p != '\n') any = true;
	}
	if (!any) return NULL;
	Widen(briefing, sizeof(briefing) / sizeof(briefing[0]), text);
	return briefing;
}
