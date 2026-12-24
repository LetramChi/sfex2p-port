#!/usr/bin/env python3
"""Desde Linux: que algo SOLO de Windows no use un archivo quitado del build.

  win_simbolos.py <build Linux ya compilado> <carpeta para los .o>

Compila los fuentes de psx-runtime con MinGW y lista los simbolos sin definir
que estaban en un archivo de SFEX_SLIM_OUT. Sin salida = bien. Necesita
x86_64-w64-mingw32-gcc y ninja."""
import json, os, re, shlex, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
build, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
out.mkdir(parents=True, exist_ok=True)
rules = [f"{l}_COMPILER__psx-runtime_unscanned_Release" for l in ("C", "CXX")]
db = json.loads(subprocess.run(["ninja", "-t", "compdb", *rules], cwd=build,
                               capture_output=True, text=True).stdout)
skip = ("/generated/", "imgui", "psx_execution", "OpenBIOS", "recomp-net", "juice")
jobs = []
for e in db:
    f = e["file"]
    if any(s in f for s in skip):
        continue
    a = shlex.split(e["command"])
    args, i = ["x86_64-w64-mingw32-" + ("g++" if "++" in a[0] else "gcc")], 1
    while i < len(a):
        if a[i] in ("-MT", "-MF", "-o", "-isystem"):
            i += 2
            continue
        if a[i] != "-MD":
            args.append("-O0" if re.fullmatch(r"-O\w", a[i]) else a[i])
        i += 1
    jobs.append((f, out / (re.sub(r"\W", "_", f) + ".o"), args))

def run(job):
    job[1].unlink(missing_ok=True)
    return job[0], subprocess.run(job[2] + ["-o", str(job[1])], cwd=build,
                                  capture_output=True, text=True)

with ThreadPoolExecutor(os.cpu_count()) as pool:
    for f, r in pool.map(run, jobs):
        if r.returncode:
            err = re.findall(r"error: .*", r.stderr)
            print("no compila aqui:", f, (err or ["?"])[0][:100])

def nm(flag):
    return subprocess.run(["x86_64-w64-mingw32-nm", flag, *[str(j[1]) for j in jobs if j[1].exists()]],
                       capture_output=True, text=True).stdout.split("\n")
defined = {l.split()[-1] for l in nm("--defined-only") if len(l.split()) == 3}
wanted = {l.split()[1] for l in nm("-u") if len(l.split()) == 2} - defined
for e in db:                     # lo que define el codigo generado del ejecutable
    if e["file"].endswith("_dispatch.c") and "/generated/" in e["file"]:
        wanted -= set(re.findall(r"^\w[\w \*]*?\b(\w+)\([^;{]*\) *\{", Path(e["directory"], e["file"]).read_text(), re.M))
cm = (ROOT / "CMakeLists.txt").read_text()
block = cm[cm.index("set(SFEX_SLIM_OUT"):]
for src in re.findall(r"runtime/src/\S+?\.c(?:pp)?", block[:block.index(")")]):
    path = ROOT / "psxrecomp" / src
    text = path.read_text(errors="replace")
    for inner in re.findall(r'^\s*#include "([^"]+\.(?:c|inc))"', text, re.M):   # *_jobs.c, *_block_audio.c
        if (path.parent / inner).exists():
            text += "\n" + (path.parent / inner).read_text(errors="replace")
    own = set(re.findall(r"^(?!static|extern|#)[A-Za-z_][\w \*]*?\b(\w+)\s*(?:\([^;{]*\)\s*\{|=|;|\[)", text, re.M))
    for s in sorted(own & wanted):
        print("FALTA", s, "de", src)
