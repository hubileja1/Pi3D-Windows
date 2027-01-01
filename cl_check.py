#!/usr/bin/env python3
"""Decodes the control lists in a V3D_DEBUG=clif log (V3D 7.1) and checks them:
known packets only, list ends on a packet boundary, addresses inside known BOs.

Usage: cl_check.py v3d_packet.xml LOG [-v]          SPDX-License-Identifier: MIT
"""
import re, sys
import xml.etree.ElementTree as ET

VER, log, verbose = 71, sys.argv[2], '-v' in sys.argv


def ok_ver(e):
    return int(e.get('min_ver', 0)) <= VER <= int(e.get('max_ver', 999) or 999)


packets = {}
for p in ET.parse(sys.argv[1]).getroot():
    if p.tag != 'packet' or not ok_ver(p):
        continue
    fields, bits = [], 0
    for f in p:
        if f.tag != 'field' or not ok_ver(f):
            continue
        s = f.get('start')
        start = int(s[:-1]) * 8 if s.endswith('b') else int(s)
        size = int(f.get('size'))
        fields.append((f.get('name'), start, size, f.get('type')))
        bits = max(bits, start + size)
    packets.setdefault(int(p.get('code')), []).append((p.get('name'), p.get('cl'), 1 + (bits + 7) // 8, fields))

mem, bos, runs, cur, mode = {}, {}, [], None, None
pend = []
for line in open(log, encoding='utf-8', errors='replace'):
    m = re.match(r'apr: bo \d+ size (\d+) va ([0-9a-f]+)', line)
    if m:
        bos[int(m[2], 16)] = int(m[1])
    line = line.replace('MESA: info: ', '').strip()
    m = re.match(r'@format binary /\* \[\S+_0x([0-9a-f]+)\+0x([0-9a-f]+)\]', line)
    if m:
        cur = int(m[1], 16) + int(m[2], 16)
        continue
    if line.startswith('0x') and cur is not None and re.fullmatch(r'(0x[0-9a-f]{8} ?)+', line):
        for x in line.split():
            for b in int(x, 16).to_bytes(4, 'little'):
                mem[cur] = b
                cur += 1
        continue
    if line.startswith('@format'):
        cur = None
    m = re.match(r'apr: CL bcl ([0-9a-f]+)\.\.([0-9a-f]+) rcl ([0-9a-f]+)\.\.([0-9a-f]+)', line)
    if m:
        a = [int(x, 16) for x in m.groups()]
        runs += [('B', a[0], a[1], dict(mem)), ('R', a[2], a[3], dict(mem))]

errors = 0


def bad(msg):
    global errors
    errors += 1
    print('  ERROR', msg)


def in_bo(a):
    return any(b <= a < b + s for b, s in bos.items())


def decode(kind, pc, end, ram, depth=0):
    """Walks one list. A generic tile list (kind G) ends at Return from sub-list."""
    n = 0
    while pc != end:
        code = ram.get(pc)
        cands = [p for p in packets.get(code, []) if not p[1] or kind in ('G', p[1])]
        if not cands:
            return bad(f'{pc:08x}: unknown packet {code} in {kind} list')
        name, _, size, fields = cands[0]
        if any(pc + i not in ram for i in range(size)):
            return bad(f'{pc:08x}: {name} runs past dumped memory')
        v = int.from_bytes(bytes(ram[pc + 1 + i] for i in range(size - 1)), 'little') if size > 1 else 0
        out, addr = [], {}
        for fname, start, bits, typ in fields:
            x = v >> start & ((1 << bits) - 1)
            if typ == 'address':
                x <<= 32 - bits if bits < 32 else 0
                addr[fname] = x
                out.append(f'{fname}={x:08x}')
                if x and not in_bo(x):
                    bad(f'{pc:08x}: {name}: {fname}={x:08x} is in no BO')
            else:
                out.append(f'{fname}={x}')
        if verbose:
            print('  ' + '  ' * depth + f'{pc:08x} {name}' + (': ' + ', '.join(out) if out else ''))
        n += 1
        pc += size
        if name == 'Branch':
            pc = addr['address']
        elif name == 'Return from sub-list':
            return n if kind == 'G' else bad('return outside a sub-list')
        elif name in ('Start Address of Generic Tile List', 'Branch to Sub-list') and depth == 0:
            sub_end = addr.get('end', -1)
            decode('G', addr.get('start', addr.get('address')), sub_end or -1, ram, 1)
        if end != -1 and kind != 'G' and n > 100000:
            return bad('list does not reach its end')
    return n


for kind, a, b, ram in runs:
    print(f'{kind}CL {a:08x}..{b:08x}')
    n = decode(kind, a, b, ram)
    print(f'  {n} packets')
if not runs:
    bad('no submissions in the log')
print('FAIL' if errors else 'PASS', f'{len(runs)} lists, {errors} errors')
sys.exit(bool(errors))