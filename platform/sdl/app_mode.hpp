// SPDX-License-Identifier: GPL-3.0-or-later
// The app mode of the SDL host (packaging/README.md): what RA2.app adds to the
// plain ra2-native binary when it is launched from Finder (and, later, the iOS app).
//   - First-run setup: the user picks the installed game folder (validated:
//     its MIX files), and the supported game.exe is located (the folder's own,
//     or one the user picks when the folder carries another build). The choice
//     is kept in the settings folder (hostos::settings_dir; on the Mac
//     ~/Library/Application Support/RA2Native/settings).
//   - Writes (RA2.INI, saved games) go to hostos::game_write_dir (on the Mac
//     ~/Library/Application Support/RA2Native/Game), never into the installation.
//   - stdout/stderr go to hostos::log_dir()/ra2-native.log (on the Mac
//     ~/Library/Logs/RA2Native/ra2-native.log).
//   - A trap (unrecovered code reached) or a fault shows a dialog naming the
//     function and the log, instead of a silent exit.
// Included once, by main.cpp. Platform services (paths, the crash dialog's new
// process, the file manager) come from host_os.hpp (Scout1247): no Apple-only
// calls here.
#pragma once
#include <SDL3/SDL.h>
#include <cxxabi.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include "ra2port/backtrace_port.hpp"   // <execinfo.h>, or its Android stand-in
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <ctype.h>
#include <limits.h>
#include <time.h>
#include <unistd.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "ra2port/game_builds.hpp"
#include "game_files.hpp"
#include "host_os.hpp"

namespace app {

// The supported game.exe (AGENTS.md "Fixed constraints"; the same check as
// port/src/original_image.cpp, which reads its data).
using ra2build::kTargetSize;
using ra2build::kTargetSha256;

std::string support_dir() { return hostos::settings_dir(); }
std::string game_write_dir() { return hostos::game_write_dir(); }
std::string log_dir() { return hostos::log_dir(); }
std::string settings_path()
{
    // RA2_NATIVE_SETTINGS: another settings file (tests of the first run).
    const char *s = getenv("RA2_NATIVE_SETTINGS");
    return s && *s ? s : support_dir() + "/settings";
}

void make_dirs(std::string const &path)
{
    for (size_t i = 1; i <= path.size(); ++i) {
        // Windows' folders (%LOCALAPPDATA%\RA2Native\Logs) also part at '\\': with '/' alone
        // the Logs folder was never made and the log file never opened (lane C15d).
#if defined(_WIN32)
        bool separator = path[i] == '/' || path[i] == '\\';
        if (i == 2 && path[1] == ':') continue;   // "C:" itself
#else
        bool separator = path[i] == '/';
#endif
        if (i == path.size() || separator) mkdir(path.substr(0, i).c_str(), 0755);
    }
}
bool is_dir(std::string const &path) { return gamefiles::is_dir(path); }
bool is_file(std::string const &path) { return gamefiles::is_file(path); }

std::string exe_path() { return hostos::executable_path(); }
// Launched as an app (RA2.app's executable, Contents/MacOS/; the iOS app).
bool in_bundle() { return hostos::launched_as_app(); }

// ---- settings: "key=value" lines ---------------------------------------
std::string trim(std::string const &text)
{
    size_t a = text.find_first_not_of(" \t"), b = text.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : text.substr(a, b - a + 1);
}
struct Settings {
    std::map<std::string, std::string> values;
    std::string get(const char *key) const
    {
        auto i = values.find(key);
        return i == values.end() ? "" : i->second;
    }
    void load()
    {
        FILE *f = fopen(settings_path().c_str(), "r");
        if (!f) return;
        char line[4096];
        while (fgets(line, sizeof line, f)) {
            size_t n = strlen(line);
            while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
            if (!*line || *line == '#') continue;
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            values[trim(line)] = trim(eq + 1);     // (spaces around a hand-edited '=' allowed)
        }
        fclose(f);
    }
    void save() const
    {
        std::string path = settings_path();
        size_t slash = path.rfind('/');
        if (slash != std::string::npos) make_dirs(path.substr(0, slash));
        // The file is the player's to edit too (lane P106; docs/PLAYING.md "The settings file"): its
        // comments, blank lines and order are kept, each key's line gets the current value, a key
        // no longer set loses its line and new keys follow at the end.
        std::vector<std::string> out;
        std::map<std::string, bool> written;
        if (FILE *old = fopen(path.c_str(), "r")) {
            char line[4096];
            while (fgets(line, sizeof line, old)) {
                std::string l = line;
                while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
                size_t eq = l.find('=');
                if (l.empty() || l[0] == '#' || eq == std::string::npos) { out.push_back(l); continue; }
                std::string key = trim(l.substr(0, eq));
                auto it = values.find(key);
                if (it == values.end() || written[key]) continue;
                out.push_back(key + "=" + it->second);
                written[key] = true;
            }
            fclose(old);
        } else {
            out.push_back("# RA2 settings: key=value lines (docs/PLAYING.md, \"The settings file\"). Edit with the app closed.");
        }
        for (auto const &kv : values)
            if (!written[kv.first]) out.push_back(kv.first + "=" + kv.second);
        std::string tmp = path + ".tmp";
        FILE *f = fopen(tmp.c_str(), "w");
        if (!f) return;
        for (std::string const &l : out) fprintf(f, "%s\n", l.c_str());
        fclose(f);
        rename(tmp.c_str(), path.c_str());
    }
};

// ---- the installation ---------------------------------------------------
// A file in dir by name, any case (installations differ: RA2.MIX, ra2.mix): game_files.hpp.
std::string find_file(std::string const &dir, const char *name) { return gamefiles::find_file(dir, name); }
// The game this host is built for (lane Y2): yr-native's host is compiled with RA2_NATIVE_YR and
// reads gamemd.exe (ra2port/game_builds.hpp); the RA2 game's reads game.exe.
#ifdef RA2_NATIVE_YR
constexpr ra2build::Game kHostGame = ra2build::Game::yr;
#else
constexpr ra2build::Game kHostGame = ra2build::Game::ra2;
#endif
// The MIX files a base Red Alert 2 installation has: the missing ones, or "" (game_files.hpp).
std::string missing_mix(std::string const &dir, ra2build::Game game = kHostGame) { return gamefiles::missing_mix(dir, game); }

// The settings key of a game.exe chosen elsewhere: one per game, since the combined app's two
// engines share the settings file (lane Y5).
constexpr const char *kExeKey = kHostGame == ra2build::Game::yr ? "yr_game_exe" : "game_exe";
using gamefiles::Exe;
// Why the last checked game.exe was refused (ra2build::classify; game_files.hpp).
using gamefiles::exe_reason;
Exe check_exe(std::string const &path, std::string &digest, long long &size, ra2build::Game game = kHostGame)
{
    return gamefiles::check_exe(path, digest, size, game);
}

// ---- dialogs (SDL: NSAlert and NSOpenPanel on macOS) --------------------
// RA2_NATIVE_SETUP_ANSWERS (tests of the first run without a person): the
// answers in order, separated by '|': a button number for each message box, a
// path for each file or folder dialog ("" cancels). Every dialog is logged.
bool scripted_answer(std::string &answer)
{
    static std::vector<std::string> answers;
    static bool loaded = false;
    static size_t next = 0;
    const char *s = getenv("RA2_NATIVE_SETUP_ANSWERS");
    if (!s) return false;
    if (!loaded) {
        loaded = true;
        std::string all = s;
        size_t start = 0;
        for (;;) {
            size_t bar = all.find('|', start);
            answers.push_back(all.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
            if (bar == std::string::npos) break;
            start = bar + 1;
        }
    }
    answer = next < answers.size() ? answers[next++] : "";
    return true;
}

int ask(const char *title, std::string const &message, std::vector<const char *> const &buttons, bool warning = false)
{
    // SDL lays buttons out right to left on macOS: the first is the default.
    std::vector<SDL_MessageBoxButtonData> data;
    for (size_t i = 0; i < buttons.size(); ++i) {
        SDL_MessageBoxButtonData b = {};
        b.buttonID = (int)i;
        b.text = buttons[i];
        if (i == 0) b.flags |= SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT;
        if (i + 1 == buttons.size() && buttons.size() > 1) b.flags |= SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT;
        data.push_back(b);
    }
    SDL_MessageBoxData box = {};
    box.flags = warning ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION;
    box.title = title;
    box.message = message.c_str();
    box.numbuttons = (int)data.size();
    box.buttons = data.data();
    int pressed = -1;
    std::string answer;
    if (scripted_answer(answer)) pressed = answer.empty() ? -1 : atoi(answer.c_str());
    else if (!SDL_ShowMessageBox(&box, &pressed)) fprintf(stderr, "app: message box: %s\n", SDL_GetError());
    std::string flat = message;
    for (char &c : flat) if (c == '\n') c = ' ';
    fprintf(stderr, "app: dialog \"%s\" -> %s\n", flat.c_str(), pressed >= 0 && pressed < (int)buttons.size() ? buttons[pressed] : "(closed)");
    return pressed;
}

struct Pick { bool done = false; std::string path; };
void SDLCALL picked(void *user, const char *const *files, int)
{
    Pick *p = (Pick *)user;
    if (files && files[0]) p->path = files[0];
    else if (!files) fprintf(stderr, "app: file dialog: %s\n", SDL_GetError());
    p->done = true;
}
std::string wait_pick(Pick &p)
{
    while (!p.done) {
        SDL_Event e;
        SDL_WaitEventTimeout(&e, 50);
    }
    return p.path;
}
// Where the folder picker first opens, and where the app keeps its own files (the setup
// question's wording). Windows (lane C7): the system's default folder; SDL's Windows
// dialog splits a Mac path into a folder and a file name.
#if defined(_WIN32)
const char *const kDefaultFolder = nullptr;
const char kOwnFiles[] = "in your AppData folder";
#elif defined(__linux__)
// Linux (lane L1): the home folder (games live anywhere there: Steam's library, Wine
// prefixes); the app's own files are host_linux.cpp's XDG data folder.
const char *const kDefaultFolder = getenv("HOME");
const char kOwnFiles[] = "in ~/.local/share/RA2Native";
#else
const char *const kDefaultFolder = "/Applications";
const char kOwnFiles[] = "in your Library";
#endif
std::string pick_folder(std::string const &start)
{
    Pick p;
    std::string answer;
    if (scripted_answer(answer)) p.path = answer, p.done = true;
    else SDL_ShowOpenFolderDialog(picked, &p, nullptr, start.empty() ? kDefaultFolder : start.c_str(), false);
    std::string path = wait_pick(p);
    fprintf(stderr, "app: folder chosen: %s\n", path.empty() ? "(cancelled)" : path.c_str());
    return path;
}
std::string pick_exe(std::string const &start)
{
    Pick p;
    static const SDL_DialogFileFilter filters[] = {{"Windows programs (game.exe)", "exe"}, {"All files", "*"}};
    std::string answer;
    if (scripted_answer(answer)) p.path = answer, p.done = true;
    else SDL_ShowOpenFileDialog(picked, &p, nullptr, filters, 2, start.c_str(), false);
    std::string path = wait_pick(p);
    fprintf(stderr, "app: file chosen: %s\n", path.empty() ? "(cancelled)" : path.c_str());
    return path;
}

const char *const kTitle = kHostGame == ra2build::Game::yr ? "Yuri's Revenge" : "Red Alert 2";
// The disclaimer on the first-launch prompts (lane P98; the release README and docs/PLAYING.md carry the same words).
const char *const kDisclaimer =
    "\n\nRA2 is an unofficial native port, not affiliated with or endorsed by Electronic Arts. \"Command & Conquer\" and "
    "\"Red Alert\" are trademarks of Electronic Arts Inc. No game data is included: you need your own legally obtained "
    "copy (version 1.006, or the Steam or EA app Ultimate Collection).";

// First-run setup (and every start: the saved choice is checked again).
// Returns false when the user quits. RA2_NATIVE_SETUP=1 (or --setup) asks for
// the folder even when one is saved.
bool setup(Settings &settings, bool force, std::string &data_dir, std::string &game_exe)
{
    std::string dir = settings.get("data_dir");
    std::string note;
    if (!force && !dir.empty() && !is_dir(dir))
        note = "The game folder chosen before is not available:\n" + dir + "\n(Is its drive connected?)\n\n";
    while (force || dir.empty() || !is_dir(dir) || !missing_mix(dir).empty()) {
        if (!force && is_dir(dir) && note.empty())
            note = dir + "\nno longer looks like a Red Alert 2 folder (missing " + missing_mix(dir) + ").\n\n";
        force = false;
        int b = ask(kTitle, note + "Choose the folder where Red Alert 2 is installed (it holds ra2.mix and game.exe).\n\n"
                    "The game reads its files from there and never changes them; settings and saved games are "
                    "kept " + std::string(kOwnFiles) + "." + kDisclaimer, {"Choose Folder…", "Quit"});
        if (b != 0) return false;
        std::string chosen = pick_folder(is_dir(dir) ? dir : "");
        if (chosen.empty()) return false;
        // A trailing separator goes (Windows: either kind, not a drive's root "D:\").
        while (chosen.size() > 1 && (chosen.back() == '/' || chosen.back() == '\\') && chosen[chosen.size() - 2] != ':')
            chosen.pop_back();
        dir = chosen;
        std::string missing = missing_mix(dir);
        note = missing.empty() ? "" : dir + "\ndoes not look like a Red Alert 2 installation: " + missing +
                                          (missing.find(',') != std::string::npos ? " are" : " is") + " missing.\n\n";
        if (!missing.empty()) {
            force = true;
            dir.clear();
        }
    }
    data_dir = dir;
    settings.values["data_dir"] = dir;

    // game.exe: the one chosen before, else the folder's own, else ask.
    std::string digest;
    long long size = 0;
    std::string exe = settings.get(kExeKey);
    if (!exe.empty() && check_exe(exe, digest, size) == Exe::supported) {
        game_exe = exe;
        settings.save();
        return true;
    }
    std::string installed = find_file(dir, ra2build::exe_name(kHostGame));
    Exe state = check_exe(installed, digest, size);
    if (state == Exe::supported) {
        game_exe = installed;
        settings.values.erase(kExeKey);
        settings.save();
        return true;
    }
    auto bytes = [](long long n) {
        std::string digits = std::to_string(n), out;
        for (size_t i = 0; i < digits.size(); ++i) {
            if (i && (digits.size() - i) % 3 == 0) out += ',';
            out += digits[i];
        }
        return out + " bytes";
    };
    std::string sizes = bytes(size);
    std::string why = state == Exe::missing
        ? "There is no game.exe in\n" + dir + "\n\n"
        : "The game.exe in this folder is a build of Red Alert 2 the native game cannot read (" + sizes + ", SHA-256 " +
              digest.substr(0, 16) + "…: " + exe_reason() + ").\n\n" +
              ra2build::refusal_advice(kHostGame, digest) + "\n\n";
    std::string supported = std::string("The native game reads its tables and dialogs from ") +
                            ra2build::supported_builds_text(kHostGame) +
                            ". Any other build is refused: its data may sit at other addresses, and reading it there "
                            "would give wrong tables.\n\nIf you have a supported game.exe elsewhere (for example a "
                            "backup), choose it. Otherwise the game cannot start.";
    for (;;) {
        int b = ask(kTitle, why + supported, {"Choose game.exe…", "Quit"}, true);
        if (b != 0) return false;
        std::string chosen = pick_exe(dir);
        if (chosen.empty()) return false;
        Exe c = check_exe(chosen, digest, size);
        if (c == Exe::supported) {
            game_exe = chosen;
            settings.values[kExeKey] = chosen;
            settings.save();
            return true;
        }
        sizes = bytes(size);
        why = c == Exe::missing ? chosen + "\ncannot be read.\n\n"
                                : chosen + "\nis not a supported game.exe either (" + sizes + ", SHA-256 " +
                                      digest.substr(0, 16) + "…: " + exe_reason() + ").\n\n" +
                                      ra2build::refusal_advice(kHostGame, digest) + "\n\n";
    }
}

// ---- iOS: the game files imported once into the app (Scout1247) ----------
// The import itself is in game_files.hpp (shared with the combined app's launcher, lane P106).
// The one-game app (RA2_NATIVE_ENGINE, lanes Y8/Y9): each game's import takes both games' files,
// links what it has already and keeps the files imported before.
#ifdef RA2_NATIVE_ENGINE
constexpr bool kImportBothGames = true;
#else
constexpr bool kImportBothGames = false;
#endif

std::string game_data_dir() { return support_dir() + "/GameData"; }

// The imported files are complete (for this game, or the given one): "" or why not.
std::string imported_problem(std::string const &dir, ra2build::Game game = kHostGame)
{
    return gamefiles::imported_problem(dir, game);
}

// The one-game app (lane Y9): the other game's files are complete in GameData, so declining this
// game's import can go back to the other game (main.cpp). False where files are not imported.
bool other_game_ready()
{
    if (!hostos::imports_game_files()) return false;
    return imported_problem(game_data_dir(), kHostGame == ra2build::Game::yr ? ra2build::Game::ra2 : ra2build::Game::yr).empty();
}

// A start after an import that stopped between its two renames: the previous files put back.
void recover_import() { gamefiles::recover_import(game_data_dir()); }

// Copies the wanted files of source into GameData; "" or the reason it failed
// (the previous files are kept then).
std::string import_game_files(std::string source)
{
    // Android (lane A1; host_android.cpp): the picker's copy of the chosen folder, in the app's own files. Its files
    // are moved into GameData and the copy is removed, whatever the import's outcome.
    std::string staged = support_dir() + "/ImportSource";
    bool own_copy = source == staged;
    std::string error = gamefiles::import_game_files(source, support_dir(), game_data_dir(), kHostGame, kImportBothGames,
                                                     hostos::exclude_from_backup, own_copy);
    if (own_copy) gamefiles::remove_tree(staged);
    return error;
}

// Where the import's folder might be, in its prompt (Android: lane A1).
#ifdef __ANDROID__
#define RA2_IMPORT_WHERE "for example copied to this device's Download folder or on a USB drive"
#define RA2_IMPORT_WHERE_TAIL "copied to this device's Download folder or on a USB drive"
#else
#define RA2_IMPORT_WHERE "for example on a Mac shared in Files or copied to On My iPhone"
#define RA2_IMPORT_WHERE_TAIL "a Mac shared in Files or copied to On My iPhone"
#endif
struct ImportPick { bool done = false; std::string path, error; };
void import_picked(void *user, const char *path)
{
    ImportPick *p = (ImportPick *)user;
    // The picker's folder is readable only during this call: the copy runs here.
    if (path && *path) {
        p->path = path;
        p->error = import_game_files(path);
    }
    p->done = true;
}

// The setup of an app that imports the game files (hostos::imports_game_files:
// iOS). RA2_NATIVE_IMPORT=<folder> (tests) imports from that folder without the
// picker. Returns false when the user gives up.
bool setup_imported(void *native_window, bool force, std::string &data_dir, std::string &game_exe)
{
    recover_import();
    std::string dir = game_data_dir();
    const char *scripted = getenv("RA2_NATIVE_IMPORT");
    if (scripted && *scripted && (force || !imported_problem(dir).empty())) {
        // A relative folder is in the app's Documents (a device test copies the files
        // there: xcrun devicectl device copy to ... --destination "Documents/<folder>").
        std::string source = scripted;
        if (source[0] != '/') {
            std::string writes = game_write_dir();
            source = writes.substr(0, writes.rfind('/') + 1) + source;
        }
        std::string error = import_game_files(source);
        if (!error.empty()) fprintf(stderr, "app: RA2_NATIVE_IMPORT failed: %s\n", error.c_str());
    }
    std::string problem = force ? "import requested" : imported_problem(dir);
    std::string note;
    while (!problem.empty()) {
        fprintf(stderr, "app: game files: %s\n", problem.c_str());
        std::string prompt;
#ifdef RA2_NATIVE_ENGINE
        // The one-game app (lane Y9): Yuri's Revenge's files added to the Red Alert 2 files the
        // app has (the Red Alert 2 app's import carried over), or both games' in one pick.
        if (kHostGame == ra2build::Game::yr && imported_problem(dir, ra2build::Game::ra2).empty())
            prompt = "Yuri's Revenge needs its own files once. Your Red Alert 2 files are already imported: choose "
                     "the folder where Yuri's Revenge is installed (it holds ra2md.mix and gamemd.exe), for example on "
                     RA2_IMPORT_WHERE_TAIL ".\n\nThe app adds Yuri's Revenge's data files "
                     "(about 1 GB) to the ones it has and never changes the folder.";
        else
            prompt = "Red Alert 2 and Yuri's Revenge need your game files once. Choose the folder where Red Alert 2 "
                     "is installed, with Yuri's Revenge if you have it (it holds ra2.mix and game.exe, and ra2md.mix "
                     "and gamemd.exe), " RA2_IMPORT_WHERE ".\n\nThe app "
                     "copies the games' data files (about 1 GB for each game) into its own storage and never changes "
                     "the folder.";
#endif
        if (prompt.empty()) prompt = kHostGame == ra2build::Game::yr
                    ? "Yuri's Revenge needs your game files once. Choose the folder where Red Alert 2 and Yuri's Revenge "
                      "are installed (it holds ra2md.mix and gamemd.exe), " RA2_IMPORT_WHERE
                      ".\n\nThe app copies the game's data files (about 2 GB) into its own storage and never "
                      "changes the folder."
                    : "Red Alert 2 needs your game files once. Choose the folder where Red Alert 2 is "
                      "installed (it holds ra2.mix and game.exe), " RA2_IMPORT_WHERE
                      ".\n\nThe app copies the game's data files (about 1 GB) into its own storage and never "
                      "changes the folder.";
        int b = ask(kTitle, note + prompt + kDisclaimer, {"Choose Folder…", "Not Now"});
        if (b != 0) return false;
        ImportPick pick;
        std::string answer;
        if (scripted_answer(answer)) import_picked(&pick, answer.c_str());
        else if (!hostos::pick_import_folder(native_window, import_picked, &pick)) return false;
        while (!pick.done) {
            SDL_Event e;
            SDL_WaitEventTimeout(&e, 50);
        }
        // Cancelled: the files imported before, when complete, are used; else ask again.
        problem = pick.path.empty() || pick.error.empty() ? imported_problem(dir) : pick.error;
        note = problem.empty() ? "" : "The import did not work: " + problem + ".\n\n";
    }
    data_dir = dir;
    game_exe = dir + "/" + ra2build::exe_name(kHostGame);
    return true;
}

// ---- iOS: the in-game resolution from the screen (Scout1248; lane C14) --------
// The game's resolution in play is RA2.INI's [Video] ScreenWidth/ScreenHeight (the
// menus are 800x600 whatever it says). On a touch screen it is a fixed number of lines
// by the screen's size (lane C14): 720 lines on a large screen, 600 on a phone-sized one,
// the width that many lines times the screen's aspect, rounded to a multiple of 8. Large
// is decided by the screen's size in points, not by the device's name: the shorter side
// at least kLargeScreenPoints (every iPad's is 744 or more, the iPhone Duo unfolded 634;
// iPhones in landscape stay under 450) and the aspect at most 1.75:1 (a wider screen of
// that size shows the map at 600 lines). Never narrower than 800 (the game keeps its
// 800x600 menus on the same primary surface, and a smaller one cut them off: Scout1248, a
// 656x480 try); a squarer screen than 4:3 keeps 800 wide and grows taller instead.
// Examples: the Duo Simulator's 678x466 points 872x600; the Duo unfolded (944x634) 1072x720;
// a 1180x820 iPad 1040x720, a 1024x768 iPad 960x720.
constexpr double kLargeScreenPoints = 600;
constexpr double kLargeScreenAspect = 1.75;
bool large_screen(double usable_w, double usable_h)
{
    double longer = usable_w > usable_h ? usable_w : usable_h, shorter = usable_w > usable_h ? usable_h : usable_w;
    return shorter >= kLargeScreenPoints && longer <= shorter * kLargeScreenAspect;
}
void game_resolution(double usable_w, double usable_h, int &w, int &h)
{
    double aspect = usable_h > 0 ? usable_w / usable_h : 4.0 / 3.0;
    h = large_screen(usable_w, usable_h) ? 720 : 600;
    w = (int)(h * aspect / 8 + 0.5) * 8;
    if (w < 800) {
        w = 800;
        h = ((int)(800 / aspect + 0.5)) & ~1;
    }
    // Any size: the menu panel is centred above 800x600 (the interface layout's fixup,
    // Scout1274; before it only 800x600 and 1024x768 laid out whole, Scout1249/r27).
}
// Writes ScreenWidth/ScreenHeight into the game's RA2.INI in its write folder
// (made from the imported ra2.ini the first time), keeping every other line. A size
// the Options dialog lists only with AllowHiResModes (any width but 640, 800 or 1024,
// or above 1024x768: behaviour_m22_options.cpp, the 0x497 case) also gets
// AllowHiResModes=yes, so Set Game Resolution shows the current mode instead of a
// blank (lane I; 824x600 on the iPhone Duo Simulator).
// The mode in the game's RA2.INI (RA2MD.INI for Yuri's Revenge) in its write folder: [Video] ScreenWidth
// and ScreenHeight; 0 for a value not there.
void read_ini_resolution(std::string const &write_dir, int &w, int &h)
{
    w = h = 0;
    bool yr = kHostGame == ra2build::Game::yr;
    FILE *f = fopen((write_dir + (yr ? "/RA2MD.INI" : "/RA2.INI")).c_str(), "r");
    if (!f) return;
    char line[512];
    bool video = false;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') { video = !strncasecmp(line, "[Video]", 7); continue; }
        if (!video) continue;
        if (!strncasecmp(line, "ScreenWidth=", 12)) w = atoi(line + 12);
        else if (!strncasecmp(line, "ScreenHeight=", 13)) h = atoi(line + 13);
    }
    fclose(f);
}
void set_ini_resolution(std::string const &write_dir, std::string const &data_dir, int w, int h)
{
    bool hires = (w != 640 && w != 800 && w != 1024) || h > 768;
    // Yuri's Revenge's settings file is RA2MD.INI (lane Y7).
    bool yr = kHostGame == ra2build::Game::yr;
    std::string path = write_dir + (yr ? "/RA2MD.INI" : "/RA2.INI");
    std::vector<std::string> lines;
    FILE *f = fopen(path.c_str(), "r");
    if (!f) f = fopen((data_dir + (yr ? "/ra2md.ini" : "/ra2.ini")).c_str(), "r");
    if (f) {
        char chunk[1024];
        std::string line;
        auto finish_line = [&]() {
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
            lines.push_back(line);
            line.clear();
        };
        while (fgets(chunk, sizeof chunk, f)) {
            line += chunk;
            if (!line.empty() && line.back() == '\n') finish_line();
        }
        if (!line.empty()) finish_line();
        fclose(f);
    }
    std::string width = "ScreenWidth=" + std::to_string(w), height = "ScreenHeight=" + std::to_string(h);
    std::string const allow = "AllowHiResModes=yes";
    bool in_video = false, have_video = false, wrote_w = false, wrote_h = false, wrote_allow = !hires;
    std::vector<std::string> out;
    auto finish_video = [&]() {
        if (!wrote_w) out.push_back(width);
        if (!wrote_h) out.push_back(height);
        if (!wrote_allow) out.push_back(allow);
        wrote_w = wrote_h = wrote_allow = true;
    };
    for (std::string const &line : lines) {
        if (!line.empty() && line[0] == '[') {
            if (in_video) finish_video();
            in_video = !strcasecmp(line.c_str(), "[Video]");
            have_video = have_video || in_video;
        } else if (in_video && !strncasecmp(line.c_str(), "ScreenWidth=", 12)) { out.push_back(width); wrote_w = true; continue; }
        else if (in_video && !strncasecmp(line.c_str(), "ScreenHeight=", 13)) { out.push_back(height); wrote_h = true; continue; }
        else if (in_video && hires && !strncasecmp(line.c_str(), "AllowHiResModes=", 16)) { out.push_back(allow); wrote_allow = true; continue; }
        out.push_back(line);
    }
    if (in_video) finish_video();
    if (!have_video) { out.push_back("[Video]"); finish_video(); }
    std::string tmp = path + ".tmp";
    if (FILE *o = fopen(tmp.c_str(), "w")) {
        for (std::string const &line : out) fprintf(o, "%s\r\n", line.c_str());
        fclose(o);
        if (rename(tmp.c_str(), path.c_str()) == 0) {
            fprintf(stderr, "app: in-game resolution %dx%d (%s [Video])\n", w, h, yr ? "RA2MD.INI" : "RA2.INI");
        } else {
            fprintf(stderr, "app: could not replace %s: %s\n", path.c_str(), strerror(errno));
        }
    }
}

// ---- log file and crash dialog -----------------------------------------
char log_path[1024];
char self_path[1024];
const void *main_image = nullptr;     // the executable's load address (dladdr's dli_fbase)

// The engine started after a swap (the one-game app) writes to the log the first engine opened: its crash
// handler and dialog name that log too (lane P19: a Yuri's Revenge crash after a swap on Windows said "printed to
// the terminal", as this engine's own copy of log_path was empty).
void adopt_log()
{
    snprintf(log_path, sizeof log_path, "%s/ra2-native.log", log_dir().c_str());
}

// stdout and stderr to ~/Library/Logs/RA2Native/ra2-native.log (Windows:
// %LOCALAPPDATA%\RA2Native\Logs; the previous session's log kept as
// ra2-native.previous.log).
void open_log()
{
    std::string dir = log_dir();
    make_dirs(dir);
    snprintf(log_path, sizeof log_path, "%s/ra2-native.log", dir.c_str());
    std::string previous = dir + "/ra2-native.previous.log";
    rename(log_path, previous.c_str());
    int fd = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    fflush(stdout);
    fflush(stderr);
#if defined(_WIN32)
    // RA2Native.exe (the GUI subsystem, lane C15d) starts without standard handles: the
    // UCRT's stdout and stderr have no descriptor (-2), and writes through them are lost
    // even after dup2 onto 1 and 2. Each stream is opened on NUL first, which gives it a
    // descriptor, and the log is put under that descriptor. The UCRT has no line
    // buffering (_IOLBF is full buffering), so stdout is unbuffered: a crash loses no line.
    if (_fileno(stdout) < 0) freopen("NUL", "w", stdout);
    if (_fileno(stderr) < 0) freopen("NUL", "w", stderr);
    if (_fileno(stdout) >= 0) dup2(fd, _fileno(stdout));
    if (_fileno(stderr) >= 0) dup2(fd, _fileno(stderr));
    close(fd);
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
#else
    dup2(fd, 1);
    dup2(fd, 2);
    close(fd);
    setvbuf(stdout, nullptr, _IOLBF, 0);
#endif
    time_t now = time(nullptr);
    char when[64];
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(stderr, "ra2-native: session started %s (%s)\n", when, self_path);
}

const char *signal_name(int sig)
{
    switch (sig) {
    case SIGSEGV: return "SIGSEGV, a bad memory access";
    case SIGBUS: return "SIGBUS, a bad memory access";
    case SIGILL: return "SIGILL, an illegal instruction";
    case SIGFPE: return "SIGFPE, an arithmetic fault";
    case SIGABRT: return "SIGABRT, an abort";
    case SIGTRAP: return "SIGTRAP, a trap";
    }
    return "a signal";
}

// The fault handler: names the function (the faulting instruction's, or for
// an abort the first frame in the game that called it), writes the backtrace
// to the log, then starts this executable again as the crash dialog
// (--crash-report; a fresh process, as a signal handler cannot run Cocoa; where
// no process can be started, iOS, the next start shows it; never in a scripted
// run, crash_dialog) and ends.
// Async-signal-safe apart from dladdr/backtrace, as such handlers are.
bool crash_dialog = true;      // install_crash_handler: false for a scripted run
void on_crash(int sig, siginfo_t *, void *context)
{
    static volatile sig_atomic_t entered = 0;
    if (entered++) _exit(128 + sig);
    void *frames[64];
    int n = backtrace(frames, 64);
    void *candidates[66];
    int count = 0;
    uintptr_t pc = 0;
    if (sig != SIGABRT && hostos::fault_pc(context, &pc)) candidates[count++] = (void *)pc;
    for (int i = 0; i < n; ++i) candidates[count++] = frames[i];
    const char *name = "an unknown function";
    unsigned long offset = 0;
    for (int i = 0; i < count; ++i) {
        Dl_info info = {};
        if (!dladdr(candidates[i], &info) || info.dli_fbase != main_image || !info.dli_sname) continue;
        if (strstr(info.dli_sname, "on_crash") || strstr(info.dli_sname, "ra2_unrecovered") ||
            strstr(info.dli_sname, "ra2_trap_") || strstr(info.dli_sname, "ra2port_trap_reached")) continue;
        name = info.dli_sname;
        offset = (unsigned long)((char *)candidates[i] - (char *)info.dli_saddr);
        break;
    }
    char line[1024];
    int len = snprintf(line, sizeof line, "ra2-native: crash: signal %d (%s) in %s+%#lx\n", sig, signal_name(sig), name, offset);
    if (len > 0) write(2, line, (size_t)len < sizeof line ? (size_t)len : sizeof line - 1);
    backtrace_symbols_fd(frames, n, 2);
    if (crash_dialog) {
        hostos::start_crash_report(self_path, log_path[0] ? log_path : "-");
    } else {
        static const char skipped[] = "ra2-native: crash dialog not started (scripted run)\n";
        write(2, skipped, sizeof skipped - 1);
    }
    _exit(128 + sig);
}

void install_crash_handler()
{
    snprintf(self_path, sizeof self_path, "%s", exe_path().c_str());
    // Scripted and test runs (lane C19) never start the crash dialog: it would wait for a user
    // who is not there and outlive the run. An input script (--input-script, i.e.
    // RA2_NATIVE_INPUT_SCRIPT) or RA2_NATIVE_NO_CRASH_DIALOG=1 (every test harness sets it,
    // tests/game_process.py) makes a crash log and end.
    const char *no_dialog = getenv("RA2_NATIVE_NO_CRASH_DIALOG");
    const char *script = getenv("RA2_NATIVE_INPUT_SCRIPT");
    crash_dialog = !(no_dialog && *no_dialog && strcmp(no_dialog, "0")) && !(script && *script);
    Dl_info self = {};
    if (dladdr((void *)&install_crash_handler, &self)) main_image = self.dli_fbase;
    static char alt_stack[256 * 1024];
    stack_t ss = {};
    ss.ss_sp = alt_stack;
    ss.ss_size = sizeof alt_stack;
    sigaltstack(&ss, nullptr);
    struct sigaction action = {};
    action.sa_sigaction = on_crash;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP}) sigaction(sig, &action, nullptr);
}

std::string demangle(std::string const &name)
{
    std::string mangled = name;
    int status = 0;
    char *d = abi::__cxa_demangle(mangled.c_str(), nullptr, nullptr, &status);
    if (!d && !mangled.empty() && mangled[0] == '_') d = abi::__cxa_demangle(mangled.c_str() + 1, nullptr, nullptr, &status);
    std::string out = d ? d : name;
    free(d);
    return out;
}

// --crash-report <log>: the dialog for the session that just ended. Reads the
// log's last trap line ("ra2-native: unrecovered NAME reached", the link
// closure's) and crash line (on_crash's).
int crash_report(const char *path)
{
    std::string text;
    if (FILE *f = fopen(path, "rb")) {
        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        long from = size > 1 << 20 ? size - (1 << 20) : 0;
        fseek(f, from, SEEK_SET);
        text.resize((size_t)(size - from));
        text.resize(fread(&text[0], 1, text.size(), f));
        fclose(f);
    }
    size_t crash_at = text.rfind("ra2-native: crash: ");
    size_t trap_at = text.rfind("ra2-native: unrecovered ");
    // A trap aborts at once: its line stands just before the crash line.
    bool trap_abort = crash_at != std::string::npos && trap_at != std::string::npos && trap_at < crash_at &&
                      crash_at - trap_at < 4096;
    auto last_line = [&](const char *prefix) -> std::string {
        size_t at = text.rfind(prefix);
        if (at == std::string::npos) return "";
        size_t end = text.find('\n', at);
        return text.substr(at + strlen(prefix), end == std::string::npos ? std::string::npos : end - at - strlen(prefix));
    };
    std::string crash = last_line("ra2-native: crash: ");
    std::string trap = last_line("ra2-native: unrecovered ");
    std::string message;
    if (trap_abort && crash.find("signal 6 ") == 0) {
        size_t r = trap.rfind(" reached");
        if (r != std::string::npos) trap.resize(r);
        message = "The game reached a part of Red Alert 2 that has not been rebuilt yet, and had to stop:\n\n" + trap + "\n\n";
    } else if (!crash.empty()) {
        // "signal N (what) in NAME+0xOFF"
        size_t open = crash.find('('), close = crash.find(')'), in = crash.find(") in ");
        std::string what = open != std::string::npos && close != std::string::npos ? crash.substr(open + 1, close - open - 1) : "a fault";
        std::string where = in != std::string::npos ? crash.substr(in + 5) : "an unknown function";
        size_t plus = where.rfind('+');
        std::string offset = plus != std::string::npos ? where.substr(plus) : "";
        if (plus != std::string::npos) where.resize(plus);
        message = "The game stopped after an error (" + what + ") in:\n\n" + demangle(where) + " " + offset + "\n\n";
    } else {
        message = "The game stopped unexpectedly.\n\n";
    }
    if (!strcmp(path, "-")) message += "The details were printed to the terminal.";
    else message += "The log has the details:\n" + std::string(path);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "%s\n", message.c_str());
        return 1;
    }
    int b = ask("RA2 stopped", message, {"OK", "Show Log"}, true);
    if (b == 1 && strcmp(path, "-")) hostos::reveal_file(path);
    SDL_Quit();
    return 0;
}

}  // namespace app
