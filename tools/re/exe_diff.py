#!/usr/bin/env python3
"""Compares two PS-X EXE executables (e.g. SLUS_011.05 vs SLPS_025.08)
ignoring addresses (jal/j, immediates of lui/addiu/lw/sw...), to see
which code belongs to each version.

    python tools/re/exe_diff.py us/SLUS_011.05 jp/SLPS_025.08 [--min 4]

Lists the stretches that differ (US..US / JP..JP, in words). With capstone
installed (pip install capstone) it adds the disassembly of the short
stretches in <output>.hunks.txt.
"""
import argparse, difflib, struct

ADDR_OPS = {0x0F, 0x09, 0x0D, 0x23, 0x2B, 0x20, 0x24, 0x28, 0x29, 0x21, 0x25,
            0x22, 0x26, 0x2A, 0x2E, 0x0A, 0x0B, 0x08, 0x0C, 0x32, 0x3A}


def load(path):
    d = open(path, "rb").read()
    t = struct.unpack_from("<I", d, 0x18)[0]
    body = d[0x800:]
    return t, [struct.unpack_from("<I", body, i)[0] for i in range(0, len(body) // 4 * 4, 4)]


def norm(w):
    op = w >> 26
    if op in (2, 3):
        return w & 0xFC000000
    if op in ADDR_OPS:
        return w & 0xFFFF0000
    return w


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--min", type=int, default=1, help="minimum length of the stretch (words)")
    ap.add_argument("--out", default="exe_diff")
    a = ap.parse_args()
    ta, A = load(a.a)
    tb, B = load(a.b)
    sm = difflib.SequenceMatcher(None, [norm(w) for w in A], [norm(w) for w in B], autojunk=False)
    ops = [o for o in sm.get_opcodes() if o[0] != "equal"]
    with open(a.out + ".txt", "w") as f:
        for tag, i1, i2, j1, j2 in ops:
            if max(i2 - i1, j2 - j1) < a.min:
                continue
            f.write(f"{tag:8s} A {ta + i1 * 4:#x}..{ta + i2 * 4:#x} ({i2 - i1})  "
                    f"B {tb + j1 * 4:#x}..{tb + j2 * 4:#x} ({j2 - j1})\n")
    try:
        import capstone
    except ImportError:
        print(f"{len(ops)} stretches -> {a.out}.txt (no capstone: no disassembly)")
        return
    md = capstone.Cs(capstone.CS_ARCH_MIPS, capstone.CS_MODE_MIPS32 + capstone.CS_MODE_LITTLE_ENDIAN)

    def dis(words, addr):
        b = b"".join(struct.pack("<I", w) for w in words)
        return " ; ".join(f"{i.mnemonic} {i.op_str}" for i in md.disasm(b, addr)) or "?"
    with open(a.out + ".hunks.txt", "w") as f:
        for tag, i1, i2, j1, j2 in ops:
            if tag == "replace" and i2 - i1 <= 3 and j2 - j1 <= 3:
                f.write(f"A {ta + i1 * 4:#x}: {dis(A[i1:i2], ta + i1 * 4)}   ||   "
                        f"B {tb + j1 * 4:#x}: {dis(B[j1:j2], tb + j1 * 4)}\n")
    print(f"{len(ops)} stretches -> {a.out}.txt, {a.out}.hunks.txt")


if __name__ == "__main__":
    main()
