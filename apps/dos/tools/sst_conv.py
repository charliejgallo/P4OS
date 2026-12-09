import gzip, json, struct, sys, os
src, dst, N = sys.argv[1], sys.argv[2], int(sys.argv[3])
meta = json.load(open(os.path.join(src, 'metadata.json')))['opcodes']
ORDER = ['ax','cx','dx','bx','sp','bp','si','di','es','cs','ss','ds','ip','flags']
PREF = {0x26,0x2e,0x36,0x3e,0xf0,0xf2,0xf3}
for fn in sorted(os.listdir(src)):
    if not fn.endswith('.json.gz'): continue
    name = fn[:-8]
    parts = name.split('.')
    key = parts[0]
    m = meta.get(key, {})
    tests = json.load(gzip.open(os.path.join(src, fn)))[:N]
    out = bytearray()
    cnt = 0
    for t in tests:
        md = m
        if 'reg' in m:
            md = m['reg'].get(parts[1], {}) if len(parts) > 1 else {}
        if md.get('status') in ('fpu', 'prefix', 'undefined'):
            continue
        mask = md.get('flags-mask', 0xFFFF)
        ini = t['initial']['regs']
        fin = dict(ini); fin.update(t['final']['regs'])
        out += struct.pack('<H', mask)
        out += struct.pack('<14H', *[ini[k] for k in ORDER])
        ram = t['initial']['ram']
        out += struct.pack('<H', len(ram))
        for a, v in ram: out += struct.pack('<IB', a, v)
        out += struct.pack('<14H', *[fin[k] for k in ORDER])
        fr = t['final']['ram']
        out += struct.pack('<H', len(fr))
        for a, v in fr: out += struct.pack('<IB', a, v)
        nb = t['name'].encode()[:60]
        out += struct.pack('<B', len(nb)) + nb
        cnt += 1
    open(os.path.join(dst, name + '.bin'), 'wb').write(struct.pack('<I', cnt) + out)
print('ok')
