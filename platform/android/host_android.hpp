// SPDX-License-Identifier: GPL-3.0-or-later
// Android's own services beyond hostos (lane A3): platform/android/host_android.cpp.
#pragma once
#include <string>

namespace android_host {
// The app's Mods folder (its external files' Mods: the game reads mods there, platform/sdl/main.cpp mod_roots).
std::string mods_dir();
// The system's document picker for mods as .zip or .rar files (any number), copied into mods_dir(); done(user, path)
// runs on SDL's main thread with mods_dir() when one or more were copied, else an empty path. False: not shown.
bool pick_mod_archives(void (*done)(void *, const char *), void *user);
}
