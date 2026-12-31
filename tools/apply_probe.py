#!/usr/bin/env python3
"""Passes the identity data of YOUR disc (probe_disc.py --json-out) to game.toml.

It only touches these keys and leaves the rest of the file as it is:
  [game]          disc
  [prepare_disc]  bin_name, cue_name, known_sizes, known_md5, known_sha1

Usage: python tools/apply_probe.py disc/probe.json [game.toml]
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
            # insert before the blank lines at the end of the section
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
        print(f"error: the disc is {serial or 'unknown'}, expected "
              f"{EXPECTED_SERIAL} (Street Fighter EX2 Plus USA)", file=sys.stderr)
        return 1

    tracks = int(probe.get("track_count", 0))
    if tracks <= 1:
        print("warning: the .cue has only 1 track. To play online it is better to use a "
              "complete Redump dump (all the tracks).", file=sys.stderr)

    text = toml_path.read_text(encoding="utf-8").replace("\r\n", "\n")
    text = set_keys(text, "game", {"disc": f"disc/{probe['cue_name']}"})
    text = set_keys(text, "prepare_disc", {
        "bin_name": probe["bin_name"],
        "cue_name": probe["cue_name"],
        "known_sizes": [int(probe["data_track_size"])],
        "known_md5": [probe["data_track_md5"]],
        "known_sha1": [probe["data_track_sha1"]],
    })
    # Always LF (.gitattributes: *.toml eol=lf). On Windows write_text would turn
    # each line into CRLF and GitHub Desktop would show game.toml as modified.
    with open(toml_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"game.toml updated ({serial}, {tracks} track(s), "
          f"md5 {probe['data_track_md5']})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
