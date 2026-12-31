#!/usr/bin/env python3
"""apply_patches.py - leaves psxrecomp/ at its pinned commit + patches/.

Usage:  python tools/apply_patches.py [--update-submodules]

build.sh calls it with --update-submodules (instead of "git submodule update")
and CMake when configuring, without the option. For each submodule:

  1. The stamp (<git-dir of the submodule>/sfex-patches.stamp) keeps the pinned
     commit and a hash of the series patches/<submodule>/*.patch it was left
     with. If they match it does nothing: neither whether the last patch reverts
     cleanly nor whether there are local changes on top (a patch is being edited).
  2. If not (new series, changed patch, the repo moved the submodule or the
     tree is half done): it returns the submodule's versioned files to
     its commit and deletes only the files the patches create (nothing else: the
     BIOS in psxrecomp/bios and other own files are not touched), moves the
     submodule to the pinned commit if needed and applies the whole series.
  3. If a patch does not fit, it leaves the submodule clean and ends with an error: a
     half-patched tree compiles with misleading errors.

That is why a patch already uploaded can be changed or replaced: the next build
detects it by the hash and applies the series again.
"""
import argparse
import hashlib
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SUBMODULES = ('psxrecomp',)
STAMP_NAME = 'sfex-patches.stamp'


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
    """Paths the patch creates (--- /dev/null)."""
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
        # Without line endings: the same patch with CRLF (Windows checkout) counts the same.
        h.update(p.read_bytes().replace(b'\r\n', b'\n'))
    return h.hexdigest()


def initialized(sub):
    return (ROOT / sub / '.git').exists()


def host_path(text):
    """A path given by git, as this Python understands it.

    On Windows MSYS2's git writes /c/Users/... (or /cygdrive/c/...); MinGW's
    Python would read it as C:/c/Users/... It is turned into C:/Users/..."""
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
    """Versioned files back to their commit; deletes only those created by patches."""
    d = ROOT / sub
    git('checkout', '-q', '--', '.', cwd=d)
    untracked = set(git('ls-files', '--others', '--exclude-standard', cwd=d).stdout.splitlines())
    for rel in sorted(set(remove)):
        if rel in untracked:
            try:
                os.remove(d / rel)
                say('   %s: removed %s' % (sub, rel))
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
                say('   %s: %d patches already applied' % (sub, len(patches)))
                return
            if git('status', '--porcelain', cwd=ROOT / sub).stdout.strip():
                # Same series and the tree has changes: someone is editing
                # a patch. Nothing is deleted; tools/rebase_patches.sh exports it.
                say('   %s: %d patches applied and local changes not exported (not touched)'
                    % (sub, len(patches)))
                return
        if have or git('status', '--porcelain', '--untracked-files=no',
                       cwd=ROOT / sub).stdout.strip():
            say('   %s: the series changed; taking the submodule back to its commit' % sub)
        reset(sub, old_added + new_added)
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
            raise SystemExit('error: the patch %s/%s does not fit %s %s; the submodule was left '
                             'clean, without patches' % (sub, p.name, sub, pin[:8]))
        say('   applied: %s/%s' % (sub, p.name))
    write_stamp(sub, want, new_added)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--update-submodules', action='store_true',
                    help='also "git submodule update --init --recursive" (GekkoNet and the rest)')
    args = ap.parse_args()
    for sub in SUBMODULES:
        sync(sub, args.update_submodules)
    if args.update_submodules:
        # The other submodules (third_party/GekkoNet); the patched ones are already at their commit.
        git('submodule', 'update', '--init', '--recursive')
    return 0


if __name__ == '__main__':
    sys.exit(main())
