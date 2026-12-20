#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ctest ra2-native-native-bar-taps and yr-native-native-bar-taps (the user's Mi 9, 2026-12-19): with Phone sidebar's
Native touch the command bar's buttons are shown packed side by side in a bar of their own, each its icon in a cell;
taps there went to other buttons ("the buttons are offset from where you touch": the command bar's tap zones,
host.cpp touch_snap, measured the buttons through game_to_window, which under Native touch finds the cells' icon crops,
and moved taps that were on a button onto another; with Glass a tap on a cell's plate went to the map under the bar).

A skirmish in a phone-shaped window (852x393 points) with Native touch, Solid and Glass, RA2_NATIVE_BAR_CHECK=1: the
host takes each cell's centre and four points near its corners as a tap there is taken (region_to_game, then the
tap zones) and logs whether each lands on that cell's own button of the game's bar (host.cpp native_bar_check).
Passes when every cell is "ok" and there are at least 5 cells. The panel's drawn buttons too (the tabs, Repair, Sell,
Power and the scroll column's ROW UP and ROW DOWN, added at the user's request): each at its centre and near its corners
must be that button ("native panel check"). Skipped (77) without the installed game.

  native_bar_taps.py --game ra2|yr --binary <ra2-native|yr-native> --data-dir <game folder> [--game-exe <game.exe>] --work <dir>
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import game_process  # noqa: E402

CHECK = re.compile(r'^host: native bar check: cell (\d+) .*: (ok|WRONG)$', re.M)
PANEL = re.compile(r'^host: native panel check: ([A-Z ]+) at .*: (ok|WRONG)$', re.M)


def run(a, name, enh):
    work = os.path.join(a.work, name)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, 'write'))
    os.makedirs(os.path.join(work, 'home'))
    ini = 'RA2MD.INI' if a.game == 'yr' else 'RA2.INI'
    with open(os.path.join(work, 'write', ini), 'w') as f:
        # The mode Native touch fits to the 852x393 window (main.cpp fit_panel: the map's width beside the 172-point
        # panel for 600 lines, less the solid style's 40-point bar), so the pictures show the map up to the sidebar.
        bar = 0 if 'nativestyle=glass' in enh else 40
        width = max(int((852 - 172) * (600 - 32) / (393 - bar)) & ~7, 632) + 168
        if a.game != 'yr':
            width = 800   # RA2's menus run at the mode itself (YR's at 800x600): its clicks below are for 800x600
        f.write('[Video]\r\nScreenWidth=%d\r\nScreenHeight=600\r\n%s' % (width, 'AllowHiResModes=yes\r\n' if width != 800 else ''))
    s = 's1+2500 click 720 220\ns2+1500 click 720 304\ns3+2500 click 720 262\n'
    s += '900 toolbar -21\n'   # Native touch's Diplomacy button (strip item 11), well into play
    with open(os.path.join(work, 'input.script'), 'w') as f:
        f.write(s)
    env = dict(os.environ, RA2_NATIVE_MOVIE_SKIP='1', RA2_NATIVE_IGNORE_FOCUS='1', RA2_NATIVE_WIDESCREEN='0',
               HOME=os.path.join(work, 'home'), RA2_NATIVE_TOUCH_UI='1', RA2_NATIVE_BAR_CHECK='1',
               RA2_NATIVE_WINDOW_SIZE='852x393', RA2_NATIVE_ENHANCEMENTS=enh,
               RA2_NATIVE_SETTINGS=os.path.join(work, 'settings'))
    for k in ('RA2_GAME_EXE', 'RA2_NATIVE_TOUCH_STYLE'):
        env.pop(k, None)
    if a.game_exe:
        env['RA2_GAME_EXE'] = a.game_exe
    cmd = [a.binary, '--data-dir', a.data_dir, '--run-to=never', '--run-seconds=60',
           '--write-dir=' + os.path.join(work, 'write'), '--game-args=-noaudio',
           '--input-script=' + os.path.join(work, 'input.script')]
    with open(os.path.join(work, 'run.log'), 'w') as log:
        game_process.run(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=180)
    return open(os.path.join(work, 'run.log'), errors='replace').read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', choices=['ra2', 'yr'], default='ra2')
    ap.add_argument('--binary', required=True)
    ap.add_argument('--data-dir', default='')
    ap.add_argument('--game-exe', default='')
    ap.add_argument('--work', required=True)
    a = ap.parse_args()
    need = os.path.join(a.data_dir, 'gamemd.exe') if a.game == 'yr' else a.game_exe
    if not a.data_dir or not need or not os.path.exists(need):
        print('skipped: no installed game')
        return 77
    os.makedirs(a.work, exist_ok=True)
    failures = []
    for style in ('solid', 'glass'):
        text = run(a, style, 'phonebar=native,nativestyle=' + style)
        cells = {}
        for m in CHECK.finditer(text):
            cells[int(m.group(1))] = cells.get(int(m.group(1)), True) and m.group(2) == 'ok'
        print('%s: %d cells checked, %d wrong' % (style, len(cells), sum(1 for v in cells.values() if not v)))
        for line in sorted(set(l for l in text.splitlines() if 'native bar check' in l or 'native panel check' in l)):
            print('  ' + line)
        if len(cells) < 5:
            failures.append('%s: %d of the bar\'s cells checked (want at least 5)' % (style, len(cells)))
        panel = {}
        for m in PANEL.finditer(text):
            panel[m.group(1)] = panel.get(m.group(1), True) and m.group(2) == 'ok'
        for want in ('BLDG', 'DEF', 'INF', 'VEH', 'REPAIR', 'SELL', 'POWER', 'ROW UP', 'ROW DOWN', 'STATUS'):
            if want not in panel:
                failures.append('%s: no check of the panel\'s %s' % (style, want))
            elif not panel[want]:
                failures.append('%s: a tap on the panel\'s %s lands elsewhere' % (style, want))
        # The Diplomacy button opens the game's Diplomacy screen (a skirmish: SDLG_SPECIAL, a dialog).
        at = text.find('host: strip STATUS tapped')
        if at < 0:
            failures.append('%s: the Diplomacy button was not tapped' % style)
        elif 'touch sidebar: command 11' not in text[at:]:
            failures.append('%s: the Diplomacy button did not reach the game' % style)
        elif not re.search(r'dialog #\d+ shown|CreateDialog', text[at:]):
            failures.append('%s: no dialog after the Diplomacy button' % style)
        else:
            print('%s: the Diplomacy button opened a dialog' % style)
        for c, ok in sorted(cells.items()):
            if not ok:
                failures.append('%s: a tap on cell %d lands on another button' % (style, c))
    for f in failures:
        print('FAIL: ' + f)
    print('native-bar-taps (%s): %s' % (a.game, 'failed' if failures else 'passed'))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
