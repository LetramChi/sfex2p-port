#!/usr/bin/env python3
"""make_portable.py - arma la carpeta portable para testers desde build-release.

Uso:  python tools/make_portable.py [build-release] [--out-dir dist]

Copia junto al .exe solo lo que el juego necesita para correr y lo empaqueta en
dist/SFEX2Plus-v<version>-<commit>-windows-x64.zip (una carpeta SFEX2Plus/
adentro) con su .sha256 al lado. Nunca incluye el disco, la BIOS retail, saves,
ajustes personales ni logs: cada tester pone su propio disco. La BIOS es OpenBIOS.

Por que los saves quedan junto al .exe: el runtime toma como raiz del juego la
carpeta del game.toml, salvo que suba hasta encontrar .git / .gitignore /
CMakeLists.txt (eso pasa en build-release dentro del repo, y por eso los saves
caian en la raiz del repo). Una carpeta con licenses/psxrecomp-LICENSE es su
propia raiz (psxrecomp/recompiler/src/config_loader.cpp, find_project_root), y
este paquete la trae.

Sigue la lista de psxrecomp/tools/package_title_release.py (stage_payload) en
lo que aplica a un build de desarrollo; el empaquetado oficial (PGO, OpenBIOS
solamente, canal public/playtest) queda para una version publica.
"""
import argparse
import hashlib
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FRAMEWORK = ROOT / 'psxrecomp'
UI = ROOT / 'recomp-ui'
sys.path.insert(0, str(FRAMEWORK / 'tools'))
import release_stage  # noqa: E402  (stage_mods, stage_execution)

PRODUCT = 'SFEX2Plus'
TARGET = 'psx-runtime'

# Lo mismo que rechaza el empaquetador oficial, mas lo propio del port.
DISC_SUFFIXES = {'.cue', '.iso', '.img', '.chd', '.ccd', '.sub', '.mds', '.mdf',
                 '.pbp', '.ecm', '.mcd', '.mcr', '.mcs', '.pst', '.pack', '.srm', '.gme'}
PERSONAL_NAMES = {'settings.toml', 'disc.cfg', 'bios.cfg', 'rom.cfg', 'state.toml',
                  'state.toml.tmp', 'keybinds.ini', 'input.ini', 'config.ini',
                  'overlay_captures.json', 'diagnostics-location.txt',
                  'psx_last_run_report.json', 'psx_crash.txt',
                  'psx_freeze_heartbeat.json', 'sfex_profile.txt'}
PERSONAL_DIRS = {'saves', 'installed', 'disc', 'iso', 'generated', 'texture-packs'}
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
    name_file = build / ('psxrecomp_exe_name-%s.txt' % TARGET)
    stem = name_file.read_text().strip() if name_file.is_file() else 'Street_Fighter_EX2_Plus'
    for cand in (build / (stem + '.exe'), build / stem):
        if cand.is_file():
            return cand
    die('no encuentro el ejecutable %s en %s (compila primero)' % (stem, build))


def stage_payload(build, stage, version, commit):
    exe = find_exe(build)
    windows = exe.suffix.lower() == '.exe'
    copy(exe, stage / exe.name)
    if windows:
        dlls = sorted(build.glob('*.dll'))
        if not dlls:
            die('no hay DLL junto al .exe: corre tools/copy_dlls.sh antes')
        for dll in dlls:
            copy(dll, stage / dll.name)
    # El contrato de ejecucion se vuelve a atar al .exe copiado.
    sidecar = exe.with_name(exe.stem + '.execution.json')
    if sidecar.is_file():
        release_stage.stage_execution(str(stage / exe.name), str(sidecar),
                                      str(stage / sidecar.name))
    for name in ('psx_game_version.txt', 'game.toml', 'game_options.toml'):
        if not (build / name).is_file():
            die('falta %s junto al ejecutable' % name)
        copy(build / name, stage / name)

    for tree in ('assets/fonts', 'assets/img'):
        if not (build / tree).is_dir():
            die('falta %s junto al ejecutable (el build no lo dejo)' % tree)
    shutil.copytree(build / 'assets', stage / 'assets')
    if (build / 'overlay_toolchain').is_dir():
        shutil.copytree(build / 'overlay_toolchain', stage / 'overlay_toolchain')

    # OpenBIOS es la BIOS por defecto ([runtime] openbios = true); la retail es
    # opcional y la pone cada tester.
    for name in ('openbios.bin', 'OpenBIOS.LICENSE'):
        if not (build / 'bios' / name).is_file():
            die('falta bios/%s junto al ejecutable' % name)
        copy(build / 'bios' / name, stage / 'bios' / name)

    # Catalogo de mods tal como lo declaro el build, sin installed/ ni state.toml.
    release_stage.stage_mods(str(build), str(stage), runtime_target=TARGET)
    # El runtime lee el valor por defecto de una opcion booleana como texto:
    # sin comillas no lo ve y la opcion sale apagada.
    for toml in sorted((stage / 'mods').rglob('manifest.toml')):
        for block in toml.read_text(encoding='utf-8').split('[[')[1:]:
            if block.startswith('option]]') and 'type = "boolean"' in block and \
                    ('default = true' in block or 'default = false' in block):
                die('%s: una opcion booleana necesita default entre comillas' % toml)
    # Volcados y reemplazos de texturas son de cada maquina (salen del disco).
    shutil.rmtree(stage / 'mods/texture-packs', ignore_errors=True)

    lic = stage / 'licenses'
    for f in sorted((FRAMEWORK / 'runtime/licenses').iterdir()):
        if f.is_file():
            copy(f, lic / f.name)
    copy(FRAMEWORK / 'LICENSE', lic / 'psxrecomp-LICENSE')   # marca de raiz propia
    copy(FRAMEWORK / 'PERMISSIONS.md', lic / 'psxrecomp-PERMISSIONS.md')
    if (FRAMEWORK / 'THIRD_PARTY_ATTRIBUTION.md').is_file():
        copy(FRAMEWORK / 'THIRD_PARTY_ATTRIBUTION.md', lic / 'psxrecomp-THIRD_PARTY_ATTRIBUTION.md')
    copy(UI / 'LICENSE', lic / 'recomp-ui-LICENSE')
    for sub in ('fonts', 'img'):
        notice = UI / 'assets/common' / sub / 'NOTICE.md'
        if notice.is_file():
            copy(notice, stage / 'assets' / sub / 'NOTICE.md')

    for doc in ('LEEME.txt', 'README.txt'):          # espanol e ingles
        text = (ROOT / 'packaging' / doc).read_text(encoding='utf-8')
        if '@VERSION@' not in text:
            die('packaging/%s debe tener @VERSION@' % doc)
        text = text.replace('@VERSION@', version).replace('@COMMIT@', commit)
        text = text.replace('@EXE@', exe.name)
        (stage / doc).write_text(text.replace('\n', '\r\n') if windows else text,
                                 encoding='utf-8', newline='')
    return exe, windows


def gate(stage):
    """Nada personal ni del disco puede quedar en el paquete."""
    bad = []
    for p in stage.rglob('*'):
        rel = p.relative_to(stage).as_posix()
        low = p.name.lower()
        if p.is_dir():
            if low in PERSONAL_DIRS or rel == 'data':      # data/: el juego, sacado del disco
                bad.append(rel + '/')
            continue
        suffix = p.suffix.lower()
        if low in PERSONAL_NAMES or suffix in DISC_SUFFIXES or suffix in NEVER_SUFFIXES:
            bad.append(rel)
        elif suffix in ('.bin', '.rom') and rel.lower() != 'bios/openbios.bin':
            bad.append(rel)
        elif low.startswith('scph'):
            bad.append(rel)
    if bad:
        die('el paquete tendria archivos personales o del disco: ' + ', '.join(sorted(bad)))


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
    ap.add_argument('--no-zip', action='store_true', help='solo la carpeta, sin .zip')
    args = ap.parse_args()

    build = (ROOT / args.build).resolve()
    out = (ROOT / args.out_dir).resolve()
    version = (ROOT / 'VERSION').read_text().strip()
    commit = git('rev-parse', '--short=8', 'HEAD') or 'local'
    # Solo cambios reales de contenido. El build corre bajo MSYS2, cuyo git no
    # comparte la configuracion de Git for Windows (core.autocrlf, filemode):
    # con 'git status' veia como modificados los archivos con saltos de linea
    # CRLF del checkout de Windows y el zip salia '-cambios' con el arbol limpio.
    if git('-c', 'core.filemode=false', 'diff', 'HEAD', '--ignore-cr-at-eol',
           '--ignore-submodules=all', '--numstat'):
        commit += '-cambios'

    stage = out / PRODUCT
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    exe, windows = stage_payload(build, stage, version, commit)
    gate(stage)

    files = [p for p in stage.rglob('*') if p.is_file()]
    size = sum(p.stat().st_size for p in files)
    print('   carpeta portable: %s (%d archivos, %.1f MB)' % (stage, len(files), size / 1e6))
    if args.no_zip:
        return 0
    plat = 'windows-x64' if windows else 'linux-x86_64'
    zip_path = out / ('%s-v%s-%s-%s.zip' % (PRODUCT, version, commit, plat))
    digest = write_zip(stage, zip_path, PRODUCT)
    print('   zip para testers: %s (%.1f MB)' % (zip_path, zip_path.stat().st_size / 1e6))
    print('   sha256: %s' % digest)
    return 0


if __name__ == '__main__':
    sys.exit(main())
