#!/usr/bin/env python3
"""Pasa los datos de identidad de TU disco (probe_disc.py --json-out) a game.toml.

Solo toca estas claves y deja el resto del archivo como esta:
  [game]          disc
  [prepare_disc]  bin_name, cue_name, known_sizes, known_md5, known_sha1
  [netplay]       required_tracks, required_disc_fp

Uso: python tools/apply_probe.py disc/probe.json [game.toml]
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

EXPECTED_SERIAL = "SLUS-01105"


def toml_value(v):
    if isinstance(v, list):
        return "[" + ", ".join(toml_value(x) for x in v) + "]"
    if isinstance(v, int):
        return str(v)
    return json.dumps(str(v))


def set_keys(text: str, section: str, values: dict) -> str:
    lines = text.splitlines()
    start = None
    for i, ln in enumerate(lines):
        if ln.strip() == f"[{section}]":
            start = i
            break
    if start is None:
        lines += ["", f"[{section}]"]
        start = len(lines) - 1
    end = len(lines)
    for j in range(start + 1, len(lines)):
        if re.match(r"^\s*\[", lines[j]):
            end = j
            break
    for key, val in values.items():
        new = f"{key} = {toml_value(val)}"
        for j in range(start + 1, end):
            if re.match(rf"^\s*{re.escape(key)}\s*=", lines[j]):
                lines[j] = new
                break
        else:
            # insertar antes de las lineas en blanco del final de la seccion
            k = end
            while k - 1 > start and not lines[k - 1].strip():
                k -= 1
            lines.insert(k, new)
            end += 1
    return "\n".join(lines) + "\n"


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    probe = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    toml_path = Path(sys.argv[2] if len(sys.argv) > 2 else "game.toml")

    serial = probe.get("serial", "")
    if serial != EXPECTED_SERIAL:
        print(f"error: el disco es {serial or 'desconocido'}, se esperaba "
              f"{EXPECTED_SERIAL} (Street Fighter EX2 Plus USA)", file=sys.stderr)
        return 1

    tracks = int(probe.get("track_count", 0))
    if tracks <= 1:
        print("aviso: el .cue tiene 1 sola pista. Para jugar en red conviene un "
              "dump Redump completo (todas las pistas).", file=sys.stderr)

    text = toml_path.read_text(encoding="utf-8").replace("\r\n", "\n")
    text = set_keys(text, "game", {"disc": f"disc/{probe['cue_name']}"})
    text = set_keys(text, "prepare_disc", {
        "bin_name": probe["bin_name"],
        "cue_name": probe["cue_name"],
        "known_sizes": [int(probe["data_track_size"])],
        "known_md5": [probe["data_track_md5"]],
        "known_sha1": [probe["data_track_sha1"]],
    })
    text = set_keys(text, "netplay", {
        "required_tracks": tracks,
        "required_disc_fp": probe["required_disc_fp"],
    })
    # Siempre LF (.gitattributes: *.toml eol=lf). En Windows write_text pasaria
    # cada linea a CRLF y GitHub Desktop mostraria game.toml como modificado.
    with open(toml_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"game.toml actualizado ({serial}, {tracks} pista(s), "
          f"md5 {probe['data_track_md5']})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
