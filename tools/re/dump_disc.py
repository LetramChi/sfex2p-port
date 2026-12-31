#!/usr/bin/env python3
"""Lists and extracts the files of a PS1 disc (.cue/.bin or .iso) to
compare versions (US SLUS-01105 vs JP).

    python tools/re/dump_disc.py <disc.cue> <output_folder> [--zip file.zip]

Writes in <output_folder>:
  files.txt      path, LBA, size, mode (form1/xa), sha1 of each file
  <files>        all the data files (form1), with their path
The XA/STR audio/video files (form2) are only listed.

--zip builds a small zip to share: files.txt, SYSTEM.CNF, the
executable and the data files smaller than --max-kb (default 4096 KB).

A .chd is converted first with: chdman extractcd -i game.chd -o game.cue
"""
import argparse
import hashlib
import os
import re
import struct
import sys
import zipfile

RAW = 2352


class Disc:
    def __init__(self, path):
        self.f = open(path, "rb")
        size = os.path.getsize(path)
        self.raw = size % RAW == 0 and size % 2048 != 0 or path.lower().endswith(".bin")
        self.sec = RAW if self.raw else 2048

    def sector(self, lba):
        self.f.seek(lba * self.sec)
        s = self.f.read(self.sec)
        if not self.raw:
            return s, False
        submode = s[18] if len(s) > 18 else 0
        form2 = bool(submode & 0x20)
        return s[24:24 + 2048], form2

    def read(self, lba, size):
        out = bytearray()
        form2 = False
        n = (size + 2047) // 2048
        for i in range(n):
            d, f2 = self.sector(lba + i)
            form2 = form2 or f2
            out += d
        return bytes(out[:size]), form2


def bin_from_cue(cue):
    text = open(cue, "r", errors="replace").read()
    m = re.search(r'FILE\s+"([^"]+)"', text) or re.search(r"FILE\s+(\S+)", text)
    if not m:
        sys.exit("cannot find FILE in the .cue")
    return os.path.join(os.path.dirname(os.path.abspath(cue)), m.group(1))


def walk(disc, lba, size, prefix, out):
    data, _ = disc.read(lba, size)
    pos = 0
    while pos < len(data):
        ln = data[pos]
        if ln == 0:
            pos = (pos // 2048 + 1) * 2048   # rest of the sector empty
            continue
        rec = data[pos:pos + ln]
        elba = struct.unpack_from("<I", rec, 2)[0]
        esize = struct.unpack_from("<I", rec, 10)[0]
        flags = rec[25]
        nlen = rec[32]
        name = rec[33:33 + nlen]
        pos += ln
        if name in (b"\x00", b"\x01"):
            continue
        name = name.decode("ascii", "replace").split(";")[0]
        path = prefix + name
        if flags & 2:
            walk(disc, elba, esize, path + "/", out)
        else:
            out.append((path, elba, esize))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("disc")
    ap.add_argument("out")
    ap.add_argument("--zip")
    ap.add_argument("--max-kb", type=int, default=4096)
    a = ap.parse_args()

    path = bin_from_cue(a.disc) if a.disc.lower().endswith(".cue") else a.disc
    disc = Disc(path)
    pvd, _ = disc.sector(16)
    if pvd[1:6] != b"CD001":
        sys.exit("it is not an ISO9660 disc (CD001 missing in sector 16)")
    root = pvd[156:156 + 34]
    files = []
    walk(disc, struct.unpack_from("<I", root, 2)[0], struct.unpack_from("<I", root, 10)[0], "", files)

    os.makedirs(a.out, exist_ok=True)
    exe = None
    rows = []
    for p, lba, size in sorted(files, key=lambda t: t[1]):
        data, form2 = disc.read(lba, size)
        mode = "xa" if form2 else "form1"
        sha = hashlib.sha1(data).hexdigest() if not form2 else "-"
        rows.append(f"{p}\t{lba}\t{size}\t{mode}\t{sha}")
        if form2:
            continue
        dst = os.path.join(a.out, *p.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as fo:
            fo.write(data)
        if p.upper() == "SYSTEM.CNF":
            m = re.search(rb"BOOT\s*=\s*cdrom:\\?([^;\r\n]+)", data)
            if m:
                exe = m.group(1).decode("ascii", "replace").replace("\\", "/").lstrip("/")
    with open(os.path.join(a.out, "files.txt"), "w") as fo:
        fo.write("path\tlba\tsize\tmode\tsha1\n" + "\n".join(rows) + "\n")
    print(f"{len(files)} files; executable: {exe}; output in {a.out}")

    if a.zip:
        with zipfile.ZipFile(a.zip, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(os.path.join(a.out, "files.txt"), "files.txt")
            for p, lba, size in files:
                src = os.path.join(a.out, *p.split("/"))
                if not os.path.exists(src):
                    continue
                if p.upper() == "SYSTEM.CNF" or (exe and p.upper() == exe.upper()) \
                        or size <= a.max_kb * 1024:
                    z.write(src, p)
        print(f"zip to share: {a.zip} ({os.path.getsize(a.zip) // 1024} KB)")


if __name__ == "__main__":
    main()
