#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ctest ra2-native-enhancement-presets and yr-native-enhancement-presets: the Enhancements page's three presets.

Original (the original look), Balanced (Enhanced without HD vehicles: much less CPU and battery on a phone) and
Enhanced (platform/sdl/enhancements.cpp preset_values), and a phone or tablet's first start on Balanced.

Runs (each a fresh write folder, 800x600):
  desktop  no page: the start's settings are the defaults, "enhancements: preset Original (the defaults)".
  phone    RA2_NATIVE_TOUCH_FIRST=1 (a phone or tablet: Android, the iPhone/iPad app) with no saved settings: the start
           takes Balanced, "enhancements: preset Balanced (a phone or tablet's first start)", vsync on, HD vehicles off.
  Original, Balanced, Enhanced
           Options -> Enhancements -> the preset's button -> Ok: "enhancements: preset on accepting: <name>" with HD
           vehicles off, off and 2. The column's buttons: Ok 720,220, Original 720,262, Balanced 720,304,
           Enhanced 720,346 (port/src/native_dialogs.cpp).
Skipped (77) without the installed game.

  enhancement_presets.py --game ra2|yr --binary <ra2-native|yr-native> --data-dir <game folder> [--game-exe <exe>] --work <dir>
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import game_process  # noqa: E402

BUTTONS = {'Original': 262, 'Balanced': 304, 'Enhanced': 346}
HD = {'Original': 'off', 'Balanced': 'off', 'Enhanced': '2'}


def run(a, name, script, env_extra, seconds):
    work = os.path.join(a.work, name)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, 'write'))
    os.makedirs(os.path.join(work, 'home'))
    ini = 'RA2MD.INI' if a.game == 'yr' else 'RA2.INI'
    with open(os.path.join(work, 'write', ini), 'w') as f:
        f.write('[Video]\r\nScreenWidth=800\r\nScreenHeight=600\r\n')
    with open(os.path.join(work, 'input.script'), 'w') as f:
        f.write(script)
    env = game_process.game_env(dict(os.environ, RA2_NATIVE_MOVIE_SKIP='1', RA2_NATIVE_IGNORE_FOCUS='1',
                                     HOME=os.path.join(work, 'home')))
    for k in ('RA2_NATIVE_ENHANCEMENTS', 'RA2_NATIVE_WINDOW_SIZE', 'RA2_GAME_EXE', 'RA2_NATIVE_TOUCH_FIRST',
              'RA2_NATIVE_SETTINGS'):
        env.pop(k, None)
    env.update(env_extra)
    if a.game_exe:
        env['RA2_GAME_EXE'] = a.game_exe
    cmd = [a.binary, '--data-dir', a.data_dir, '--run-to=never', '--run-seconds=%d' % seconds,
           '--write-dir=' + os.path.join(work, 'write'), '--game-args=-noaudio',
           '--input-script=' + os.path.join(work, 'input.script')]
    with open(os.path.join(work, 'run.log'), 'w') as log:
        game_process.run(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=seconds + 90)
    return open(os.path.join(work, 'run.log'), errors='replace').read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', choices=['ra2', 'yr'], default='ra2')
    ap.add_argument('--binary', required=True)
    ap.add_argument('--data-dir', default='')
    ap.add_argument('--game-exe', default='')
    ap.add_argument('--work', required=True)
    a = ap.parse_args()
    need = os.path.join(a.data_dir, 'gamemd.exe') if a.game == 'yr' else (a.game_exe or os.path.join(a.data_dir, 'game.exe'))
    if not a.data_dir or not need or not os.path.exists(need):
        print('skipped: no installed game')
        return 77
    os.makedirs(a.work, exist_ok=True)
    failures = []

    text = run(a, 'desktop', '', {'RA2_NATIVE_TOUCH_FIRST': '0'}, 8)
    if 'enhancements: preset Original (the defaults)' not in text:
        failures.append('desktop: the start was not on the defaults (Original)')
    text = run(a, 'phone', '', {'RA2_NATIVE_TOUCH_FIRST': '1'}, 8)
    if "enhancements: preset Balanced (a phone or tablet's first start)" not in text:
        failures.append("phone: the first start was not on Balanced")
    if not re.search(r'^enhancements: vsync on, scaling smooth, .* hd vehicles off(, .*)?$', text, re.M):
        failures.append('phone: the first start\'s settings are not Balanced\'s')
    if not re.search(r'^enhancements: vsync on, .* controls classic, ', text, re.M):
        failures.append('phone: the first start\'s controls are not Classic (Balanced)')

    # The early Touch sidebar (Phone sidebar "panel") was removed: a setting still naming it is Native touch.
    text = run(a, 'old-touch-sidebar', '', {'RA2_NATIVE_TOUCH_FIRST': '0', 'RA2_NATIVE_ENHANCEMENTS': 'phonebar=panel'}, 8)
    if not re.search(r'^enhancements: touch settings: .*, phone sidebar native$', text, re.M):
        failures.append('old Touch sidebar setting: not read as Native touch')

    for name, y in BUTTONS.items():
        script = 's1+1500 click 720 388\ns2+2500 click 720 304\ns3+2500 click 720 %d\ns3+3000 click 720 220\n' % y
        text = run(a, 'page-' + name.lower(), script, {'RA2_NATIVE_TOUCH_FIRST': '0'}, 40)
        m = re.findall(r'^enhancements: preset on accepting: (\w+) \(hd vehicles (\w+)\)$', text, re.M)
        if not m:
            failures.append('%s: the page was not accepted' % name)
        elif m[-1] != (name, HD[name]):
            failures.append('%s: accepted as %s (hd vehicles %s)' % (name, m[-1][0], m[-1][1]))
        else:
            print('%s: accepted, hd vehicles %s' % (name, HD[name]))

    for f in failures:
        print('FAIL:', f)
    if not failures:
        print('PASS: the three presets, the first start (desktop Original, phone Balanced) and the old Touch sidebar setting')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
