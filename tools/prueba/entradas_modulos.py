#!/usr/bin/env python3
"""Which entries of the disc's modules were left without a translation.

  entradas_modulos.py <generated/> <data/files/> [--anotar]

The translator misses the cases of a switch that are also reached straight on
from the previous case, and the small functions at the end of a module. Here
the pointer tables and jumps of each module are looked at against what was translated,
with the rule the game uses when running: ranges and checksum of each entry against the bytes.
A pointer only counts if it falls inside a translated function: at the beginning of the
modules there is movement data that looks like code. --anotar adds them to
aot/overlays.json. With none missing it ends with 0."""
import collections, json, re, struct, sys, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'psxrecomp/tools'))
import prepared_files
generated, files = Path(sys.argv[1]), Path(sys.argv[2])
profile_path = ROOT / 'aot/overlays.json'
profile = json.loads(profile_path.read_text())

src = (generated / 'overlays_static.c').read_text()
ranges = {m[1]: tuple(int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]+)u', m[2]))
          for m in re.finditer(r'(psx_ov_static_ranges_\d+)\[\] = \{([^}]*)\}', src)}
entries = collections.defaultdict(list)
for m in re.finditer(r'\{ (psx_ov_static_ranges_\d+), \d+u, 0x([0-9A-F]+)u, \w+_func_([0-9A-F]{8}) \}', src):
    entries[int(m[3], 16) & 0x1FFFFFFF].append((ranges[m[1]], int(m[2], 16)))

# The modules the port changes in memory come from the disc's.
prepared = {spec['name']: prepared_files.METHODS[spec['method']][0]((files / spec['source']['file']).read_bytes(), spec)[0]
            for spec in profile.get('prepared_files', [])}

total = 0
for image in profile['images']:
    name, base = image['files'][0], int(image['load_addr'], 16)
    body, phys, known = prepared.get(name) or (files / name).read_bytes(), base & 0x1FFFFFFF, {}
    end = phys + len(body)

    def matches(variant):
        if variant not in known:
            spans, crc = variant
            h, good = 0, True
            for lo, n in zip(spans[::2], spans[1::2]):
                if lo < phys or lo + n > end:
                    good = False
                    break
                h = zlib.crc32(body[lo - phys:lo - phys + n], h)
            known[variant] = good and h == crc
        return known[variant]

    native, code = set(), []
    for at in range(phys, end, 4):
        for variant in entries.get(at, ()):
            if matches(variant):
                native.add(at)
                code += zip(variant[0][::2], variant[0][1::2])
    code = sorted(set(code))
    inside = bytearray(len(body))
    for lo, n in code:
        inside[lo - phys:lo - phys + n] = b'\1' * n
    excluded = [(int(x['start'], 16) & 0x1FFFFFFF, int(x['end'], 16) & 0x1FFFFFFF) for x in image.get('excluded_ranges', [])]
    cases, functions = set(), set()
    for o in range(0, len(body) - 3, 4):
        word, pc = struct.unpack_from('<I', body, o)[0], base + o
        if word % 4 == 0 and base <= word < base + len(body) and inside[word - base] and not inside[o]:
            cases.add(word)
        if not inside[o]:
            continue
        op = word >> 26
        if op in (2, 3):
            target = (pc & 0xF0000000) | (word & 0x3FFFFFF) << 2
        elif op in (4, 5, 6, 7) or (op == 1 and (word >> 16 & 31) in (0, 1, 16, 17)):
            target = pc + 4 + (((word & 0xFFFF) ^ 0x8000) - 0x8000) * 4
        else:
            continue
        if base <= target < base + len(body) and not any(a <= target & 0x1FFFFFFF < b for a, b in excluded):
            (cases if inside[target - base] else functions).add(target)
    new = {'dispatch_entries': sorted(a for a in cases if a & 0x1FFFFFFF not in native),
           'entries': sorted(a for a in functions if a & 0x1FFFFFFF not in native)}
    for key, values in new.items():
        if not values:
            continue
        total += len(values)
        print(name, key, ' '.join('%08X' % a for a in values))
        image[key] = sorted({*image.get(key, []), *('0x%08x' % a for a in values)})
print('faltan', total)
if '--anotar' in sys.argv and total:
    profile_path.write_text(json.dumps(profile, indent=1) + '\n')
sys.exit(1 if total else 0)
