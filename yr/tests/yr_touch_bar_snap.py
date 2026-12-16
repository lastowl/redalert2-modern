#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ctest yr-native-touch-bar-snap (lane P108; built with -DRA2_NATIVE_YR=ON): a tap just off a command-bar
button is that button's (platform/sdl/host.cpp touch_snap; the RA2 game's check is ra2-main-touch-bar-snap).

yr_touch_team.py's steps with every touch above Team 1 instead of on it (`@team=1/dx,dy`: game pixels from
the button's middle, the host's point of the bar's Team 1). At 800x600 the bar's buttons are 52x32 game pixels
side by side along its 32 rows (568-599), so a miss is above them, over the map; the zone reaches half a
button's height (16 rows) above them:
  frame 150  a tap 10 rows above the button (26 above its middle): the empty team takes the first tank;
  frame 300  a hold 8 rows above it, 20 pixels left of its middle: the team becomes the second tank;
  frame 480  a tap 4 rows above it, 20 pixels right of its middle: the team, the second tank alone, selected.
A unit at the map's edge there takes the tap (the rule: units come first); the skirmish's start positions
vary, so such a run is played again (up to three runs). Two taps that must stay where they are: frame 520, 24 rows above the button (past the zone), and frame 540,
the middle of the map. The groups are yr_touch_team.py's.

  yr_touch_bar_snap.py --binary <yr-native> --data-dir <game folder> --work <dir>
Skipped (77) without the installed game (gamemd.exe in --data-dir) and for the Windows build.
"""
import argparse
import importlib
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tests'))
import game_process  # noqa: E402

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
combat = importlib.import_module('yr_combat')
ABOVE, BESIDE, BELOW, FAR = '@team=1/0,-26', '@team=1/-20,-24', '@team=1/20,-20', '@team=1/0,-40'
SCRIPT = combat.SCRIPT + ''.join(l + '\n' for l in (
    '150 tdown %s' % ABOVE, '150 tup %s' % ABOVE,
    '300 tdown %s' % BESIDE, '350 tup %s' % BESIDE,
    '480 tdown %s' % BELOW, '480 tup %s' % BELOW,
    '520 tdown %s' % FAR, '520 tup %s' % FAR,
    '540 tdown 300 200', '540 tup 300 200'))
ORDERS = '100 select MTNK 0; 220 select MTNK 1; 250 groups MTNK; 400 groups MTNK; 420 select MTNK 0; 510 groups MTNK'
GROUPS = re.compile(r'^harness-groups MTNK((?: -?\d+\*?)+)$', re.M)
SNAP = re.compile(r'^touch: (tap|hold) at (-?\d+),(-?\d+) snapped to the command bar button at (-?\d+),(-?\d+)$', re.M)
TAP = re.compile(r'^touch: tap \(held', re.M)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--binary', required=True)
    ap.add_argument('--data-dir', default='')
    ap.add_argument('--work', required=True)
    ap.add_argument('--seconds', type=int, default=60)
    a = ap.parse_args()
    if not a.data_dir or not os.path.exists(os.path.join(a.data_dir, 'gamemd.exe')):
        print('skipped: no Yuri\'s Revenge install (gamemd.exe) in --data-dir')
        return 77
    if a.binary.lower().endswith('.exe'):
        print('skipped: the Windows build has no touch host')
        return 77
    shutil.rmtree(a.work, ignore_errors=True)
    os.makedirs(os.path.join(a.work, 'w'))
    with open(os.path.join(a.work, 'w', 'RA2MD.INI'), 'w') as f:
        f.write(combat.SETTINGS)
    script = os.path.join(a.work, 'snap.script')
    with open(script, 'w') as f:
        f.write(SCRIPT)
    env = dict(os.environ, RA2_NATIVE_MOVIE_SKIP='1', RA2_NATIVE_IGNORE_FOCUS='1', RA2_NATIVE_MSG_LOG='0',
               RA2_NATIVE_TOUCH_UI='1', RA2_NATIVE_ORDERS=ORDERS)
    env.pop('RA2_NATIVE_FORCE_END', None)
    cmd = [a.binary, '--data-dir', a.data_dir, '--run-to=never', '--run-seconds=%d' % a.seconds,
           '--write-dir=' + os.path.join(a.work, 'w'), '--input-script=' + script, '--game-args=-noaudio -CD.']
    for attempt in range(3):
        with open(os.path.join(a.work, 'run.log'), 'w') as log:
            game_process.run(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=a.seconds + 120)
        text = open(os.path.join(a.work, 'run.log'), errors='replace').read()
        # The skirmish's start positions vary: a unit of the player's can stand at the map's bottom-left
        # edge, where a tap is the unit's, not the bar's (touch_snap's rule). Played again then.
        blocked = re.findall(r'^touch: tap at .* on an object .*$', text, re.M)
        if not blocked:
            break
        print('attempt %d: %s: played again' % (attempt + 1, blocked[0]))
    groups = [m.group(1).split() for m in GROUPS.finditer(text)]
    failures = []
    want = [(['0', '-1*'], 'a tap above Team 1: the empty team takes the first tank'),
            (['-1', '0*'], 'a hold above Team 1, to the left: the second tank in it instead'),
            (['-1', '0*'], 'a tap above Team 1, to the right: the second tank alone selected')]
    for i, (prefix, what) in enumerate(want):
        got = groups[i][:2] if i < len(groups) else None
        print('%s: %s' % (what, got))
        if got != prefix:
            failures.append('%s: got %s' % (what, got))
    snaps = SNAP.findall(text)
    for s in snaps:
        print('snapped: %s at %s,%s to %s,%s' % s)
    kinds = [s[0] for s in snaps]
    if kinds != ['tap', 'hold', 'tap']:
        failures.append('snapped %s, not the tap, the hold and the tap above Team 1 (the far taps must not snap)' % kinds)
    elif len(set((s[3], s[4]) for s in snaps)) != 1:
        failures.append('the snaps went to different points: %s' % [(s[3], s[4]) for s in snaps])
    taps = len(TAP.findall(text))
    if taps < 4:
        failures.append('%d taps clicked, not 4 (the two far taps are missing)' % taps)
    if 'touch: hold on team button 1' not in text:
        failures.append('no "touch: hold on team button 1" (the hold above Team 1 was not moved onto it)')
    bad = sorted(set(l for l in text.splitlines() if combat.BAD.search(l)))
    if bad:
        failures.append('traps or faults: %s' % '; '.join(bad[:5]))
    for f in failures:
        print('FAIL: ' + f)
    print('%s: taps and a hold just above Team 1 are its, taps away from the bar are not (%s)' % ('FAIL' if failures else 'OK', a.work))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
