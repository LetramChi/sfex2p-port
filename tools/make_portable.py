#!/usr/bin/env python3
"""make_portable.py - builds the portable folder for testers from build-release.

Usage:  python tools/make_portable.py [build-release] [--out-dir dist]

Copies next to the .exe only what the game needs to run and packs it in
dist/SFEX2Plus-v<version>-<commit>-windows-x64.zip (an SFEX2Plus/ folder
inside) with its .sha256 next to it. It never includes the disc, the retail BIOS, saves,
personal settings or logs: each tester uses their own disc.

Saves go next to the .exe because the folder has licenses/psxrecomp-LICENSE:
that is how game_root (src/port/sfex_host.cpp) knows it is the package and not a copy of
the repository, where the .exe is in build-release/ and the saves in the root.

It follows the list of psxrecomp/tools/package_title_release.py (stage_payload) in
what applies to a development build; the official packaging (PGO, OpenBIOS
only, public/playtest channel) is left for a public version.
"""
import argparse
import hashlib
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FRAMEWORK = ROOT / 'psxrecomp'

PRODUCT = 'SFEX2Plus'

# The same the official packager rejects, plus what belongs to the port.
DISC_SUFFIXES = {'.cue', '.iso', '.img', '.chd', '.ccd', '.sub', '.mds', '.mdf',
                 '.pbp', '.ecm', '.mcd', '.mcr', '.mcs', '.pst', '.pack', '.srm', '.gme'}
PERSONAL_NAMES = {'settings.toml', 'disc.cfg', 'bios.cfg', 'rom.cfg', 'state.toml',
                  'state.toml.tmp', 'keybinds.ini', 'input.ini', 'config.ini',
                  'overlay_captures.json', 'diagnostics-location.txt',
                  'psx_last_run_report.json', 'psx_crash.txt',
                  'psx_freeze_heartbeat.json', 'sfex_profile.txt',
                  'sfex_crash.txt', 'sfex_freeze.txt'}
PERSONAL_DIRS = {'saves', 'installed', 'disc', 'iso', 'generated', 'texture-packs'}
# psxrecomp libraries this executable does not have (checked with nm).
NOT_LINKED = ('OpenXR', 'TinyCC', 'json11', 'libjuice', 'libwebp', 'toml11')
NEVER_SUFFIXES = {'.log', '.map', '.c', '.o', '.obj', '.a', '.gcda', '.gcno'}


def die(msg):
    print('error: ' + msg, file=sys.stderr)
    sys.exit(1)


def copy(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def git(*args):
    try:
        return subprocess.run(['git', '-C', str(ROOT)] + list(args), check=True,
                              capture_output=True, text=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ''


def find_exe(build):
    stem = 'Street_Fighter_EX2_Plus'
    for cand in (build / (stem + '.exe'), build / stem):
        if cand.is_file():
            return cand
    die('cannot find the executable %s in %s (build first)' % (stem, build))


def stage_payload(build, stage, version, commit):
    exe = find_exe(build)
    windows = exe.suffix.lower() == '.exe'
    copy(exe, stage / exe.name)
    if windows:
        # Only those the .exe asks for: one from an earlier build may be left in the folder.
        wanted = exe.read_bytes().lower()
        for dll in sorted(build.glob('*.dll')):
            if dll.name.lower().encode('ascii') + b'\0' in wanted:
                copy(dll, stage / dll.name)
        for bat in ('netplay-host.bat', 'netplay-join.bat'):
            copy(ROOT / 'tools' / bat, stage / bat)
    # The identity of states and replays is the port's fixed one, not the one psxrecomp
    # computes in its .execution.json: that file does not go in the package.
    header = (ROOT / 'src/port/sfex_execution.h').read_text(encoding='utf-8')
    identity = re.search(r'PSX_EXECUTION_ID "([0-9a-f]{64})"', header).group(1)
    if identity.encode('ascii') not in exe.read_bytes():
        die('the executable does not have the identity of src/port/sfex_execution.h (build again)')

    # The rooms compare this in both PCs (CMakeLists.txt): one from another place could not play with anybody.
    code = git('ls-tree', 'HEAD', 'CMakeLists.txt', 'psxrecomp', 'src', 'third_party')
    rev = hashlib.sha256(code.encode('utf-8')).hexdigest()[:10] if code else ''
    if rev and rev.encode('ascii') not in exe.read_bytes():
        die('the executable is not of this code, %s (build again)' % rev)

    lic = stage / 'licenses'
    for f in sorted((FRAMEWORK / 'runtime/licenses').iterdir()):
        if f.is_file() and not f.name.startswith(NOT_LINKED):
            copy(f, lic / f.name)
    copy(FRAMEWORK / 'LICENSE', lic / 'psxrecomp-LICENSE')   # mark of its own root
    copy(FRAMEWORK / 'PERMISSIONS.md', lic / 'psxrecomp-PERMISSIONS.md')
    if (FRAMEWORK / 'THIRD_PARTY_ATTRIBUTION.md').is_file():
        copy(FRAMEWORK / 'THIRD_PARTY_ATTRIBUTION.md', lic / 'psxrecomp-THIRD_PARTY_ATTRIBUTION.md')
    copy(ROOT / 'src/menu/LICENSE', lic / 'recomp-ui-LICENSE')
    copy(ROOT / 'src/third_party/imgui/LICENSE.txt', lic / 'imgui-LICENSE')
    copy(ROOT / 'third_party/GekkoNet/LICENSE', lic / 'GekkoNet-LICENSE')
    copy(ROOT / 'src/net/monocypher/LICENCE.md', lic / 'Monocypher-LICENCE.md')
    copy(ROOT / 'src/net/room/LICENSE', lic / 'rooms-AGPL-3.0-LICENSE')
    copy(ROOT / 'src/net/room/NOTICE.md', lic / 'rooms-NOTICE.md')
    # Our own core (src/port/sfex_kernel.c) was made by looking at OpenBIOS (MIT).
    copy(FRAMEWORK / 'bios/OpenBIOS.LICENSE', lic / 'OpenBIOS-LICENSE')

    for doc in ('LEEME.txt', 'README.txt'):          # Spanish and English
        text = (ROOT / 'packaging' / doc).read_text(encoding='utf-8')
        if '@VERSION@' not in text:
            die('packaging/%s must have @VERSION@' % doc)
        text = text.replace('@VERSION@', version).replace('@COMMIT@', commit)
        text = text.replace('@EXE@', exe.name)
        (stage / doc).write_text(text.replace('\n', '\r\n') if windows else text,
                                 encoding='utf-8', newline='')
    return exe, windows


def gate(stage):
    """Nothing personal or from the disc can be in the package."""
    bad = []
    for p in stage.rglob('*'):
        rel = p.relative_to(stage).as_posix()
        low = p.name.lower()
        if p.is_dir():
            if low in PERSONAL_DIRS or rel == 'data':      # data/: the game, taken from the disc
                bad.append(rel + '/')
            continue
        suffix = p.suffix.lower()
        if low in PERSONAL_NAMES or suffix in DISC_SUFFIXES or suffix in NEVER_SUFFIXES:
            bad.append(rel)
        elif suffix in ('.bin', '.rom'):
            bad.append(rel)
        elif low.startswith('scph'):
            bad.append(rel)
        if suffix in ('.exe', '.dll', '') and p.is_file():
            body = p.read_bytes().replace(b'\\', b'/').lower()
            for folder in {ROOT.as_posix(), Path.home().as_posix()}:
                # Without the drive: MSYS2 writes C:/Users as /c/Users.
                folder = re.sub(r'^([A-Za-z]:|/[A-Za-z](?=/))', '', folder).lower()
                if len(folder) > 1 and folder.encode('utf-8') in body:
                    bad.append('%s (it has the path %s: delete the build folder and build again)' % (rel, folder))
    if bad:
        die('the package would have personal files or files from the disc: ' + ', '.join(sorted(bad)))


def write_zip(stage, zip_path, top):
    if zip_path.exists():
        zip_path.unlink()
    with zipfile.ZipFile(zip_path, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in sorted(stage.rglob('*')):
            if p.is_file():
                z.write(p, top + '/' + p.relative_to(stage).as_posix())
    digest = sha256(zip_path)
    zip_path.with_name(zip_path.name + '.sha256').write_text(
        '%s  %s\n' % (digest, zip_path.name), encoding='ascii', newline='\n')
    return digest


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('build', nargs='?', default='build-release')
    ap.add_argument('--out-dir', default='dist')
    ap.add_argument('--no-zip', action='store_true', help='only the folder, no .zip')
    args = ap.parse_args()

    build = (ROOT / args.build).resolve()
    out = (ROOT / args.out_dir).resolve()
    version = (ROOT / 'VERSION').read_text().strip()
    commit = git('rev-parse', '--short=8', 'HEAD') or 'local'
    # Only real changes in content. The build runs under MSYS2, whose git does not
    # share the configuration of Git for Windows (core.autocrlf, filemode):
    # with 'git status' it saw as modified the files with the CRLF line
    # endings of the Windows checkout, and the zip came out '-modified' with a clean tree.
    if git('-c', 'core.filemode=false', 'diff', 'HEAD', '--ignore-cr-at-eol',
           '--ignore-submodules=all', '--numstat'):
        commit += '-modified'

    stage = out / PRODUCT
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    exe, windows = stage_payload(build, stage, version, commit)
    gate(stage)

    files = [p for p in stage.rglob('*') if p.is_file()]
    size = sum(p.stat().st_size for p in files)
    print('   portable folder: %s (%d files, %.1f MB)' % (stage, len(files), size / 1e6))
    if args.no_zip:
        return 0
    plat = 'windows-x64' if windows else 'linux-x86_64'
    zip_path = out / ('%s-v%s-%s-%s.zip' % (PRODUCT, version, commit, plat))
    digest = write_zip(stage, zip_path, PRODUCT)
    print('   zip for testers: %s (%.1f MB)' % (zip_path, zip_path.stat().st_size / 1e6))
    print('   sha256: %s' % digest)
    return 0


if __name__ == '__main__':
    sys.exit(main())
