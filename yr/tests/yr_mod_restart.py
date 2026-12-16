#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ctest yr-native-mod-restart (lane C16): the Mod settings page's in-process restart, as the combined app does it on
iOS (where it cannot relaunch itself), run on the Mac with RA2_NATIVE_TEST_ENGINE_RESTART=1. A small synthetic mod and
a map pack are made here at test time (no game data: a mod.ini, a keyboard INI and a .zip holding one text file named
as a map), then the combined app (--app, a fresh HOME) is driven through its test hooks:

  - RA2_NATIVE_TEST_OPEN_MODS=1: the main menu's Options, then Enhancements, then the Mod settings page;
  - RA2_NATIVE_TEST_MODS_IMPORT: the mod added into Mods and the pack into MapPacks, as Add does (the pack's .zip
    unpacked and its map lifted to the pack's top);
  - RA2_NATIVE_TEST_MODS_PACKS / _PICK: the pack turned on and the mod chosen, then Ok on both pages;

then checked through the log: the restart waits for the main menu, Yuri's Revenge ends and starts again in the same
process (not Red Alert 2), and the new start reads the mod and the map pack.

  yr_mod_restart.py --binary <RA2YR.app/Contents/MacOS/RA2 or ra2yr-native> --data-dir <game folder> --work <dir>

Skipped (77) without the installed game (gamemd.exe in --data-dir).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tests'))
import game_process  # noqa: E402  (tests: the game's process group, lane C19)

BAD = re.compile(r'unrecovered|\btrap\b|signal \d+|SIG(SEGV|BUS|ILL|ABRT|FPE)|crash:', re.I)

MOD_INI = """\
[Mod]
Name=Synthetic restart mod
Description=Made by yr_mod_restart.py
Game=YR

[Renames]
KEYBOARDMD.INI=TRKEYS.INI
"""
KEYS_INI = "; a keyboard file of no keys (the game's defaults)\n"
PACK_MAP = "; not a real map: the pack's archive is unpacked and this lifted to the pack's top\n[Basic]\nName=Restart test\n"

# In order: each must follow the one before it in the log.
STEPS = [
    (r"mods: test: the main menu's Options", 'the main menu\'s Options was not pressed'),
    (r'mods: added map pack .*/MapPacks/TestPack ', 'the map pack was not added'),
    (r'mods: added mod .*/Mods/TestRestartMod ', 'the mod was not added'),
    (r'mods: test pick TestRestartMod \(row [1-9]', 'the mod was not listed on the Mod settings page'),
    (r'app: mod TestRestartMod chosen: the game starts again at the main menu', 'the restart did not wait for the main menu'),
    (r'engine: restart: ending this game to start it again', 'the game was not ended for the restart'),
    (r"one-game: swap: Yuri's Revenge next", 'the same game did not start again'),
    (r'map pack: TestPack from ', 'the new start did not read the map pack'),
    (r'mod: TestRestartMod from ', 'the new start did not read the mod'),
]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--binary', required=True)
    ap.add_argument('--data-dir', default='')
    ap.add_argument('--work', required=True)
    ap.add_argument('--timeout', type=int, default=240)
    a = ap.parse_args()
    if not a.data_dir or not os.path.exists(os.path.join(a.data_dir, 'gamemd.exe')):
        print('skipped: no Yuri\'s Revenge install (gamemd.exe) in --data-dir')
        return 77
    work = os.path.abspath(a.work)
    shutil.rmtree(work, ignore_errors=True)
    src = os.path.join(work, 'src')
    mod = os.path.join(src, 'TestRestartMod')
    pack = os.path.join(src, 'TestPack')
    os.makedirs(mod)
    os.makedirs(pack)
    for name, text in (('mod.ini', MOD_INI), ('TRKEYS.INI', KEYS_INI)):
        with open(os.path.join(mod, name), 'w') as f:
            f.write(text)
    with zipfile.ZipFile(os.path.join(pack, 'tr_maps.zip'), 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('tr_maps/trpack.map', PACK_MAP)
    home = os.path.join(work, 'home')
    os.makedirs(home)
    env = dict(os.environ)
    for k in ('RA2_NATIVE_ENHANCEMENTS', 'RA2_NATIVE_SETUP', 'RA2_DATA_DIR', 'RA2_NATIVE_MOD', 'RA2_NATIVE_MAP_PACKS',
              'RA2_NATIVE_SETTINGS', 'RA2_NATIVE_GAME_MODE', 'RA2_NATIVE_GAME_OPTIONS'):
        env.pop(k, None)
    env.update({'HOME': home, 'RA2_NATIVE_LOG_STDERR': '1', 'RA2_NATIVE_IGNORE_FOCUS': '1', 'RA2_NATIVE_MOVIE_SKIP': '1',
                'RA2_NATIVE_LAUNCHER': '0', 'RA2_NATIVE_TEST_ENGINE_RESTART': '1', 'RA2_NATIVE_TEST_OPEN_MODS': '1',
                'RA2_NATIVE_TEST_MODS_IMPORT': 'MapPacks:%s;Mods:%s' % (pack, mod),
                'RA2_NATIVE_TEST_MODS_PACKS': 'TestPack', 'RA2_NATIVE_TEST_MODS_PICK': 'TestRestartMod'})
    cmd = [a.binary, '--game=yr', '--app', '--data-dir', a.data_dir, '--game-args=-noaudio']
    log_path = os.path.join(work, 'run.log')
    done = re.compile(STEPS[-1][0])
    with open(log_path, 'w') as log, game_process.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT) as p:
        deadline = time.monotonic() + a.timeout
        seen_at = None
        while time.monotonic() < deadline and p.poll() is None:
            time.sleep(0.5)
            text = open(log_path, errors='replace').read()
            if seen_at is None and done.search(text):
                seen_at = time.monotonic()
            # A few seconds of the new start past the mod's line: it reaches its main menu without a fault.
            if seen_at is not None and time.monotonic() - seen_at > 10:
                break
        code = p.poll()
    text = open(log_path, errors='replace').read()
    failures = []
    at = 0
    for pattern, message in STEPS:
        m = re.compile(pattern).search(text, at)
        if not m:
            failures.append(message)
            continue
        at = m.end()
    lifted = os.path.join(home, 'Library', 'Application Support', 'RA2Native', 'MapPacks', 'TestPack', 'trpack.map')
    if not os.path.exists(lifted):
        failures.append('the map pack\'s .zip was not unpacked to its top (%s)' % lifted)
    bad = [l for l in text.splitlines() if BAD.search(l)]
    if bad:
        failures.append('a fault: %s' % bad[0])
    if code is not None:
        failures.append('the app ended by itself (exit %s)' % code)
    for f in failures:
        print('FAIL: ' + f)
    print('%s (%s)' % ('FAIL' if failures else 'OK: the mod chosen started the same game again with it and the map pack',
                       work))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
