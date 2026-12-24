// SPDX-License-Identifier: GPL-3.0-or-later
// The combined app's launcher (lane P106, issue #9; launcher.hpp). One file for the Mac, Windows and iOS, drawn with
// SDL's renderer. Round 2 (the user's choice of the "themed" mockup): the game's own shell backdrop fills the window
// (launcher_art.cpp: MNSCRNL.SHP with SHELL.PAL, read from the player's ra2.mix at run time; without a folder, or
// when it cannot be read, a dark radial gradient with a faint grid and range rings); a command panel on the right
// (steel edge, a red accent): RA2 / SELECT OPERATION, two clipped-corner game buttons (status under the name, red
// glow on the selected one, greyed when unavailable), the game folder (Change..., Check Again; iOS: Import Game
// Files...), "Start directly next time", Settings Folder and Quit. Text: TrueType at the window's pixel density
// (launcher_text.cpp). The game folder is checked with the first-run setup's own checks (game_files.hpp). Mouse,
// touch (SDL's mouse events from touches) and keys (Tab and the arrows move, Return or Space press, Escape quits on
// the Mac and Windows).
//
// Tests (yr/tests/launcher.py): RA2_NATIVE_LAUNCHER_INPUT="<action>;<action>;..." runs actions a few frames apart
// through the same event path ('|' starts the next showing's actions): click:<button> (a click at the button's
// centre: ra2, yr, change, recheck, import, always, settings, quit), tap:<button> (a finger's tap there, the touch
// screen's path), key:<return|escape|tab>, folder:<path> (answers
// the next folder dialog; empty cancels), wait, quit. RA2_NATIVE_LAUNCHER_DUMP=<prefix> writes the screen (its real
// pixels) to <prefix>-<n>.bmp before each action and when the launcher ends. RA2_NATIVE_LAUNCHER_BACKDROP=0 leaves
// the game's backdrop out (the fallback is drawn).
#include "launcher.hpp"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <memory>
#include <string>
#include <vector>

#include "engine_api.h"
#include "game_files.hpp"
#include "launcher_art.hpp"
#include "launcher_text.hpp"
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if (defined(__APPLE__) && TARGET_OS_IPHONE) || defined(__ANDROID__)
#define LAUNCHER_IMPORTS 1      // iOS and Android (lane A1): the game files are imported into the app (no folder kept)
#include "host_os.hpp"
#else
#define LAUNCHER_IMPORTS 0
#endif
#ifdef __ANDROID__
#include "../android/host_android.hpp"   // Import Mods (lane A3)
#endif

namespace launcher {
namespace {

using launcher_text::Font;

const char *game_name(int game) { return game == RA2_ENGINE_YR ? "Yuri's Revenge" : "Red Alert 2"; }
ra2build::Game build_game(int game) { return game == RA2_ENGINE_YR ? ra2build::Game::yr : ra2build::Game::ra2; }

#if LAUNCHER_IMPORTS
std::string game_data_dir() { return hostos::settings_dir() + "/GameData"; }
#endif

// The mockup's colours (option B, "Themed").
SDL_FColor rgb(uint32_t hex, float a = 1)
{
    return {((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, a};
}
const SDL_FColor kInk = rgb(0x0b0d10), kSteel = rgb(0x2a3038), kSteelHi = rgb(0x3a424d), kEdge = rgb(0x5c6773),
                 kFg = rgb(0xf2f2ee), kDim = rgb(0xa9adb3), kRed = rgb(0xd8322a), kOk = rgb(0x7ad48f),
                 kWarn = rgb(0xf2c14e), kBad = rgb(0xff7a6b);

constexpr float kPi = 3.14159265f;

enum Tone { good, warn, bad, dim };

struct GameStatus {
    bool available = false;
    Tone tone = dim;
    std::string text;
};

struct Button {
    std::string id;
    SDL_FRect rect;
    bool enabled;
};

struct Pick {
    SDL_AtomicInt done;
    std::string path;
    std::string error;      // iOS: the import's
};

void SDLCALL folder_picked(void *user, const char *const *files, int)
{
    Pick *p = (Pick *)user;
    if (files && files[0]) p->path = files[0];
    else if (!files) fprintf(stderr, "launcher: folder dialog: %s\n", SDL_GetError());
    SDL_SetAtomicInt(&p->done, 1);
}

#if LAUNCHER_IMPORTS
// The picker's folder is readable only during this call: the copy runs here (as the setup's).
void import_picked(void *user, const char *path)
{
    Pick *p = (Pick *)user;
    if (path && *path) {
        p->path = path;
        // Android (host_android.cpp): the picker's copy of the folder, in the app's own files, is moved in and removed
        // (as app_mode.hpp's import).
        std::string staged = hostos::settings_dir() + "/ImportSource";
        bool own_copy = staged == path;
        p->error = gamefiles::import_game_files(path, hostos::settings_dir(), game_data_dir(), ra2build::Game::ra2, true,
                                                hostos::exclude_from_backup, own_copy);
        if (own_copy) {
            gamefiles::remove_tree(staged);
            p->path = "the chosen folder";
        }
    }
    SDL_SetAtomicInt(&p->done, 1);
}
#endif

#ifdef __ANDROID__
// Import Mods (lane A3): the archives are copied by the activity; the game unpacks them at its start.
void mods_picked(void *user, const char *path)
{
    Pick *p = (Pick *)user;
    p->path = path ? path : "";
    SDL_SetAtomicInt(&p->done, 1);
}
#endif

std::string upper(std::string s)
{
    for (char &c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return s;
}

class Screen {
public:
    Screen(int preferred, std::string const &data_dir, Settings const &settings, std::string const &settings_path)
        : preferred_(preferred), data_dir_(data_dir), settings_(settings), settings_path_(settings_path)
    {
        always_ = settings_.get("launcher") == "0";
        SDL_SetAtomicInt(&pick_.done, 0);
        static int shows = 0;     // each showing takes its own part of the script ('|' between them)
        int show = shows++;
        if (const char *s = getenv("RA2_NATIVE_LAUNCHER_INPUT")) {
            std::string all = s;
            for (int i = 0; i < show; ++i) {
                size_t bar = all.find('|');
                all = bar == std::string::npos ? std::string() : all.substr(bar + 1);
            }
            all = all.substr(0, all.find('|'));
            for (size_t at = 0; at <= all.size();) {
                size_t semi = all.find(';', at);
                if (semi == std::string::npos) semi = all.size();
                if (semi > at) script_.push_back(all.substr(at, semi - at));
                at = semi + 1;
            }
        }
        if (const char *d = getenv("RA2_NATIVE_LAUNCHER_DUMP")) dump_prefix_ = d;
    }

    Choice run(SDL_Window *existing)
    {
        Choice choice;
        window_ = existing;
        if (!make_window()) {
            choice.game = preferred_;
            return choice;
        }
        check();
        focus_ = status_[preferred_].available ? (preferred_ == RA2_ENGINE_YR ? "yr" : "ra2")
                 : status_[1 - preferred_].available ? (preferred_ == RA2_ENGINE_YR ? "ra2" : "yr")
                 : LAUNCHER_IMPORTS ? "import" : "change";
        fprintf(stderr, "launcher: shown (%s)\n", LAUNCHER_IMPORTS ? "imported game files" : data_dir_.empty() ? "no game folder" : data_dir_.c_str());
        int frame = 0;
        while (result_ == -2) {
            SDL_Event e;
            if (SDL_WaitEventTimeout(&e, script_.empty() ? 100 : 16)) {
                handle(e);
                while (SDL_PollEvent(&e)) handle(e);
            }
            if (picking_ && SDL_GetAtomicInt(&pick_.done)) finish_pick();
            draw();
            ++frame;
            if (!script_.empty() && !picking_ && frame % 6 == 0) {
                dump();
                std::string action = script_.front();
                script_.erase(script_.begin());
                scripted(action);
            }
            SDL_RenderPresent(renderer_);
        }
        draw();
        dump();
        SDL_RenderPresent(renderer_);
        text_.reset();
        if (backdrop_) SDL_DestroyTexture(backdrop_);
        backdrop_ = nullptr;
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
        choice.game = result_;
        choice.window = window_;
        choice.folder_changed = folder_changed_;
        choice.data_dir = data_dir_;
        return choice;
    }

private:
    int preferred_;
    std::string data_dir_;
    Settings settings_;
    std::string settings_path_;
    SDL_Window *window_ = nullptr;
    SDL_Renderer *renderer_ = nullptr;
    GameStatus status_[2];
    std::string folder_note_;
    Tone folder_tone_ = dim;
    bool always_ = false;
    bool folder_changed_ = false;
    std::string focus_, hover_, pressed_;
    std::vector<Button> buttons_;
    std::vector<std::string> script_;
    std::string scripted_folder_;
    bool scripted_folder_set_ = false;
    std::string dump_prefix_;
    static int dumps_;
    bool picking_ = false;
    bool mods_pick_ = false;    // Android: the pick is Import Mods' (lane A3)
    Pick pick_;
    int result_ = -2;       // -2 running, -1 quit, else the game
    std::unique_ptr<launcher_text::Renderer> text_;
    SDL_Texture *backdrop_ = nullptr;
    std::string backdrop_dir_;
    bool backdrop_tried_ = false;
    bool keyboard_ = false;     // the last input was a key: the focus ring shows
    SDL_FingerID finger_ = 0;   // the finger whose tap is under way
    static constexpr SDL_TouchID kScriptTouch = 0x7E57;     // the test script's taps

    // A touch screen's finger (not a trackpad's, which also moves the mouse), or the test script's.
    static bool direct_touch(SDL_TouchID id)
    {
        return id == kScriptTouch || SDL_GetTouchDeviceType(id) == SDL_TOUCH_DEVICE_DIRECT;
    }
    float em_ = 14, density_ = 1;

    // The folder the game's files are read from (the backdrop too).
    std::string game_files_dir() const
    {
#if LAUNCHER_IMPORTS
        return game_data_dir();
#else
        return data_dir_;
#endif
    }

    bool make_window()
    {
        SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "0");    // as the game's window (host.cpp)
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");             // a mouse's press is not a finger's too (issue 56)
        if (window_) SDL_SetWindowTitle(window_, "RA2");
#if LAUNCHER_IMPORTS
        else window_ = SDL_CreateWindow("RA2", 800, 600, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
#else
        else window_ = SDL_CreateWindow("RA2", 800, 600, SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE);
#endif
        renderer_ = window_ ? SDL_CreateRenderer(window_, nullptr) : nullptr;
        if (!renderer_) {
            fprintf(stderr, "launcher: no window (%s): starting %s\n", SDL_GetError(), game_name(preferred_));
            if (window_) SDL_DestroyWindow(window_);
            window_ = nullptr;
            return false;
        }
        SDL_SetWindowMinimumSize(window_, 320, 240);
        text_.reset(new launcher_text::Renderer(renderer_));
        if (!text_->ok()) fprintf(stderr, "launcher: the fonts could not be loaded (%s)\n", SDL_GetError());
        return true;
    }

    // ---- what the folder holds ----------------------------------------------------
    void check()
    {
        for (int g = 0; g < 2; ++g) status_[g] = check_game(g);
        load_backdrop();
        for (int g = 0; g < 2; ++g)
            fprintf(stderr, "launcher: %s: %s: %s\n", game_name(g), status_[g].available ? "available" : "unavailable",
                    status_[g].text.c_str());
    }

    GameStatus check_game(int game)
    {
        GameStatus s;
        ra2build::Game g = build_game(game);
#if LAUNCHER_IMPORTS
        std::string dir = game_data_dir();
        std::string problem = gamefiles::imported_problem(dir, g);
        if (problem.empty()) {
            s.available = true, s.tone = good, s.text = "Ready";
        } else if (!gamefiles::is_dir(dir)) {
            s.text = "Import your game files first.";
        } else if (game == RA2_ENGINE_YR && gamefiles::imported_problem(dir, ra2build::Game::ra2).empty() &&
                   !gamefiles::missing_mix(dir, g).empty()) {
            s.tone = warn, s.text = "Not imported yet. Import Game Files and choose the folder with Yuri's Revenge.";
        } else {
            s.tone = warn, s.text = "Not ready: " + problem + ".";
        }
        return s;
#else
        std::string const &dir = data_dir_;
        if (dir.empty()) {
            s.tone = dim, s.text = "Choose your game folder first.";
            return s;
        }
        if (!gamefiles::is_dir(dir)) {
            s.tone = warn, s.text = "The game folder is not available. Is its drive connected?";
            return s;
        }
        std::string missing = gamefiles::missing_mix(dir, g);
        if (!missing.empty()) {
            bool base = gamefiles::missing_mix(dir, ra2build::Game::ra2).empty();
            s.tone = warn;
            s.text = game == RA2_ENGINE_YR && base ? "Not in this folder. Missing: " + missing
                                                   : "Not a Red Alert 2 folder. Missing: " + missing;
            return s;
        }
        s.available = true;
        std::string digest;
        long long size = 0;
        std::string saved = settings_.get(g == ra2build::Game::yr ? "yr_game_exe" : "game_exe");
        if (!saved.empty() && gamefiles::check_exe(saved, digest, size, g) == gamefiles::Exe::supported) {
            s.tone = good, s.text = "Ready (" + std::string(ra2build::exe_name(g)) + " from " + saved + ")";
            return s;
        }
        std::string installed = gamefiles::find_file(dir, ra2build::exe_name(g));
        switch (gamefiles::check_exe(installed, digest, size, g)) {
        case gamefiles::Exe::supported:
            s.tone = good, s.text = "Ready";
            break;
        case gamefiles::Exe::missing:
            s.tone = warn, s.text = "No " + std::string(ra2build::exe_name(g)) + " in this folder: the game will ask for one.";
            break;
        case gamefiles::Exe::other:
            s.tone = warn, s.text = std::string(ra2build::exe_name(g)) + " is a build the port cannot read (" +
                                    gamefiles::exe_reason() + "): the game will ask for a supported one.";
            break;
        }
        return s;
#endif
    }

    // The game's shell backdrop from the folder (launcher_art.cpp), once per folder; the fallback without it.
    void load_backdrop()
    {
        std::string dir = game_files_dir();
        if (backdrop_tried_ && dir == backdrop_dir_) return;
        backdrop_tried_ = true;
        backdrop_dir_ = dir;
        if (backdrop_) SDL_DestroyTexture(backdrop_);
        backdrop_ = nullptr;
        const char *off = getenv("RA2_NATIVE_LAUNCHER_BACKDROP");
        if (off && !strcmp(off, "0")) {
            fprintf(stderr, "launcher: backdrop: the fallback (RA2_NATIVE_LAUNCHER_BACKDROP=0)\n");
            return;
        }
        if (dir.empty() || !gamefiles::is_dir(dir)) {
            fprintf(stderr, "launcher: backdrop: the fallback (no game folder)\n");
            return;
        }
        launcher_art::Image image;
        std::string why;
        Uint64 started = SDL_GetTicks();
        if (!launcher_art::load_backdrop(dir, image, why)) {
            fprintf(stderr, "launcher: backdrop: the fallback (%s)\n", why.c_str());
            return;
        }
        backdrop_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, image.w, image.h);
        if (backdrop_) {
            SDL_UpdateTexture(backdrop_, nullptr, image.rgba.data(), image.w * 4);
            SDL_SetTextureScaleMode(backdrop_, SDL_SCALEMODE_LINEAR);
        }
        fprintf(stderr, "launcher: backdrop: MNSCRNL.SHP %dx%d from ra2.mix (%llu ms)\n", image.w, image.h,
                (unsigned long long)(SDL_GetTicks() - started));
    }

    // ---- the folder ---------------------------------------------------------------
    void change_folder()
    {
        SDL_SetAtomicInt(&pick_.done, 0);
        pick_.path.clear();
        pick_.error.clear();
        picking_ = true;
        if (scripted_folder_set_) {
            scripted_folder_set_ = false;
            pick_.path = scripted_folder_;
#if LAUNCHER_IMPORTS
            if (!pick_.path.empty()) import_picked(&pick_, scripted_folder_.c_str());
#endif
            SDL_SetAtomicInt(&pick_.done, 1);
            return;
        }
#if LAUNCHER_IMPORTS
        folder_note_ = "Choose the folder with the game in the picker. Copying takes a minute or two.";
        folder_tone_ = dim;
#ifdef __ANDROID__
        void *native = window_;     // (the activity's picker needs no window)
#else
        void *native = SDL_GetPointerProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
#endif
        if (!native || !hostos::pick_import_folder(native, import_picked, &pick_)) {
            picking_ = false;
            folder_note_ = "The folder picker could not be shown.";
            folder_tone_ = bad;
        }
#else
        SDL_ShowOpenFolderDialog(folder_picked, &pick_, window_, gamefiles::is_dir(data_dir_) ? data_dir_.c_str() : nullptr, false);
#endif
    }

    void finish_pick()
    {
        picking_ = false;
        if (mods_pick_) {
            mods_pick_ = false;
            fprintf(stderr, "launcher: mods %s\n", pick_.path.empty() ? "not imported (cancelled, or none was a .zip or .rar)" : "copied into Mods");
            if (pick_.path.empty()) return;
            folder_note_ = "Mods copied. Choose one in Options, Enhancements, Mod once the game has started.";
            folder_tone_ = good;
            return;
        }
        std::string chosen = pick_.path;
        fprintf(stderr, "launcher: folder chosen: %s\n", chosen.empty() ? "(cancelled)" : chosen.c_str());
        if (chosen.empty()) return;
#if LAUNCHER_IMPORTS
        folder_note_ = pick_.error.empty() ? "Imported from " + chosen + "." : "The import did not work: " + pick_.error + ".";
        folder_tone_ = pick_.error.empty() ? good : bad;
        if (!pick_.error.empty()) fprintf(stderr, "launcher: import failed: %s\n", pick_.error.c_str());
#else
        // A trailing separator goes (Windows: either kind, not a drive's root "D:\"), as in the setup.
        while (chosen.size() > 1 && (chosen.back() == '/' || chosen.back() == '\\') && chosen[chosen.size() - 2] != ':')
            chosen.pop_back();
        std::string missing = gamefiles::missing_mix(chosen, ra2build::Game::ra2);
        if (!missing.empty()) {
            folder_note_ = chosen + " is not a Red Alert 2 folder: missing " + missing +
                           ". Choose the folder with ra2.mix and game.exe.";
            folder_tone_ = bad;
            fprintf(stderr, "launcher: folder refused: missing %s\n", missing.c_str());
            return;
        }
        data_dir_ = chosen;
        folder_changed_ = true;
        settings_.set("data_dir", chosen.c_str());
        folder_note_.clear();
#endif
        check();
        int g = status_[preferred_].available ? preferred_ : 1 - preferred_;
        if (status_[g].available) focus_ = g == RA2_ENGINE_YR ? "yr" : "ra2";
    }

    void open_settings_folder()
    {
        std::string dir = settings_path_;
        size_t slash = dir.find_last_of("/\\");
        if (slash != std::string::npos) dir.resize(slash);
        std::string url = "file://";
#if defined(_WIN32)
        url += "/";
#endif
        for (char c : dir) {
            if (c == '\\') url += '/';
            else if (c == ' ') url += "%20";
            else url += c;
        }
        if (!gamefiles::is_dir(dir)) SDL_CreateDirectory(dir.c_str());
        bool ok = SDL_OpenURL(url.c_str());
        fprintf(stderr, "launcher: settings folder %s: %s\n", url.c_str(), ok ? "opened" : SDL_GetError());
    }

    // ---- input ----------------------------------------------------------------------
    void press(std::string const &id)
    {
        for (Button const &b : buttons_) {
            if (b.id != id) continue;
            if (!b.enabled) {
                fprintf(stderr, "launcher: %s is unavailable\n", id.c_str());
                return;
            }
        }
        fprintf(stderr, "launcher: pressed %s\n", id.c_str());
        if (id == "ra2" || id == "yr") {
            int game = id == "yr" ? RA2_ENGINE_YR : RA2_ENGINE_RA2;
            settings_.set("launcher", always_ ? "0" : "1");
            settings_.set("game", id.c_str());
            fprintf(stderr, "launcher: start %s%s\n", game_name(game), always_ ? " (directly from now on)" : "");
            result_ = game;
        } else if (id == "change" || id == "import") {
            change_folder();
#ifdef __ANDROID__
        } else if (id == "mods") {
            SDL_SetAtomicInt(&pick_.done, 0);
            pick_.path.clear();
            pick_.error.clear();
            picking_ = mods_pick_ = true;
            if (!android_host::pick_mod_archives(mods_picked, &pick_)) {
                picking_ = mods_pick_ = false;
                folder_note_ = "The file picker could not be shown.";
                folder_tone_ = bad;
            }
#endif
        } else if (id == "recheck") {
            folder_note_.clear();
            check();
        } else if (id == "always") {
            always_ = !always_;
        } else if (id == "settings") {
            open_settings_folder();
        } else if (id == "quit") {
            fprintf(stderr, "launcher: quit\n");
            result_ = -1;
        }
    }

    const Button *at(float x, float y) const
    {
        for (Button const &b : buttons_)
            if (x >= b.rect.x && x < b.rect.x + b.rect.w && y >= b.rect.y && y < b.rect.y + b.rect.h) return &b;
        return nullptr;
    }

    void move_focus(int step)
    {
        std::vector<std::string> order;
        for (Button const &b : buttons_) if (b.enabled) order.push_back(b.id);
        if (order.empty()) return;
        size_t i = 0;
        while (i < order.size() && order[i] != focus_) ++i;
        i = i == order.size() ? 0 : (i + order.size() + step) % order.size();
        focus_ = order[i];
    }

    void handle(SDL_Event &e)
    {
        if (picking_) {
            if (e.type == SDL_EVENT_QUIT) result_ = -1;
            return;
        }
        switch (e.type) {
        case SDL_EVENT_QUIT:
            result_ = -1;
            break;
        // Touches are taken as fingers (lane P106 round 3): after a game has run, SDL makes no mouse
        // events from touches (the game's host turns them off for its own gestures), so the mouse events
        // SDL does make from touches are left alone and every touch screen tap comes here, once.
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED: {
            if (!direct_touch(e.tfinger.touchID)) break;
            int w = 0, h = 0;
            SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
            float x = e.tfinger.x * w, y = e.tfinger.y * h;     // (no logical presentation: render pixels)
            const Button *b = at(x, y);
            if (e.type == SDL_EVENT_FINGER_DOWN) {
                if (finger_) break;
                finger_ = e.tfinger.fingerID;
                pressed_ = b ? b->id : "";
                keyboard_ = false;
                break;
            }
            if (e.tfinger.fingerID != finger_) break;
            finger_ = 0;
            std::string id = e.type == SDL_EVENT_FINGER_UP && b && b->id == pressed_ ? b->id : "";
            pressed_.clear();
            fprintf(stderr, "launcher: tap at %.0f,%.0f: %s\n", x, y, id.empty() ? "no button" : id.c_str());
            if (!id.empty()) {
                if (b->enabled) focus_ = id;
                press(id);
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION: {
            if (e.motion.which == SDL_TOUCH_MOUSEID) break;
            keyboard_ = false;
            SDL_ConvertEventToRenderCoordinates(renderer_, &e);
            const Button *b = at(e.motion.x, e.motion.y);
            hover_ = b && b->enabled ? b->id : "";
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.button != SDL_BUTTON_LEFT || e.button.which == SDL_TOUCH_MOUSEID) break;
            SDL_ConvertEventToRenderCoordinates(renderer_, &e);
            if (const Button *b = at(e.button.x, e.button.y)) pressed_ = b->id;
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (e.button.button != SDL_BUTTON_LEFT || e.button.which == SDL_TOUCH_MOUSEID) break;
            SDL_ConvertEventToRenderCoordinates(renderer_, &e);
            const Button *b = at(e.button.x, e.button.y);
            std::string id = b && b->id == pressed_ ? b->id : "";
            pressed_.clear();
            if (!id.empty()) {
                if (b->enabled) focus_ = id;
                press(id);
            }
            break;
        }
        case SDL_EVENT_KEY_DOWN:
            if (e.key.key == SDLK_TAB || e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT || e.key.key == SDLK_UP ||
                e.key.key == SDLK_DOWN)
                keyboard_ = true;
            switch (e.key.key) {
            case SDLK_TAB: move_focus(e.key.mod & SDL_KMOD_SHIFT ? -1 : 1); break;
            case SDLK_RIGHT: case SDLK_DOWN: move_focus(1); break;
            case SDLK_LEFT: case SDLK_UP: move_focus(-1); break;
            case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: if (!focus_.empty()) press(focus_); break;
#if !LAUNCHER_IMPORTS
            case SDLK_ESCAPE: press("quit"); break;
#endif
            default: break;
            }
            break;
        default:
            break;
        }
    }

    // A scripted action (tests) through the same events a player's input makes.
    void scripted(std::string const &action)
    {
        fprintf(stderr, "launcher: script %s\n", action.c_str());
        if (!action.compare(0, 7, "folder:")) {
            scripted_folder_ = action.substr(7);
            scripted_folder_set_ = true;
        } else if (!action.compare(0, 6, "click:")) {
            std::string id = action.substr(6);
            for (Button const &b : buttons_) {
                if (b.id != id) continue;
                float wx = 0, wy = 0;
                SDL_RenderCoordinatesToWindow(renderer_, b.rect.x + b.rect.w / 2, b.rect.y + b.rect.h / 2, &wx, &wy);
                SDL_Event e = {};
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.windowID = SDL_GetWindowID(window_);
                e.button.button = SDL_BUTTON_LEFT;
                e.button.down = true;
                e.button.clicks = 1;
                e.button.x = wx, e.button.y = wy;
                SDL_PushEvent(&e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.down = false;
                SDL_PushEvent(&e);
                return;
            }
            fprintf(stderr, "launcher: script: no button %s\n", id.c_str());
        } else if (!action.compare(0, 4, "tap:")) {
            // A finger's tap at the button's centre (the touch screen's path; the script's own touch id).
            std::string id = action.substr(4);
            int w = 0, h = 0;
            SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
            for (Button const &b : buttons_) {
                if (b.id != id || w <= 0 || h <= 0) continue;
                SDL_Event e = {};
                e.type = SDL_EVENT_FINGER_DOWN;
                e.tfinger.touchID = kScriptTouch;
                e.tfinger.fingerID = 1;
                e.tfinger.windowID = SDL_GetWindowID(window_);
                e.tfinger.x = (b.rect.x + b.rect.w / 2) / w;
                e.tfinger.y = (b.rect.y + b.rect.h / 2) / h;
                e.tfinger.pressure = 1;
                SDL_PushEvent(&e);
                e.type = SDL_EVENT_FINGER_UP;
                e.tfinger.pressure = 0;
                SDL_PushEvent(&e);
                return;
            }
            fprintf(stderr, "launcher: script: no button %s\n", id.c_str());
        } else if (action == "quit") {
            press("quit");
        } else if (!action.compare(0, 4, "key:")) {
            std::string name = action.substr(4);
            SDL_Event e = {};
            e.type = SDL_EVENT_KEY_DOWN;
            e.key.windowID = SDL_GetWindowID(window_);
            e.key.down = true;
            e.key.key = name == "return" ? SDLK_RETURN : name == "escape" ? SDLK_ESCAPE : name == "tab" ? SDLK_TAB : SDLK_UNKNOWN;
            SDL_PushEvent(&e);
        }
    }

    // ---- drawing (pixels; em_ is the page's em) ----------------------------------------------
    static SDL_FColor scaled(SDL_FColor c, float brightness, float alpha)
    {
        auto clamp = [](float v) { return v > 1 ? 1.0f : v; };
        return {clamp(c.r * brightness), clamp(c.g * brightness), clamp(c.b * brightness), c.a * alpha};
    }
    void fill(SDL_FRect const &r, SDL_FColor c)
    {
        SDL_SetRenderDrawColorFloat(renderer_, c.r, c.g, c.b, c.a);
        SDL_RenderFillRect(renderer_, &r);
    }
    // A convex polygon, its colour from top to bottom.
    void polygon(std::vector<SDL_FPoint> const &pts, SDL_FColor top, SDL_FColor bottom, float y0, float y1)
    {
        if (pts.size() < 3) return;
        auto colour = [&](float y) {
            float t = y1 > y0 ? (y - y0) / (y1 - y0) : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            return SDL_FColor{top.r + (bottom.r - top.r) * t, top.g + (bottom.g - top.g) * t,
                              top.b + (bottom.b - top.b) * t, top.a + (bottom.a - top.a) * t};
        };
        std::vector<SDL_Vertex> v;
        for (size_t i = 1; i + 1 < pts.size(); ++i)
            for (SDL_FPoint const &p : {pts[0], pts[i], pts[i + 1]}) v.push_back({p, colour(p.y), {0, 0}});
        SDL_RenderGeometry(renderer_, nullptr, v.data(), (int)v.size(), nullptr, 0);
    }
    // A line of a given width (pixels) along the points.
    void stroke(std::vector<SDL_FPoint> const &pts, bool closed, float width, SDL_FColor c)
    {
        std::vector<SDL_Vertex> v;
        size_t n = pts.size(), segments = closed ? n : n - 1;
        for (size_t i = 0; i < segments; ++i) {
            SDL_FPoint a = pts[i], b = pts[(i + 1) % n];
            float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
            if (len <= 0) continue;
            // extended by half the width at both ends, so corners close
            float ux = dx / len * width / 2, uy = dy / len * width / 2, nx = -uy, ny = ux;
            SDL_FPoint q[4] = {{a.x - ux + nx, a.y - uy + ny}, {b.x + ux + nx, b.y + uy + ny},
                               {b.x + ux - nx, b.y + uy - ny}, {a.x - ux - nx, a.y - uy - ny}};
            for (int k : {0, 1, 2, 0, 2, 3}) v.push_back({q[k], c, {0, 0}});
        }
        if (!v.empty()) SDL_RenderGeometry(renderer_, nullptr, v.data(), (int)v.size(), nullptr, 0);
    }
    // The mockup's buttons: corners cut at the top right and bottom left.
    static std::vector<SDL_FPoint> clipped(SDL_FRect r, float cut, float grow = 0)
    {
        float x0 = r.x - grow, y0 = r.y - grow, x1 = r.x + r.w + grow, y1 = r.y + r.h + grow;
        float c = cut + grow * 0.41f;
        return {{x0, y0}, {x1 - c, y0}, {x1, y0 + c}, {x1, y1}, {x0 + c, y1}, {x0, y1 - c}};
    }

    // Text, its top at y (the font's ascent below it).
    void text(Font f, float size, float x, float y, std::string const &s, SDL_FColor c, float tracking = 0)
    {
        text_->draw(f, size, x, y + text_->ascent(f, size), s, c, tracking);
    }
    std::vector<std::string> wrap(Font f, float size, std::string const &s, float width)
    {
        std::vector<std::string> lines;
        std::string line;
        size_t at = 0;
        while (at <= s.size()) {
            size_t space = s.find(' ', at);
            std::string word = s.substr(at, space == std::string::npos ? std::string::npos : space - at);
            std::string tried = line.empty() ? word : line + " " + word;
            if (!line.empty() && text_->width(f, size, tried) > width) {
                lines.push_back(line);
                line = word;
            } else {
                line = tried;
            }
            if (space == std::string::npos) break;
            at = space + 1;
        }
        if (!line.empty()) lines.push_back(line);
        return lines;
    }
    // A long path with its middle left out.
    std::string fit(Font f, float size, std::string const &s, float width)
    {
        if (text_->width(f, size, s) <= width) return s;
        size_t keep = s.size();
        while (keep > 4) {
            --keep;
            size_t tail = keep * 2 / 3, head = keep - tail;
            std::string t = s.substr(0, head) + "\xE2\x80\xA6" + s.substr(s.size() - tail);
            if (text_->width(f, size, t) <= width) return t;
        }
        return s.substr(0, 1) + "\xE2\x80\xA6";
    }
    SDL_FColor tone_color(Tone t) const { return t == good ? kOk : t == warn ? kWarn : t == bad ? kBad : kDim; }

    void focus_ring(SDL_FRect r)
    {
        float o = 2 * density_;
        SDL_FRect f = {r.x - o, r.y - o, r.w + 2 * o, r.h + 2 * o};
        stroke({{f.x, f.y}, {f.x + f.w, f.y}, {f.x + f.w, f.y + f.h}, {f.x, f.y + f.h}}, true, 2 * density_, rgb(0xf2f2ee, 0.85f));
    }

    // A game button: name, then its status; returns its height.
    float game_button(int game, float x, float y, float w, bool selected, bool last_played)
    {
        float em = em_;
        std::string id = game == RA2_ENGINE_YR ? "yr" : "ra2";
        GameStatus const &st = status_[game];
        float pl = 1.1f * em, pr = 1.0f * em, pt = 0.7f * em, pb = 0.65f * em;
        float name_size = 1.2f * em, status_size = 0.8f * em, status_line = status_size * 1.3f;
        std::string status = st.text + (last_played && st.available && st.tone == good ? " \xC2\xB7 last played" : "");
        std::vector<std::string> lines = wrap(Font::ui, status_size, status, w - pl - pr);
        float h = pt + name_size * 1.25f + 0.15f * em + status_line * lines.size() + pb;
        SDL_FRect r = {x, y, w, h};
        buttons_.push_back({id, r, st.available});
        bool hot = st.available && (hover_ == id || pressed_ == id);
        float bright = hot ? 1.15f : 1.0f, alpha = st.available ? 1.0f : 0.5f;
        float cut = 0.9f * em;
        if (selected && st.available)       // the glow: 1.2em of red, fading
            for (int i = 8; i >= 1; --i) {
                float g = 1.2f * em * i / 8;
                float a = 0.45f * (1 - (float)i / 9) * (1 - (float)i / 9) * 0.55f;
                stroke(clipped(r, cut, g), true, 1.2f * em / 8 + 1, rgb(0xd8322a, a));
            }
        polygon(clipped(r, cut), scaled(kSteelHi, bright, alpha), scaled(kSteel, bright, alpha), r.y, r.y + r.h);
        if (selected && st.available)       // the inset bar
            polygon({{r.x, r.y}, {r.x + 0.3f * em, r.y}, {r.x + 0.3f * em, r.y + r.h - cut + 0.3f * em}, {r.x, r.y + r.h - cut}},
                    kRed, kRed, r.y, r.y + r.h);
        stroke(clipped(r, cut, -0.05f * em), true, 0.1f * em, scaled(selected && st.available ? kRed : kEdge, bright, alpha));
        float ty = y + pt;
        text(Font::display, name_size, x + pl, ty, upper(game_name(game)), scaled(kFg, bright, alpha), 0.1f);
        ty += name_size * 1.25f + 0.15f * em;
        SDL_FColor sc = scaled(tone_color(st.tone), 1, alpha);
        for (std::string const &l : lines) {
            text(Font::ui, status_size, x + pl, ty, l, sc);
            ty += status_line;
        }
        if (keyboard_ && focus_ == id) focus_ring(r);
        return h;
    }

    // A small display-face button (the mockup's .sbtn); returns its width.
    float small_button(std::string const &id, float x, float y, std::string const &label, bool enabled, bool primary = false,
                       bool measure_only = false)
    {
        float size = 0.78f * em_;
        std::string shown = upper(label);
        float tw = text_->width(Font::display, size, shown, 0.12f);
        float w = tw + 2 * 0.8f * size, h = size * 1.25f + 2 * 0.5f * size;
        if (measure_only) return w;
        SDL_FRect r = {x, y, w, h};
        buttons_.push_back({id, r, enabled});
        bool hot = enabled && (hover_ == id || pressed_ == id);
        float alpha = enabled ? 1.0f : 0.5f;
        fill(r, primary ? scaled(kRed, hot ? 1.12f : 1, alpha) : rgb(0x3a424d, 0.6f * alpha * (hot ? 1.3f : 1)));
        SDL_FColor border = primary ? kRed : hot ? kFg : kEdge;
        float b = 0.1f * size;
        stroke({{r.x + b / 2, r.y + b / 2}, {r.x + r.w - b / 2, r.y + b / 2}, {r.x + r.w - b / 2, r.y + r.h - b / 2},
                {r.x + b / 2, r.y + r.h - b / 2}}, true, b, scaled(border, 1, alpha));
        text(Font::display, size, x + 0.8f * size, y + 0.5f * size + size * 0.1f, shown, scaled(kFg, 1, alpha), 0.12f);
        if (keyboard_ && focus_ == id) focus_ring(r);
        return w;
    }
    float small_button_height() const { return 0.78f * em_ * 1.25f + 0.78f * em_; }

    // The backdrop: the game's, scaled to cover; else the mockup's gradient, grid and range rings.
    void paint_backdrop(float w, float h, bool first_run)
    {
        if (backdrop_) {
            float tw = 0, th = 0;
            SDL_GetTextureSize(backdrop_, &tw, &th);
            float s = fmaxf(w / tw, h / th);
            SDL_FRect dst = {(w - tw * s) / 2, (h - th * s) / 2, tw * s, th * s};
            SDL_RenderTexture(renderer_, backdrop_, nullptr, &dst);
            return;
        }
        fill({0, 0, w, h}, rgb(0x090a0c));
        float cx = w * 0.32f, cy = h * 0.55f, radius = w * 0.7f;
        SDL_FColor stops[3] = {first_run ? rgb(0x1a1e24) : rgb(0x3a1d1b), rgb(0x15181d), rgb(0x090a0c)};
        float at[3] = {0, 0.55f * radius, radius};
        const int n = 72;
        std::vector<SDL_Vertex> v;
        for (int ring = 0; ring < 2; ++ring)
            for (int i = 0; i < n; ++i) {
                float a0 = 2 * kPi * i / n, a1 = 2 * kPi * (i + 1) / n;
                SDL_FPoint p[4] = {{cx + cosf(a0) * at[ring], cy + sinf(a0) * at[ring]},
                                   {cx + cosf(a1) * at[ring], cy + sinf(a1) * at[ring]},
                                   {cx + cosf(a1) * at[ring + 1], cy + sinf(a1) * at[ring + 1]},
                                   {cx + cosf(a0) * at[ring + 1], cy + sinf(a0) * at[ring + 1]}};
                SDL_FColor c[4] = {stops[ring], stops[ring], stops[ring + 1], stops[ring + 1]};
                for (int k : {0, 1, 2, 0, 2, 3}) v.push_back({p[k], c[k], {0, 0}});
            }
        SDL_RenderGeometry(renderer_, nullptr, v.data(), (int)v.size(), nullptr, 0);
        float step = fmaxf(14 * density_, w / 48), line = density_;
        SDL_FColor grid = rgb(0xa0aab9, 0.07f);
        for (float x = 0; x < w; x += step) fill({x, 0, line, h}, grid);
        for (float y = 0; y < h; y += step) fill({0, y, w, line}, grid);
        SDL_FColor ring = rgb(0xd8322a, 0.35f);
        for (float rr : {h * 0.14f, h * 0.26f, h * 0.38f}) {
            std::vector<SDL_FPoint> circle;
            for (int i = 0; i < 128; ++i) circle.push_back({cx + cosf(2 * kPi * i / 128) * rr, cy + sinf(2 * kPi * i / 128) * rr});
            stroke(circle, true, 1.2f * density_, ring);
        }
        stroke({{cx - h * 0.45f, cy}, {cx + h * 0.45f, cy}}, false, 1.2f * density_, ring);
        stroke({{cx, cy - h * 0.45f}, {cx, cy + h * 0.45f}}, false, 1.2f * density_, ring);
    }

    void draw()
    {
        int full_w = 0, full_h = 0;
        SDL_GetCurrentRenderOutputSize(renderer_, &full_w, &full_h);
        int window_w = 0, window_h = 0;
        SDL_GetWindowSize(window_, &window_w, &window_h);
        density_ = window_w > 0 ? (float)full_w / (float)window_w : 1;
        if (density_ < 0.5f) density_ = 1;
#ifdef __ANDROID__
        // SDL's window size is in pixels on Android: points are its density-independent pixels (lane A1).
        if (float scale = SDL_GetWindowDisplayScale(window_); scale > 0) density_ *= scale;
#endif
        float W = (float)full_w, H = (float)full_h;
        // The safe area (a phone's camera cut-out and rounded corners), in pixels.
        float ax = 0, ay = 0, aw = W, ah = H;
#ifdef __ANDROID__
        // Android (lane A3): the game's own edges (hostos::usable_rect, in the window's pixels, which SDL's window
        // coordinates are there; not SDL's safe area, which also takes the back gesture's strips at both sides).
        hostos::Rect usable;
        if (hostos::usable_rect(window_, &usable) && usable.w > 0 && usable.h > 0) {
            float px = window_w > 0 ? W / (float)window_w : 1;
            ax = (float)usable.x * px, ay = (float)usable.y * px, aw = (float)usable.w * px, ah = (float)usable.h * px;
            if (aw > W - ax) aw = W - ax;
            if (ah > H - ay) ah = H - ay;
        }
#else
        SDL_Rect safe;
        if (SDL_GetWindowSafeArea(window_, &safe) && safe.w > 0 && safe.h > 0) {
            ax = safe.x * density_, ay = safe.y * density_, aw = safe.w * density_, ah = safe.h * density_;
            if (aw > W - ax) aw = W - ax;
            if (ah > H - ay) ah = H - ay;
        }
#endif
        float right_inset = W - (ax + aw);
        // The page's em: 14 points in an 800x600 window, between 10 and 18 points.
        float em_pt = fminf(aw / density_ / 57.0f, ah / density_ / 40.0f);
        em_pt = em_pt < 10 ? 10 : em_pt > 18 ? 18 : em_pt;
        em_ = em_pt * density_;
        float em = em_;
        buttons_.clear();
        bool first_run = LAUNCHER_IMPORTS ? !gamefiles::is_dir(game_files_dir()) : data_dir_.empty();

        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        fill({0, 0, W, H}, kInk);
        paint_backdrop(W, H, first_run);

        // The panel.
        bool phone = LAUNCHER_IMPORTS;
        float pw = (phone ? 25 : 24) * em;
        if (pw > aw * 0.62f) pw = aw * 0.62f;
        float px0 = ax + aw - pw;
        SDL_FRect panel = {px0, 0, W - px0, H};
        polygon({{panel.x, 0}, {W, 0}, {W, H}, {panel.x, H}}, rgb(0x14171c, 0.92f), rgb(0x0c0e11, 0.96f), 0, H);
        fill({panel.x - 0.15f * em, 0, 0.15f * em, H}, kEdge);
        fill({panel.x - 0.15f * em, 0, 0.15f * em, 4 * em}, kRed);
        float pad_t = (phone ? 1.2f : 2.0f) * em + ay, pad_l = (phone ? 1.6f : 1.8f) * em, pad_r = (phone ? 1.6f : 1.8f) * em;
        float pad_b = (phone ? 1.0f : 1.6f) * em;
        float x = panel.x + pad_l, cw = ax + aw - pad_r - x;
        float gap = (phone ? 0.6f : 0.9f) * em;
        float y = pad_t;
        (void)right_inset;

        text(Font::display_bold, 2.1f * em, x, y, "RA2", kFg, 0.12f);
        y += 2.1f * em + gap - 0.3f * em;
        text(Font::display, 0.82f * em, x, y, "SELECT OPERATION", kDim, 0.22f);
        y += 0.82f * em * 1.25f + gap + 0.4f * em;

        // The game the player would start: the focused game button, else the game played last.
        int selected = focus_ == "yr" ? RA2_ENGINE_YR : focus_ == "ra2" ? RA2_ENGINE_RA2
                       : status_[preferred_].available ? preferred_ : status_[1 - preferred_].available ? 1 - preferred_ : -1;
        for (int g = 0; g < 2; ++g) {
            y += game_button(g, x, y, cw, g == selected, g == preferred_);
            y += 0.6f * em;
        }
        y += gap - 0.6f * em;

        float sbh = small_button_height();
        if (first_run) {
#ifdef __ANDROID__
            std::string note = "Import the game folder you copied to this device or a USB drive.";
#else
            std::string note = LAUNCHER_IMPORTS ? "Import the game folder you copied to Files."
                                                : "Choose the folder of your installed Red Alert 2.";
#endif
            float size = 0.85f * em;
            std::vector<std::string> lines = wrap(Font::ui, size, note, cw - 0.9f * size);
            float nh = lines.size() * size * 1.35f;
            fill({x, y, 0.2f * size, nh}, kRed);
            for (size_t i = 0; i < lines.size(); ++i) text(Font::ui, size, x + 0.9f * size, y + i * size * 1.35f, lines[i], kDim);
            y += nh + gap;
        } else {
            float size = 0.8f * em, line = size * 1.3f;
#if LAUNCHER_IMPORTS
            text(Font::ui, size, x, y, "Game files", kDim);
            text(Font::mono, size, x, y + line + 0.3f * size, "Imported into the app", kFg);
#else
            text(Font::ui, size, x, y, "Game folder", kDim);
            text(Font::mono, size, x, y + line + 0.3f * size, fit(Font::mono, size, data_dir_, cw), kFg);
#endif
            y += 2 * line + 0.3f * size + gap;
        }
        if (!folder_note_.empty()) {
            float size = 0.8f * em;
            std::vector<std::string> lines = wrap(Font::ui, size, folder_note_, cw);
            if (lines.size() > 4) lines.resize(4);
            for (size_t i = 0; i < lines.size(); ++i) text(Font::ui, size, x, y + i * size * 1.3f, lines[i], tone_color(folder_tone_));
            y += lines.size() * size * 1.3f + gap;
        }
#if LAUNCHER_IMPORTS
#ifdef __ANDROID__
        // Import Mods beside it (lane A3): Android keeps other apps and a computer out of the app's Mods folder.
        {
            float iw = small_button("import", x, y, "Import Game Files\xE2\x80\xA6", !picking_, first_run);
            if (!first_run) small_button("mods", x + iw + 0.5f * em, y, "Import Mods\xE2\x80\xA6", !picking_);
        }
#else
        small_button("import", x, y, "Import Game Files\xE2\x80\xA6", !picking_, first_run);
#endif
#else
        float bx = x;
        bx += small_button("change", bx, y, first_run ? "Choose Folder\xE2\x80\xA6" : "Change\xE2\x80\xA6", !picking_, first_run) + 0.5f * em;
        if (!first_run) small_button("recheck", bx, y, "Check Again", !picking_);
#endif
        y += sbh + gap;

        if (!first_run) {
            // "Start directly next time": the box and its label are one button.
            float size = 0.82f * em, box = size;
            std::string label = "Start directly next time";
            std::string hint = LAUNCHER_IMPORTS ? "Shown again after Exit Game in the main menu."
                                                : "Shown again with --launcher, or launcher=1 in the settings.";
            std::vector<std::string> hints = wrap(Font::ui, 0.72f * em, hint, cw - box - 0.6f * size);
            float rh = size * 1.3f + hints.size() * 0.72f * em * 1.3f;
            SDL_FRect row = {x, y, cw, rh};
            buttons_.push_back({"always", row, true});
            bool hot = hover_ == "always";
            SDL_FRect b = {x, y + 0.15f * size, box, box};
            fill(b, always_ ? kRed : rgb(0x3a424d, hot ? 0.9f : 0.6f));
            stroke({{b.x, b.y}, {b.x + b.w, b.y}, {b.x + b.w, b.y + b.h}, {b.x, b.y + b.h}}, true, 0.08f * size,
                   always_ ? kRed : hot ? kFg : kEdge);
            if (always_)
                stroke({{b.x + 0.22f * box, b.y + 0.52f * box}, {b.x + 0.42f * box, b.y + 0.72f * box}, {b.x + 0.8f * box, b.y + 0.28f * box}},
                       false, 0.13f * box, kFg);
            text(Font::ui, size, x + box + 0.6f * size, y, label, hot ? kFg : kDim);
            for (size_t i = 0; i < hints.size(); ++i)
                text(Font::ui, 0.72f * em, x + box + 0.6f * size, y + size * 1.3f + i * 0.72f * em * 1.3f, hints[i], rgb(0xa9adb3, 0.75f));
            if (keyboard_ && focus_ == "always") focus_ring(row);
            y += rh + gap;
        }

#if !LAUNCHER_IMPORTS
        // The foot, at the bottom: Settings Folder and Quit.
        float fy = H - pad_b - sbh - (H - (ay + ah));
        if (fy < y) fy = y;
        small_button("settings", x, fy, "Settings Folder", true);
        float qw = small_button("quit", 0, 0, "Quit", true, false, true);
        small_button("quit", x + cw - qw, fy, "Quit", true);
#endif

        // The disclaimer, top left.
        float lsize = 0.78f * em;
        float lx = ax + 2.4f * em, lw = fminf(28 * lsize, px0 - lx - 2 * em);
        if (lw > 6 * lsize) {
            std::vector<std::string> legal = wrap(Font::ui, lsize, "Unofficial fan port. Not affiliated with or endorsed by "
                                                                   "Electronic Arts. Uses your own copy of the game.", lw);
            for (size_t i = 0; i < legal.size(); ++i)
                text(Font::ui, lsize, lx, ay + 1.6f * em + i * lsize * 1.35f, legal[i], rgb(0xf2f2ee, 0.6f));
        }
    }

    void dump()
    {
        if (dump_prefix_.empty() || !renderer_) return;
        SDL_Surface *shot = SDL_RenderReadPixels(renderer_, nullptr);
        if (!shot) return;
        std::string path = dump_prefix_ + "-" + std::to_string(dumps_++) + ".bmp";
        if (SDL_SaveBMP(shot, path.c_str())) fprintf(stderr, "launcher: screen %s\n", path.c_str());
        SDL_DestroySurface(shot);
    }
};

}  // namespace

int Screen::dumps_ = 0;     // numbered across showings (iOS: again after Exit Game)

bool game_ready(int game, std::string const &data_dir)
{
#if LAUNCHER_IMPORTS
    (void)data_dir;
    return gamefiles::missing_mix(game_data_dir(), build_game(game)).empty();
#else
    return gamefiles::is_dir(data_dir) && gamefiles::missing_mix(data_dir, build_game(game)).empty();
#endif
}

Choice run(int preferred, std::string const &data_dir, Settings const &settings, std::string const &settings_path,
           SDL_Window *window)
{
    Screen screen(preferred == RA2_ENGINE_YR ? RA2_ENGINE_YR : RA2_ENGINE_RA2, data_dir, settings, settings_path);
    return screen.run(window);
}

}  // namespace launcher
