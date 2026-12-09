#!/usr/bin/env python3
"""apply_patches.py - deja psxrecomp/ y recomp-ui/ en su commit fijado + patches/.

Uso:  python tools/apply_patches.py [--update-submodules]

build.sh lo llama con --update-submodules (en vez de "git submodule update")
y CMake al configurar, sin la opcion. Para cada submodulo:

  1. El sello (<git-dir del submodulo>/sfex-patches.stamp) guarda el commit
     fijado y un hash de la serie patches/<submodulo>/*.patch con que quedo
     aplicado. Si coincide no hace nada: ni si el ultimo parche se revierte
     limpio ni si hay cambios locales encima (se esta editando un parche).
  2. Si no (serie nueva, parche cambiado, el repo movio el submodulo o el
     arbol esta a medias): devuelve los archivos versionados del submodulo a
     su commit y borra solo los archivos que crean los parches (nada mas: la
     BIOS de psxrecomp/bios y otros archivos propios no se tocan), mueve el
     submodulo al commit fijado si hace falta y aplica la serie entera.
  3. Si un parche no calza, deja el submodulo limpio y termina con error: un
     arbol a medio parchar compila con errores que despistan.

Por eso un parche ya subido se puede cambiar o reemplazar: el siguiente build
lo detecta por el hash y vuelve a aplicar la serie.
"""
import argparse
import hashlib
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SUBMODULES = ('psxrecomp', 'recomp-ui')
STAMP_NAME = 'sfex-patches.stamp'
# Archivos que creaba la serie anterior a la consolidacion (dic 2026). Si un
# arbol viejo los tiene y la serie nueva ya no los crea, igual se borran.
LEGACY_ADDED = {
    'recomp-ui': ['src/common/backends/imgui/runtime_ui_side_fonts.h',
                  'src/consoles/psx/psx_menu_controls.cpp'],
}


def git(*args, cwd=ROOT, check=True):
    r = subprocess.run(['git'] + list(args), cwd=str(cwd), capture_output=True, text=True)
    if check and r.returncode != 0:
        raise SystemExit('error: git %s (%s): %s' % (' '.join(args), cwd, r.stderr.strip()))
    return r


def say(msg):
    print(msg, flush=True)


def pinned_commit(sub):
    out = git('ls-files', '-s', '--', sub).stdout.split()
    return out[1] if len(out) >= 2 else ''


def added_files(patch):
    """Rutas que el parche crea (--- /dev/null)."""
    files, prev = [], ''
    for line in patch.read_text(encoding='utf-8', errors='replace').splitlines():
        if line.startswith('+++ b/') and prev.startswith('--- /dev/null'):
            files.append(line[6:].split('\t')[0].strip())
        prev = line
    return files


def series_hash(pin, patches):
    h = hashlib.sha256(pin.encode())
    for p in patches:
        h.update(b'\0' + p.name.encode() + b'\0')
        # Sin finales de linea: el mismo parche con CRLF (checkout de Windows) vale igual.
        h.update(p.read_bytes().replace(b'\r\n', b'\n'))
    return h.hexdigest()


def initialized(sub):
    return (ROOT / sub / '.git').exists()


def host_path(text):
    """Una ruta que entrega git, como la entiende este Python.

    En Windows el git de MSYS2 escribe /c/Users/... (o /cygdrive/c/...); el
    Python de MinGW la leeria como C:/c/Users/... Se pasa a C:/Users/..."""
    if os.name == 'nt':
        m = re.match(r'^/(?:cygdrive/)?([A-Za-z])(/.*)?$', text)
        if m:
            return m.group(1).upper() + ':' + (m.group(2) or '/')
    return text


def stamp_path(sub):
    rel = Path(host_path(git('rev-parse', '--git-path', STAMP_NAME, cwd=ROOT / sub).stdout.strip()))
    return (rel if rel.is_absolute() else ROOT / sub / rel).resolve()


def read_stamp(sub):
    try:
        lines = stamp_path(sub).read_text(encoding='utf-8').splitlines()
    except OSError:
        return '', []
    return (lines[0].strip() if lines else ''), [l.strip() for l in lines[1:] if l.strip()]


def write_stamp(sub, want, added):
    stamp_path(sub).write_text('\n'.join([want] + sorted(set(added))) + '\n', encoding='utf-8')


def reset(sub, remove):
    """Archivos versionados a su commit; borra solo los creados por parches."""
    d = ROOT / sub
    git('checkout', '-q', '--', '.', cwd=d)
    untracked = set(git('ls-files', '--others', '--exclude-standard', cwd=d).stdout.splitlines())
    for rel in sorted(set(remove)):
        if rel in untracked:
            try:
                os.remove(d / rel)
                say('   %s: quitado %s' % (sub, rel))
            except OSError:
                pass
    try:
        stamp_path(sub).unlink()
    except OSError:
        pass


def applies_reversed(sub, patch):
    return git('apply', '--reverse', '--check', '--ignore-whitespace', str(patch),
               cwd=ROOT / sub, check=False).returncode == 0


def sync(sub, update):
    patches = sorted((ROOT / 'patches' / sub).glob('*.patch'))
    pin = pinned_commit(sub)
    want = series_hash(pin, patches)
    new_added = [f for p in patches for f in added_files(p)]

    if initialized(sub):
        have, old_added = read_stamp(sub)
        head = git('rev-parse', 'HEAD', cwd=ROOT / sub).stdout.strip()
        if have == want and head == pin:
            if not patches or applies_reversed(sub, patches[-1]):
                say('   %s: %d parches ya aplicados' % (sub, len(patches)))
                return
            if git('status', '--porcelain', cwd=ROOT / sub).stdout.strip():
                # Misma serie y el arbol tiene cambios: alguien esta editando
                # un parche. No se borra nada; tools/rebase_patches.sh lo exporta.
                say('   %s: %d parches aplicados y cambios locales sin exportar (no se tocan)'
                    % (sub, len(patches)))
                return
        if have or git('status', '--porcelain', '--untracked-files=no',
                       cwd=ROOT / sub).stdout.strip():
            say('   %s: la serie cambio; vuelvo el submodulo a su commit' % sub)
        reset(sub, old_added + new_added + LEGACY_ADDED.get(sub, []))
        moved = head != pin
    else:
        moved = True
    if moved or update:
        git('submodule', 'update', '--init', '--recursive', '--', sub)

    for p in patches:
        r = git('apply', '--ignore-whitespace', str(p), cwd=ROOT / sub, check=False)
        if r.returncode != 0:
            say(r.stderr.strip())
            reset(sub, new_added)
            raise SystemExit('error: el parche %s/%s no calza con %s %s; el submodulo quedo '
                             'limpio, sin parches' % (sub, p.name, sub, pin[:8]))
        say('   aplicado: %s/%s' % (sub, p.name))
    write_stamp(sub, want, new_added)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--update-submodules', action='store_true',
                    help='tambien "git submodule update --init --recursive" (GekkoNet y el resto)')
    args = ap.parse_args()
    for sub in SUBMODULES:
        sync(sub, args.update_submodules)
    if args.update_submodules:
        # Los demas submodulos (third_party/GekkoNet); los parchados ya estan en su commit.
        git('submodule', 'update', '--init', '--recursive')
    return 0


if __name__ == '__main__':
    sys.exit(main())
