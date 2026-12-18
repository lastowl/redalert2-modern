// SPDX-License-Identifier: GPL-3.0-or-later
// A mod's game modes (lane C16): the map code a mod's launcher merges into a skirmish or multiplayer map before
// it starts the game, merged here into the scenario the game reads. Native app code, not game code.
//
// Mods that ship a CnCNet "XNA" client (Mental Omega's MentalOmegaClient: Resources/ClientDefinitions.ini,
// Resources/GameOptions.ini, the maps list its MPMapsPath= names, INI/Map Code/, INI/Game Options/) never let the
// game read a map as it is: the client writes spawnmap.ini (the map with the game mode's and the chosen game
// options' INIs merged over it) and starts the game with Scenario=spawnmap.ini. Its GameLobbyBase.WriteMap merges,
// in this order (each merge: a section the map lacks is added, a key it has is replaced, others are kept):
//   1. the game mode's code: INI/Map Code/<mode's MapCodeININame=, else its name>.ini (Standard for a skirmish:
//      [GameModes] 0= of the maps list; a map whose GameModes= lacks it takes its own first mode);
//   2. INI/Map Code/GlobalCode.ini, then (multiplayer only) MultiplayerGlobalCode.ini, when they exist;
//   3. each check box of the lobby (GameOptions.ini [SkirmishLobby], or [MultiplayerGameLobby], CheckBoxes=, in that
//      order) whose CustomIniPath= is set and that is checked (unchecked with Reversed=yes): its Checked= default,
//      over it the game mode's ForcedOptions= section, then the map's (the maps list's [<map>] ForcedOptions=);
//   4. each drop-down (DropDowns=, in order) with DataWriteMode=MapCode: its Items= entry at the chosen index
//      (DefaultIndex=, forced the same way).
// A merged INI's [GameModeIncludes] <mode>=<file> merges INI/Map Code/<file> after it; its [ReplaceMap<Objects>]
// (Aircraft, Infantry, Units, Structures, Terrain) <type>=<new type> changes the map's objects of that type before the
// merge, and an empty new type removes them. [MultiplayerDialogSettings] is moved first. Comments (from ';') are
// dropped, as the client's INI reader does.
//
// mod.ini (optional) [Game Modes]:
//   Default=<mode>        the mode (else the maps list's first; RA2_NATIVE_GAME_MODE= overrides it, "none" = off)
//   Options=<control>=<value>,...   option choices over the defaults (RA2_NATIVE_GAME_OPTIONS= after it), e.g.
//                         chkNavalCombat=true,cmbSuperweapons=2; forced options still win, as in the client
//   Code=<file>,...       INIs always merged after the mode (mods without a client: their own mode code)
//   Client=no             ignore the client's files
//   MapsIni=, GameOptionsIni=, CodeDir=   the client's files when not where ClientDefinitions.ini says
#include "ra2port/win32_port.hpp"
#include "ra2port/game_modes.hpp"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <map>
#include <string>
#include <vector>

namespace {

std::string lower(std::string s)
{
    for (char &c : s) c = (char)tolower((unsigned char)c);
    return s;
}
std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) ++a;
    while (b > a && isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
std::vector<std::string> split(const std::string &s, char sep)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find(sep, start);
        if (end == std::string::npos) end = s.size();
        std::string part = trim(s.substr(start, end - start));
        if (!part.empty()) out.push_back(part);
        start = end + 1;
    }
    return out;
}
bool truthy(const std::string &v)
{
    std::string l = lower(trim(v));
    return l == "yes" || l == "true" || l == "1" || l == "on";
}

// An INI as the client's reader keeps it: sections and keys in file order, names matched in any case (the game's
// INI reader matches them so).
struct Ini {
    struct Section {
        std::string name;
        std::vector<std::pair<std::string, std::string>> keys;
        std::map<std::string, size_t> index;
        void set(const std::string &k, const std::string &v)
        {
            auto it = index.find(lower(k));
            if (it != index.end()) { keys[it->second].second = v; return; }
            index[lower(k)] = keys.size();
            keys.push_back({k, v});
        }
        const std::string *get(const std::string &k) const
        {
            auto it = index.find(lower(k));
            return it == index.end() ? nullptr : &keys[it->second].second;
        }
        void erase(const std::string &k)
        {
            auto it = index.find(lower(k));
            if (it == index.end()) return;
            keys.erase(keys.begin() + it->second);
            index.clear();
            for (size_t i = 0; i < keys.size(); ++i) index[lower(keys[i].first)] = i;
        }
    };
    std::vector<Section> sections;
    std::map<std::string, size_t> index;

    Section *find(const std::string &name)
    {
        auto it = index.find(lower(name));
        return it == index.end() ? nullptr : &sections[it->second];
    }
    const Section *find(const std::string &name) const
    {
        auto it = index.find(lower(name));
        return it == index.end() ? nullptr : &sections[it->second];
    }
    Section &add(const std::string &name)
    {
        if (Section *s = find(name)) return *s;
        index[lower(name)] = sections.size();
        sections.push_back(Section());
        sections.back().name = name;
        return sections.back();
    }
    void remove(const std::string &name)
    {
        auto it = index.find(lower(name));
        if (it == index.end()) return;
        sections.erase(sections.begin() + it->second);
        reindex();
    }
    void reindex()
    {
        index.clear();
        for (size_t i = 0; i < sections.size(); ++i) index[lower(sections[i].name)] = i;
    }
    std::string get(const std::string &section, const std::string &key, const std::string &def = std::string()) const
    {
        const Section *s = find(section);
        const std::string *v = s ? s->get(key) : nullptr;
        return v ? *v : def;
    }
    void parse(const char *data, size_t size)
    {
        Section *cur = nullptr;
        size_t pos = 0;
        if (size >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) pos = 3;
        while (pos < size) {
            size_t end = pos;
            while (end < size && data[end] != '\n') ++end;
            std::string line(data + pos, end - pos);
            pos = end + 1;
            size_t semi = line.find(';');
            if (semi != std::string::npos) line.erase(semi);
            line = trim(line);
            if (line.empty()) continue;
            if (line[0] == '[') {
                size_t close = line.find(']');
                if (close == std::string::npos) continue;
                cur = &add(line.substr(1, close - 1));
                continue;
            }
            if (!cur) continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) cur->set(line, "");
            else cur->set(trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
        }
    }
    bool load(const std::string &path)
    {
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) return false;
        std::string data;
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
        fclose(f);
        parse(data.data(), data.size());
        return true;
    }
    std::string text() const
    {
        std::string out;
        for (const Section &s : sections) {
            out += "[" + s.name + "]\r\n";
            for (const auto &kv : s.keys) out += kv.first + "=" + kv.second + "\r\n";
            out += "\r\n";
        }
        return out;
    }
};

// A path below a mod's folder (either slash; any case, as the game's own lookups), or "" when it is missing.
std::string mod_file_in(const char *root, const std::string &rel)
{
    if (!root || !*root || rel.empty()) return std::string();
    std::string at = root;
    std::string p = rel;
    for (char &c : p) if (c == '\\') c = '/';
    for (const std::string &part : split(p, '/')) {
        std::string found;
        if (DIR *d = opendir(at.c_str())) {
            while (struct dirent *e = readdir(d))
                if (!strcasecmp(e->d_name, part.c_str())) { found = e->d_name; break; }
            closedir(d);
        }
        if (found.empty()) return std::string();
        at += "/" + found;
    }
    struct stat st;
    return stat(at.c_str(), &st) == 0 && S_ISREG(st.st_mode) ? at : std::string();
}
// The same below the running mod's folder.
std::string mod_file(const std::string &rel) { return mod_file_in(ra2port::mod_dir(), rel); }

std::string join_path(const std::string &dir, const std::string &file)
{
    if (dir.empty()) return file;
    char last = dir[dir.size() - 1];
    return (last == '/' || last == '\\') ? dir + file : dir + "/" + file;
}

// The map's name as the client's maps list keys it: its path below the game's folder, '\' separated, without
// the extension, lower case.
std::string map_key(const std::string &name)
{
    std::string k = lower(name);
    for (char &c : k) if (c == '/') c = '\\';
    size_t dot = k.rfind('.');
    if (dot != std::string::npos && k.find('\\', dot) == std::string::npos) k.erase(dot);
    while (k.compare(0, 2, ".\\") == 0) k.erase(0, 2);
    return k;
}
std::string base_of(const std::string &key)
{
    size_t slash = key.rfind('\\');
    return slash == std::string::npos ? key : key.substr(slash + 1);
}

const char *log_tag = "ra2_port: game mode";

struct Merger {
    Ini &map;
    std::string mode;
    std::string code_dir;
    std::vector<std::string> applied;
    int keys_set = 0;

    // ReplaceMap<Objects>: the map's objects of a type changed (or removed with an empty new type).
    void replace_objects(Ini &code)
    {
        static const char *kinds[] = {"Aircraft", "Infantry", "Units", "Structures", "Terrain"};
        for (const char *kind : kinds) {
            std::string rname = std::string("ReplaceMap") + kind;
            const Ini::Section *r = code.find(rname);
            if (!r) continue;
            Ini::Section *objects = map.find(kind);
            if (objects) {
                bool terrain = !strcmp(kind, "Terrain");
                std::vector<std::pair<std::string, std::string>> kept;
                int changed = 0, removed = 0;
                for (auto kv : objects->keys) {
                    std::vector<std::string> parts;
                    if (terrain) parts.push_back(kv.second);
                    else {
                        size_t start = 0;
                        while (true) {
                            size_t c = kv.second.find(',', start);
                            parts.push_back(kv.second.substr(start, c == std::string::npos ? std::string::npos : c - start));
                            if (c == std::string::npos) break;
                            start = c + 1;
                        }
                    }
                    size_t at = terrain ? 0 : 1;
                    const std::string *to = at < parts.size() ? r->get(trim(parts[at])) : nullptr;
                    if (to && to->empty()) { ++removed; continue; }
                    if (to) {
                        parts[at] = *to;
                        std::string v;
                        for (size_t i = 0; i < parts.size(); ++i) v += (i ? "," : "") + parts[i];
                        kv.second = v;
                        ++changed;
                    }
                    kept.push_back(kv);
                }
                objects->keys = kept;
                objects->index.clear();
                for (size_t i = 0; i < kept.size(); ++i) objects->index[lower(kept[i].first)] = i;
                if (changed || removed) fprintf(stderr, "%s: [%s] %d changed, %d removed\n", log_tag, rname.c_str(), changed, removed);
            }
            code.remove(rname);
        }
    }

    void consolidate(const Ini &code)
    {
        for (const Ini::Section &s : code.sections) {
            Ini::Section &to = map.add(s.name);
            for (const auto &kv : s.keys) { to.set(kv.first, kv.second); ++keys_set; }
        }
    }

    // MapCodeHelper.ApplyMapCode: the file, then its [GameModeIncludes] <mode>= file.
    bool apply(const std::string &rel, bool required = true)
    {
        std::string path = mod_file(rel);
        if (path.empty()) {
            if (required) fprintf(stderr, "%s: %s is missing (skipped)\n", log_tag, rel.c_str());
            return false;
        }
        Ini code;
        code.load(path);
        std::string include = code.get("GameModeIncludes", mode);
        code.remove("GameModeIncludes");
        replace_objects(code);
        consolidate(code);
        applied.push_back(rel);
        if (!include.empty()) apply(join_path(code_dir, include));
        return true;
    }
};

// name=value,... choices into states.
void take_choices(const std::string &list, std::map<std::string, std::string> &states)
{
    for (const std::string &item : split(list, ',')) {
        size_t eq = item.find('=');
        if (eq != std::string::npos) states[lower(trim(item.substr(0, eq)))] = trim(item.substr(eq + 1));
    }
}
void take_forced(const Ini &maps, const std::string &section, std::map<std::string, std::string> &states)
{
    if (section.empty()) return;
    const Ini::Section *s = maps.find(section);
    if (!s) { fprintf(stderr, "%s: forced options [%s] missing\n", log_tag, section.c_str()); return; }
    for (const auto &kv : s->keys) states[lower(kv.first)] = kv.second;
}

std::string out_name = "spawnmap.ini";

// The mod's own settings (mod.ini [Game Modes]) and its client's files: the maps list and the lobby's options.
struct ModFiles {
    const std::string G = "Game Modes";
    Ini mod, defs, maps, options;
    bool client = true;
    std::string maps_rel, options_rel, code_dir;
    void load(const char *root)
    {
        std::string mi = mod_file_in(root, "mod.ini");
        if (!mi.empty()) mod.load(mi);
        client = mod.get(G, "Client").empty() || truthy(mod.get(G, "Client"));
        code_dir = mod.get(G, "CodeDir", "INI/Map Code");
        if (!client) return;
        std::string d = mod_file_in(root, "Resources/ClientDefinitions.ini");
        if (!d.empty()) defs.load(d);
        maps_rel = mod.get(G, "MapsIni", defs.get("Settings", "MPMapsPath", d.empty() ? "" : "INI/MPMaps.ini"));
        options_rel = mod.get(G, "GameOptionsIni", d.empty() ? "" : "Resources/GameOptions.ini");
        std::string mp = mod_file_in(root, maps_rel), op = mod_file_in(root, options_rel);
        if (!mp.empty()) maps.load(mp);
        if (!op.empty()) options.load(op);
        if (mp.empty()) maps_rel.clear();
        if (op.empty()) options_rel.clear();
    }
};

// The player's choice (ra2port::set_game_mode_choice): the settings' mode_yr:<mod> and options_yr:<mod>.
std::string chosen_mode, chosen_options;

}  // namespace

// Whether a skirmish or multiplayer map would be merged with a game mode (a mod with mod.ini [Game Modes] or a
// CnCNet client's files): Read_Scenario_INI reads the map only then (yr/glue/yr_game_mode.cpp).
extern "C" bool ra2port_game_modes_active(void)
{
    if (!ra2port::mod_dir()) return false;
    const char *env = getenv("RA2_NATIVE_GAME_MODE");
    if (env && !strcasecmp(env, "none")) return false;
    Ini mod;
    std::string mi = mod_file("mod.ini");
    if (!mi.empty()) mod.load(mi);
    bool client = !mod.find("Game Modes") || mod.get("Game Modes", "Client").empty() || truthy(mod.get("Game Modes", "Client"));
    if (!mod.get("Game Modes", "Code").empty() || !mod.get("Game Modes", "Default").empty()) return true;
    return client && !mod_file("Resources/ClientDefinitions.ini").empty();
}

// The map name (as the game opens it) and its text, data/size, merged with the mod's game mode: the game path of
// the merged scenario (spawnmap.ini in the write folder, as the client names it), or NULL to read the map as it is.
// skirmish: a skirmish (else a multiplayer game: MultiplayerGlobalCode.ini, the lobby's [MultiplayerGameLobby]).
extern "C" const char *ra2port_scenario_overlay(const char *name, const char *data, int size, int skirmish)
{
    if (!name || !data || size <= 0 || !ra2port::mod_dir()) return nullptr;
    if (!strcasecmp(base_of(map_key(name)).c_str(), "spawnmap")) return nullptr;   // already merged
    ModFiles mf;
    mf.load(ra2port::mod_dir());
    const Ini &mod = mf.mod, &maps = mf.maps, &options = mf.options;
    const std::string &G = mf.G;
    bool client = mf.client;
    const std::string &options_rel = mf.options_rel, &code_dir = mf.code_dir;

    // The mode: the environment's, the player's (Options > Enhancements > Mod settings), mod.ini's, else the maps list's first.
    std::string mode;
    const char *env = getenv("RA2_NATIVE_GAME_MODE");
    if (env && *env) mode = env;
    else if (!chosen_mode.empty()) mode = chosen_mode;
    if (!strcasecmp(mode.c_str(), "none")) return nullptr;
    bool mode_asked = !mode.empty() || !mod.get(G, "Default").empty();
    if (mode.empty()) mode = mod.get(G, "Default");
    if (mode.empty() && maps.find("GameModes") && !maps.find("GameModes")->keys.empty()) mode = trim(maps.find("GameModes")->keys[0].second);
    if (!strcasecmp(mode.c_str(), "none")) return nullptr;

    // The map's entry in the maps list (its path, else its file name).
    std::string key = map_key(name), map_section;
    if (const Ini::Section *mm = maps.find("MultiMaps")) {
        for (int pass = 0; pass < 2 && map_section.empty(); ++pass)
            for (const auto &kv : mm->keys) {
                std::string k = map_key(trim(kv.second));
                if (pass == 0 ? k == key : base_of(k) == base_of(key)) { map_section = trim(kv.second); break; }
            }
    }
    if (!map_section.empty() && !mode_asked) {
        // A map that does not list the mode is played in its first (the client offers it only under its modes).
        std::vector<std::string> modes = split(maps.get(map_section, "GameModes"), ',');
        bool listed = modes.empty();
        for (const std::string &m : modes) if (!strcasecmp(m.c_str(), mode.c_str())) listed = true;
        if (!listed) mode = modes[0];
    }
    std::string mode_section;
    if (const Ini::Section *gm = maps.find("GameModes"))
        for (const auto &kv : gm->keys) if (!strcasecmp(trim(kv.second).c_str(), mode.c_str())) mode_section = trim(kv.second);
    if (!mode_section.empty()) mode = mode_section;

    Ini map;
    map.parse(data, (size_t)size);
    Merger m{map, mode, code_dir};

    // 1, 2: the mode's code and the global code.
    std::string extra = mod.get(G, "Code");
    if (!mode.empty() && (client || extra.empty())) {
        std::string file = maps.get(mode, "MapCodeININame", mode + ".ini");
        m.apply(join_path(code_dir, file), client);
    }
    if (client) {
        m.apply(join_path(code_dir, "GlobalCode.ini"), false);
        if (!skirmish) m.apply(join_path(code_dir, "MultiplayerGlobalCode.ini"), false);
    }
    for (const std::string &f : split(extra, ',')) m.apply(f);

    // 3, 4: the lobby's options.
    std::vector<std::string> chosen;
    if (!options_rel.empty()) {
        std::string lobby = skirmish ? "SkirmishLobby" : "MultiplayerGameLobby";
        std::vector<std::string> boxes = split(options.get(lobby, "CheckBoxes"), ',');
        std::vector<std::string> drops = split(options.get(lobby, "DropDowns"), ',');
        std::map<std::string, std::string> states;
        for (const std::string &b : boxes) states[lower(b)] = options.get(b, (!skirmish && !options.get(b, "CheckedMP").empty()) ? "CheckedMP" : "Checked", "false");
        for (const std::string &d : drops) states[lower(d)] = options.get(d, "DefaultIndex", "0");
        take_choices(mod.get(G, "Options"), states);
        take_choices(chosen_options, states);
        if (const char *o = getenv("RA2_NATIVE_GAME_OPTIONS")) take_choices(o, states);
        take_forced(maps, maps.get(mode, "ForcedOptions"), states);
        if (!map_section.empty()) take_forced(maps, maps.get(map_section, "ForcedOptions"), states);
        for (const std::string &b : boxes) {
            std::string path = options.get(b, "CustomIniPath");
            if (path.empty()) continue;
            bool checked = truthy(states[lower(b)]);
            if (checked == truthy(options.get(b, "Reversed"))) continue;
            if (m.apply(path)) chosen.push_back(b);
        }
        for (const std::string &d : drops) {
            if (lower(options.get(d, "DataWriteMode")) != "mapcode") continue;
            std::vector<std::string> items = split(options.get(d, "Items"), ',');
            int at = atoi(states[lower(d)].c_str());
            if (at < 0 || at >= (int)items.size()) continue;
            if (m.apply(items[at])) chosen.push_back(d + "=" + std::to_string(at));
        }
    }
    if (m.applied.empty()) {
        fprintf(stderr, "%s: %s: nothing to merge\n", log_tag, name);
        return nullptr;
    }

    // [MultiplayerDialogSettings] first, as the client writes it.
    for (size_t i = 0; i < map.sections.size(); ++i)
        if (!strcasecmp(map.sections[i].name.c_str(), "MultiplayerDialogSettings") && i) {
            Ini::Section s = map.sections[i];
            map.sections.erase(map.sections.begin() + i);
            map.sections.insert(map.sections.begin(), s);
            map.reindex();
            break;
        }

    char host[4096];
    ra2port::host_path_write(out_name.c_str(), host, sizeof host);
    FILE *f = fopen(host, "wb");
    if (!f) { fprintf(stderr, "%s: cannot write %s\n", log_tag, host); return nullptr; }
    std::string text = map.text();
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
    char back[4096];
    ra2port::host_path(out_name.c_str(), back, sizeof back);
    if (strcmp(back, host) != 0) {
        fprintf(stderr, "%s: %s is read from %s, not the merged %s: map read as it is\n", log_tag, out_name.c_str(), back, host);
        return nullptr;
    }
    std::string files;
    for (const std::string &a : m.applied) files += (files.empty() ? "" : ", ") + a;
    std::string opts;
    for (const std::string &c : chosen) opts += (opts.empty() ? "" : ",") + c;
    fprintf(stderr, "%s: %s (%s%s%s): mode \"%s\": merged %s; %d keys set -> %s\n", log_tag, name,
            skirmish ? "skirmish" : "multiplayer", map_section.empty() ? "" : ", ", map_section.c_str(), mode.c_str(),
            files.c_str(), m.keys_set, host);
    if (!opts.empty()) fprintf(stderr, "%s: options: %s\n", log_tag, opts.c_str());
    return out_name.c_str();
}

// The running mod's client maps (lane C16): the maps list's [MultiMaps] (MPMapsPath= of ClientDefinitions.ini, or
// mod.ini [Game Modes] MapsIni=) whose <path>.map the mod has, coop missions (IsCoopMission=) left out, for the
// game's skirmish and multiplayer map list (yr/glue/yr_game_mode.cpp, Read_Scenario_Descriptions). The client's
// mods (Red Resurrection, Mental Omega) keep their maps there rather than in the game's MISSIONSMD.PKT. index from
// 0: false past the last. file: the map's game path ("Maps\Standard\x.map"); description: its Description= ("" when
// unset); min/max players: MinPlayers=/MaxPlayers= when set (else left).
extern "C" bool ra2port_mod_map(int index, char *file, int file_size, char *description, int desc_size, int *min_players,
                                int *max_players)
{
    struct Entry { std::string file, description; int min, max; };
    static std::vector<Entry> list;
    static std::string loaded_for;
    static bool loaded = false;
    const char *root = ra2port::mod_dir();
    if (!root || index < 0) return false;
    if (!loaded || loaded_for != root) {
        loaded = true;
        loaded_for = root;
        list.clear();
        ModFiles mf;
        mf.load(root);
        int skipped = 0, coop = 0;
        if (const Ini::Section *mm = mf.client ? mf.maps.find("MultiMaps") : nullptr) {
            for (const auto &kv : mm->keys) {
                std::string section = trim(kv.second);
                if (section.empty()) continue;
                if (truthy(mf.maps.get(section, "IsCoopMission"))) { ++coop; continue; }
                std::string rel = section + ".map";
                if (mod_file(rel).empty()) { ++skipped; continue; }
                bool dup = false;
                for (const Entry &e : list) dup = dup || !strcasecmp(e.file.c_str(), rel.c_str());
                if (dup) continue;
                std::string mn = mf.maps.get(section, "MinPlayers"), mx = mf.maps.get(section, "MaxPlayers");
                for (char &c : rel) if (c == '/') c = '\\';
                list.push_back({rel, mf.maps.get(section, "Description"), mn.empty() ? 0 : atoi(mn.c_str()),
                                mx.empty() ? 0 : atoi(mx.c_str())});
            }
        }
        if (!list.empty() || skipped)
            fprintf(stderr, "%s: %zu maps from the client's maps list %s (%d listed without their .map, %d coop missions left out)\n",
                    log_tag, list.size(), mf.maps_rel.c_str(), skipped, coop);
    }
    if (index >= (int)list.size()) return false;
    const Entry &e = list[(size_t)index];
    snprintf(file, (size_t)file_size, "%s", e.file.c_str());
    snprintf(description, (size_t)desc_size, "%s", e.description.c_str());
    if (e.min > 0 && min_players) *min_players = e.min;
    if (e.max > 0 && max_players) *max_players = e.max;
    return true;
}

// The running mod's campaign list (lane C16): the battle INI its CnCNet client offers single player missions from
// (ClientDefinitions.ini [Settings] BattleFSFileName=, below INI/; else INI/SPMaps.ini), as a game path
// ("INI\SPMaps.ini"), for Init_Campaigns (yr/glue/yr_mod_campaign.cpp). Red Resurrection's client starts its
// campaigns from it (a [Battles] list in BATTLEMD.INI's form: header entries with an empty Scenario=, then each
// mission); its mapsmd03.mix blanks the game's own campaign maps. false: no mod, no client (mod.ini [Game Modes]
// Client=no) or no such file.
extern "C" bool ra2port_mod_battle_ini(char *path, int path_size)
{
    const char *root = ra2port::mod_dir();
    if (!root || !path || path_size <= 0) return false;
    Ini mod;
    std::string mi = mod_file_in(root, "mod.ini");
    if (!mi.empty()) mod.load(mi);
    std::string client = mod.get("Game Modes", "Client");
    if (!client.empty() && !truthy(client)) return false;
    Ini defs;
    std::string d = mod_file_in(root, "Resources/ClientDefinitions.ini");
    if (!d.empty()) defs.load(d);
    std::vector<std::string> tries;
    std::string named = defs.get("Settings", "BattleFSFileName");
    if (!named.empty()) tries.push_back(join_path("INI", named));
    tries.push_back("INI/SPMaps.ini");
    for (std::string rel : tries) {
        if (mod_file_in(root, rel).empty()) continue;
        for (char &c : rel) if (c == '/') c = '\\';
        snprintf(path, (size_t)path_size, "%s", rel.c_str());
        return true;
    }
    return false;
}

namespace ra2port {

void set_game_mode_choice(const std::string &mode, const std::string &options)
{
    chosen_mode = trim(mode);
    chosen_options = options;
    if (!chosen_mode.empty() || !chosen_options.empty())
        fprintf(stderr, "%s: chosen mode \"%s\", options \"%s\" (Options > Enhancements > Mod settings)\n", log_tag,
                chosen_mode.empty() ? "(default)" : chosen_mode.c_str(), chosen_options.c_str());
}

// What the Mod settings page offers for a mod: the maps list's [GameModes] (mod.ini [Game Modes] Default= alone when
// the mod has no client), and the skirmish lobby's options that change the map, as the client labels them.
GameModesInfo game_modes(const std::string &mod_folder)
{
    GameModesInfo info;
    ModFiles files;
    files.load(mod_folder.c_str());
    const Ini &maps = files.maps, &options = files.options;
    if (const Ini::Section *gm = maps.find("GameModes")) {
        for (const auto &kv : gm->keys) {
            std::string name = trim(kv.second);
            if (name.empty()) continue;
            bool dup = false;
            for (const GameModeInfo &m : info.modes) dup = dup || !strcasecmp(m.name.c_str(), name.c_str());
            if (dup) continue;
            GameModeInfo m;
            m.name = name;
            m.label = maps.get(name, "UIName", name);
            std::string forced = maps.get(name, "ForcedOptions");
            if (const Ini::Section *f = forced.empty() ? nullptr : maps.find(forced))
                for (const auto &fk : f->keys) m.forced.push_back({fk.first, fk.second});
            info.modes.push_back(m);
        }
    }
    if (info.modes.empty() && maps.find("MultiMaps")) {
        // Newer clients' maps lists (Red Resurrection's) have no [GameModes]: the modes are those the maps name in
        // GameModes=, in the order first named, each with its own section ([Standard] MapCodeININame=).
        for (const auto &kv : maps.find("MultiMaps")->keys) {
            for (const std::string &name : split(maps.get(trim(kv.second), "GameModes"), ',')) {
                bool dup = false;
                for (const GameModeInfo &m : info.modes) dup = dup || !strcasecmp(m.name.c_str(), name.c_str());
                if (dup || !maps.find(name)) continue;
                GameModeInfo m;
                m.name = maps.find(name)->name;
                m.label = maps.get(name, "UIName", m.name);
                std::string forced = maps.get(name, "ForcedOptions");
                if (const Ini::Section *f = forced.empty() ? nullptr : maps.find(forced))
                    for (const auto &fk : f->keys) m.forced.push_back({fk.first, fk.second});
                info.modes.push_back(m);
            }
        }
    }
    std::string def = files.mod.get(files.G, "Default");
    if (info.modes.empty() && !def.empty() && strcasecmp(def.c_str(), "none") != 0) {
        GameModeInfo m;
        m.name = m.label = def;
        info.modes.push_back(m);
    }
    if (info.modes.empty() || files.options_rel.empty()) return info;

    // The lobby's labels: a check box's Text=; a drop-down's is its label's (lblCredits for cmbCredits), else its
    // OptionName=. Hidden controls (Visible=0) are left out.
    auto visible = [&](const std::string &c) {
        std::string v = lower(trim(options.get(c, "Visible", "true")));
        return !(v == "0" || v == "false" || v == "no");
    };
    for (const std::string &b : split(options.get("SkirmishLobby", "CheckBoxes"), ',')) {
        if (options.get(b, "CustomIniPath").empty() || !visible(b)) continue;
        GameOptionInfo o;
        o.name = b;
        o.label = options.get(b, "Text", options.get(b, "OptionName", b));
        o.tooltip = options.get(b, "ToolTip");
        o.checkbox = true;
        o.def = truthy(options.get(b, "Checked", "false")) ? "true" : "false";
        info.options.push_back(o);
    }
    for (const std::string &d : split(options.get("SkirmishLobby", "DropDowns"), ',')) {
        if (lower(options.get(d, "DataWriteMode")) != "mapcode" || !visible(d)) continue;
        GameOptionInfo o;
        o.name = d;
        std::string lbl = "lbl" + (d.size() > 3 ? d.substr(3) : d);
        o.label = options.get(lbl, "Text", options.get(d, "OptionName", d));
        o.tooltip = options.get(d, "ToolTip");
        o.checkbox = false;
        std::vector<std::string> items = split(options.get(d, "Items"), ',');
        std::vector<std::string> labels = split(options.get(d, "ItemLabels"), ',');
        for (size_t i = 0; i < items.size(); ++i) {
            std::string l = i < labels.size() ? labels[i] : items[i];
            size_t slash = l.find_last_of("\\/");
            if (i >= labels.size() && slash != std::string::npos) l = l.substr(slash + 1);
            o.items.push_back(l);
        }
        if (o.items.empty()) continue;
        int at = atoi(options.get(d, "DefaultIndex", "0").c_str());
        if (at < 0 || at >= (int)o.items.size()) at = 0;
        o.def = std::to_string(at);
        info.options.push_back(o);
    }
    // A mode's forced options, kept for the options listed (values as the client reads them).
    for (GameModeInfo &m : info.modes) {
        std::vector<std::pair<std::string, std::string>> kept;
        for (const auto &f : m.forced)
            for (const GameOptionInfo &o : info.options)
                if (!strcasecmp(o.name.c_str(), f.first.c_str()))
                    kept.push_back({o.name, o.checkbox ? (truthy(f.second) ? "true" : "false") : trim(f.second)});
        m.forced = kept;
    }
    return info;
}

}  // namespace ra2port
