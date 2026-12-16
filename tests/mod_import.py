#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Mod import (platform/sdl/mod_import.cpp, the Mac's, Linux's or Windows' build of it): archives put in a Mods folder
come out as folders.

    python3 tests/mod_import.py <mod-import-check> [--wine <wine>]

The Windows build's mod-import-check.exe runs under Wine (--wine, else $RA2_NATIVE_WINE or `wine` on PATH: tests/wine.py)
in a prefix of its own; without a Wine the test is skipped (77).

Into a scratch Mods folder it puts
  * a .zip made here (deflated, one top folder that is stripped, a Finder __MACOSX/ entry, a symbolic link entry);
  * a .zip whose entry climbs out of the folder (../), which must not be unpacked at all;
  * RAR5 and RAR4 .rar files from libarchive 3.8.11's own tests (libarchive/test/*.rar.uu, BSD-2-Clause like
    vendor/libarchive; the bytes below, base64): symbolic and hard links, folders, one top folder kept as a RAR keeps
    it (no "/"), UTF-16 (Unicode) names;
then runs mod-import-check (mods::import_zips) on it and checks the files that come out, byte for byte, that every
link was skipped, nothing landed outside the folder, and that a second run unpacks nothing again.
"""
import base64
import os
import subprocess
import sys
import tempfile
import unicodedata
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import wine  # noqa: E402  (tests/wine.py: the Windows build's checker under Wine)

# test_read_format_rar5_symlink.rar.uu: file.txt, symlink.txt -> file.txt, dirlink -> dir, dir
RAR5_LINKS = base64.b64decode(
    'UmFyIRoHAQAzkrXlCgEFBgAFAQGAgACEvYyuHgIChQAGhQCkgwI4jbdcIReTfYBAAQhmaWxlLnR4dDEyMzQKYxpTOS0CAw0ABgjt'
    'wwJXjbdcAAAAAIBAAQtzeW1saW5rLnR4dAwFAQAIZmlsZS50eHSOuvx1JAIDCAAGA+3DAkmWt1wAAAAAgEABB2RpcmxpbmsHBQEB'
    'A2RpcqP/f8YXAgIABwDtgwFGlrdcAAAAAIAAAQNkaXIdd1ZRAwUEAA==')

# test_read_format_rar5_hardlink.rar.uu: file.txt, hardlink.txt (a hard link to it)
RAR5_HARDLINK = base64.b64decode(
    'UmFyIRoHAQAzkrXlCgEFBgAFAQGAgABrpMR4HgIChQAGhQCkgwI4jbdcIReTfYAAAQhmaWxlLnR4dDEyMzQK7YgC0S4CAw0ABgWk'
    'gwI4jbdcAAAAAIAAAQxoYXJkbGluay50eHQMBQQACGZpbGUudHh0HXdWUQMFBAA=')

# test_read_format_rar5_zip_in_rar.rar.uu: payload (a folder, no "/"), payload/inner.zip, payload/real_after.txt
RAR5_ONE_TOP = base64.b64decode(
    'UmFyIRoHAQAzkrXlCgEFBgAFAQGAgACIP8gmLQIDC6UBBKUBIC7hcYWAAAARcGF5bG9hZC9pbm5lci56aXAKAwKvYq+zSzHdAVBL'
    'AwQUAAAACAA4iBVd+j2XNg8AAAANAAAAGgAAAFRISVNfSVNfSU5TSURFX1RIRV9aSVAudHh0y8zLSy1SSM7PK0nNKwEAUEsBAhQA'
    'FAAAAAgAOIgVXfo9lzYPAAAADQAAABoAAAAAAAAAAAAAAAAAAAAAAFRISVNfSVNfSU5TSURFX1RIRV9aSVAudHh0UEsFBgAAAAAB'
    'AAEASAAAAEcAAAAAAAPY4VkyAgMLlQAElQAgLqZN9oAAABZwYXlsb2FkL3JlYWxfYWZ0ZXIudHh0CgMCvNivs0sx3QFpIGFtIGEg'
    'cmVhbCByYXIgZW50cnntpSijHQIDCwABABCAAAAHcGF5bG9hZAoDAvvEr7NLMd0BHXdWUQMFBAA=')

# test_read_format_rar.rar.uu (RAR 2.9 compressed): test.txt, testlink -> test.txt, testdir/test.txt, testdir, testemptydir
RAR4 = base64.b64decode(
    'UmFyIRoHAM+QcwAADQAAAAAAAACEUnQgkDIAFAAAABQAAAADQqLIvrd22j4UMAgApIEAAHRlc3QudHh0gAi3dto+t3baPnRlc3Qg'
    'dGV4dCBkb2N1bWVudA0KnS90IJAyAAgAAAAIAAAAA3tEybbRTNg+FDAIAP+hAAB0ZXN0bGlua8AI0UzYPlBf2j50ZXN0LnR4dM3g'
    'dCCQOgAUAAAAFAAAAANCosi+Y3faPhQwEACkgQAAdGVzdGRpclx0ZXN0LnR4dMDMY3faPmN32j50ZXN0IHRleHQgZG9jdW1lbnQN'
    'CqHIdOCQMQAAAAAAAAAAAAMAAAAAY3faPhQwBwDtQQAAdGVzdGRpcsDMY3faPmR32j7m53TgkDYAAAAAAAAAAAADAAAAAJ2r1T4U'
    'MAwA7UEAAHRlc3RlbXB0eWRpcoDMnavVPsVd2j7EPXsAQAcA')

# test_read_format_rar_unicode.rar.uu: UTF-16 names (Japanese), a folder, a symbolic link
RAR4_UNICODE = base64.b64decode(
    'UmFyIRoHAM+QcwAADQAAAAAAAACoKXQgkpQAAAAAAAAAAAACAAAAACJp4T4UMG8AIAAAAJVcgr6C5lyQVoK1gqKDdINIg4uDX1yQ'
    'VotLg2WDTINYg2cgg2iDTIOFg4GDk4NnLnR4dACIaGhgMIgwXKqwZVcwRDDVMKipMOswwDBcqrBlj4nGMK0workwyDAgyTCqrTDl'
    'MOEw8zCAyDAudHgAdADwJjmE5Jh0IJKTAAUAAAAFAAAAAtydb0K2VHQ+FDBuACAAAACVXIK+guZcir+OmpK3gqKDdINAg0ODi5a8'
    'bG9uZy1maWxlbmFtZS1pbi2Kv46aLnR4dACIaGhgMIgwXKoib1dbd5VEMKrVMKEwpDDrMIANVGxvbgBnLWZpAGxlbmEAbWUtaQpu'
    'LSJvV1sALnR4dACwdnpoa2FuammULHTgklMAAAAAAAAAAAACAAAAACJp4T4UMC4AEAAAAJVcgr6C5lyQVoK1gqKDdINIg4uDXwCI'
    'aGhgMIgwXKqwZVcwRDDVMKipMOswwDAA8CY5hG14dOCSMwAAAAAAAAAAAAIAAAAAD2nhPhQwDgAQAAAAlVyCvoLmAIhoaGAwiDAA'
    '8OoJflkOdCCCSAA2AAAANgAAAAMlgvtdWFQLPxQwKADtoQAA6KGo44Gg44KIXOODleOCoeOCpOODqwCIaGhgMIgwXKrVMKEwpDDr'
    'MOa8ouWtl+mVt+OBhOODleOCoeOCpOODq+WQjWxvbmctZmlsZW5hbWUtaW4t5ryi5a2XLnR4dJtqdCCAQAAPAAAAEAAAAAMF0LYV'
    '3YRnQB0zIAC0gQAAYWJjZGVmZ2hpamtsbW5vcHFyc+ODhuOCueODiC50eHQAkP8Qf+S5/CeDMD0uHNLEPXsAQAcA')


def check(cond, what, problems):
    if not cond:
        problems.append(what)


def tree(root):
    out = {}
    for d, dirs, files in os.walk(root):
        for n in dirs + files:
            p = os.path.join(d, n)
            rel = os.path.relpath(p, root)
            out[rel] = 'link' if os.path.islink(p) else 'dir' if os.path.isdir(p) else open(p, 'rb').read()
    return out


def main():
    args = sys.argv[1:]
    wine_path = ''
    if len(args) == 3 and args[1] == '--wine':
        wine_path = args[2]
        args = args[:1]
    if len(args) != 1:
        print(__doc__.strip().split('\n')[3].strip(), file=sys.stderr)
        return 64
    tool = args[0]
    prefix = None
    if tool.lower().endswith('.exe'):
        found = wine.find_wine(wine_path)
        if not found:
            print('mod_import: skipped: no Wine for the Windows build\'s %s' % os.path.basename(tool))
            return wine.SKIP
        prefix = wine.Prefix(found, os.path.join(os.path.dirname(os.path.abspath(tool)), 'mod-import-wine'))

    def checker(mods):
        if prefix is None:
            return subprocess.run([tool, mods], capture_output=True, text=True)
        return subprocess.run(prefix.command([tool, mods]), env=prefix.env(), capture_output=True, text=True,
                              encoding='utf-8', errors='replace')
    problems = []
    try:
        return run_checks(checker, problems)
    finally:
        if prefix is not None:
            prefix.close()


def run_checks(checker, problems):
    with tempfile.TemporaryDirectory(prefix='mod-import-') as scratch:
        mods = os.path.join(scratch, 'Mods')
        os.mkdir(mods)
        with zipfile.ZipFile(os.path.join(mods, 'ZipMod.zip'), 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr('ZipMod/mod.ini', '[Mod]\nName=Zip Mod\n')
            z.writestr('ZipMod/rules.ini', '[General]\n' * 64)
            z.writestr('ZipMod/Sub/', '')
            z.writestr('ZipMod/Sub/a.txt', 'a')
            z.writestr('__MACOSX/ZipMod/._rules.ini', 'fork')
            link = zipfile.ZipInfo('ZipMod/passwd')
            link.create_system = 3
            link.external_attr = 0o120777 << 16
            z.writestr(link, '/etc/passwd')
        with zipfile.ZipFile(os.path.join(mods, 'Climb.zip'), 'w') as z:
            z.writestr('ok.txt', 'ok')
            z.writestr('../escaped.txt', 'out')
        for name, data in (('Links.rar', RAR5_LINKS), ('Hardlink.rar', RAR5_HARDLINK), ('OneTop.rar', RAR5_ONE_TOP),
                           ('Rar4.RAR', RAR4), ('Unicode.rar', RAR4_UNICODE)):
            with open(os.path.join(mods, name), 'wb') as f:
                f.write(data)
        run = checker(mods)
        sys.stderr.write(run.stderr)
        check(run.returncode == 0 and run.stdout.strip() == '6', 'unpacked %r archives, not 6' % run.stdout.strip(),
              problems)
        want = {
            'ZipMod': {'mod.ini': b'[Mod]\nName=Zip Mod\n', 'rules.ini': b'[General]\n' * 64, 'Sub': 'dir',
                       'Sub/a.txt': b'a'},
            'Links': {'file.txt': b'1234\n', 'dir': 'dir'},
            'Hardlink': {'file.txt': b'1234\n'},
            'OneTop': {'inner.zip': lambda b: b[:2] == b'PK', 'real_after.txt': b'i am a real rar entry'},
            'Rar4': {'test.txt': b'test text document\r\n', 'testdir': 'dir', 'testdir/test.txt': b'test text document\r\n',
                     'testemptydir': 'dir'},
            'Unicode': {'表だよ': 'dir', '表だよ/新しいフォルダ': 'dir', '表だよ/新しいフォルダ/新規テキスト ドキュメント.txt': b'',
                        '表だよ/漢字長いファイル名long-filename-in-漢字.txt': b'kanji',
                        'abcdefghijklmnopqrsテスト.txt': b'aaaaaaaaaaaaaaa\n'},
        }
        for mod, files in want.items():
            got = {unicodedata.normalize('NFC', k): v for k, v in tree(os.path.join(mods, mod)).items()}
            want_nfc = {unicodedata.normalize('NFC', k): v for k, v in files.items()}
            for name in sorted(set(want_nfc) | set(got)):
                if name not in got:
                    problems.append('Mods/%s/%s is missing' % (mod, name))
                elif name not in want_nfc:
                    problems.append('Mods/%s/%s should not be there (%s)' % (mod, name, 'a link' if got[name] == 'link' else 'extra'))
                elif got[name] != want_nfc[name] and not (callable(want_nfc[name]) and want_nfc[name](got[name])):
                    problems.append('Mods/%s/%s differs: %r' % (mod, name, got[name][:40]))
        left = sorted(n for n in os.listdir(mods) if not n.endswith(('.zip', '.rar', '.RAR')) and n not in want)
        check(not left, 'unexpected in Mods: %s (Climb.zip must not be unpacked)' % left, problems)
        check(not os.path.exists(os.path.join(scratch, 'escaped.txt')), 'Climb.zip wrote outside the Mods folder', problems)
        again = checker(mods)
        check(again.stdout.strip() == '0', 'a second run unpacked %r' % again.stdout.strip(), problems)
    for p in problems:
        print('mod_import: ' + p)
    print('mod_import: %s' % ('ok: a .zip and RAR4/RAR5 .rar files unpacked, links skipped, ../ refused'
                              if not problems else '%d problem(s)' % len(problems)))
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
