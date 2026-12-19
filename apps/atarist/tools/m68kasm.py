#!/usr/bin/env python3
"""A small 68000 assembler, enough for the app's own test disks (mkdemo.py).

(The Amiga app's tools/m68kasm.py, as it is.)

Motorola syntax, two passes. Labels end in ':' (local ones start with '.'
and belong to the last global label). Numbers: decimal, $hex, %binary,
'c' characters; expressions with + - * / << >> & | and parentheses, labels
and equ symbols. Directives: equ (name equ value), dc.b/dc.w/dc.l, ds.b/ds.w,
even. Branches take .s (an 8-bit displacement) or .w (16-bit, the default).

Instructions: move movea moveq lea pea add adda addq addi sub suba subq subi
and andi or ori eor eori cmp cmpa cmpi tst clr not neg ext swap
lsl lsr asl asr rol ror mulu muls divu btst bset bclr bchg bra bsr b<cc>
db<cc> dbf jmp jsr rts nop.

    asm = Asm(origin)
    code = asm.assemble(text)     # bytes; asm.labels has the addresses
"""
import re

SIZES = {'b': 1, 'w': 2, 'l': 4}
CC = {'t': 0, 'f': 1, 'hi': 2, 'ls': 3, 'cc': 4, 'hs': 4, 'cs': 5, 'lo': 5, 'ne': 6, 'eq': 7,
      'vc': 8, 'vs': 9, 'pl': 10, 'mi': 11, 'ge': 12, 'lt': 13, 'gt': 14, 'le': 15}


class AsmError(Exception):
    pass


class EA:
    """An effective address: mode, reg, extension words (a callable of pc)."""

    def __init__(self, mode, reg, ext=None, value=None):
        self.mode, self.reg = mode, reg
        self.ext = ext or (lambda pc, size: [])
        self.value = value          # for #imm and plain numbers

    @property
    def bits(self):
        return (self.mode << 3) | self.reg


def _num(tok):
    tok = tok.strip()
    if tok.startswith('$'):
        return int(tok[1:], 16)
    if tok.startswith('%'):
        return int(tok[1:], 2)
    if len(tok) == 3 and tok[0] == tok[2] == "'":
        return ord(tok[1])
    return int(tok, 10)


class Asm:
    def __init__(self, origin=0):
        self.origin = origin
        self.labels = {}
        self.symbols = {}

    # ---- expressions ----
    def eval(self, expr, final):
        expr = expr.strip()
        names = self.symbols.copy()
        names.update(self.labels)

        def sub(m):
            t = m.group(0)
            if t[0] in '$%' or t[0].isdigit():
                return str(_num(t))
            if t[0] == "'":
                return str(ord(t[1]))
            name = self.scope(t)
            if name in names:
                return str(names[name])
            if t in names:
                return str(names[t])
            if final:
                raise AsmError('unknown symbol ' + t)
            return '0'
        py = re.sub(r"\$[0-9a-fA-F]+|%[01]+|'.'|\.?[A-Za-z_][A-Za-z0-9_.]*|\d+", sub, expr)
        py = py.replace('/', '//')
        try:
            return int(eval(py, {'__builtins__': {}}))
        except Exception as e:
            raise AsmError('bad expression %r: %s' % (expr, e))

    def scope(self, name):
        return self.cur + name if name.startswith('.') else name

    # ---- operands ----
    def ea(self, s, final):
        s = s.strip()
        m = re.fullmatch(r'([dD])([0-7])', s)
        if m:
            return EA(0, int(m.group(2)))
        m = re.fullmatch(r'([aA])([0-7])|(sp|SP)', s)
        if m:
            return EA(1, 7 if m.group(3) else int(m.group(2)))
        m = re.fullmatch(r'\((a[0-7]|sp)\)\+', s, re.I)
        if m:
            return EA(3, self.areg(m.group(1)))
        m = re.fullmatch(r'-\((a[0-7]|sp)\)', s, re.I)
        if m:
            return EA(4, self.areg(m.group(1)))
        m = re.fullmatch(r'\((a[0-7]|sp)\)', s, re.I)
        if m:
            return EA(2, self.areg(m.group(1)))
        m = re.fullmatch(r'(.*)\((a[0-7]|sp),\s*([da][0-7])(\.[wl])?\)', s, re.I)
        if m:
            d = self.eval(m.group(1) or '0', final)
            x = m.group(3).lower()
            xl = 1 if (m.group(4) or '.w').lower() == '.l' else 0
            ext = ((1 if x[0] == 'a' else 0) << 15) | (int(x[1]) << 12) | (xl << 11) | (d & 0xff)
            if final and not -128 <= d <= 127:
                raise AsmError('index displacement out of range: ' + s)
            return EA(6, self.areg(m.group(2)), lambda pc, size: [ext])
        m = re.fullmatch(r'(.*)\((pc)\)', s, re.I)
        if m:
            target = self.eval(m.group(1), final)

            def ext(pc, size, target=target):
                d = target - pc
                if final and not -32768 <= d <= 32767:
                    raise AsmError('pc displacement out of range')
                return [d & 0xffff]
            return EA(7, 2, ext)
        m = re.fullmatch(r'(.*)\((a[0-7]|sp)\)', s, re.I)
        if m:
            d = self.eval(m.group(1), final)
            if final and not -32768 <= d <= 32767:
                raise AsmError('displacement out of range: ' + s)
            return EA(5, self.areg(m.group(2)), lambda pc, size: [d & 0xffff])
        if s.startswith('#'):
            v = self.eval(s[1:], final)

            def ext(pc, size, v=v):
                if size == 4:
                    return [(v >> 16) & 0xffff, v & 0xffff]
                return [v & (0xff if size == 1 else 0xffff)]
            return EA(7, 4, ext, value=v)
        # absolute: .w if it fits sign-extended, else .l
        short = s.endswith('.w')
        v = self.eval(s[:-2] if short or s.endswith('.l') else s, final)
        if short:
            return EA(7, 0, lambda pc, size: [v & 0xffff], value=v)
        return EA(7, 1, lambda pc, size: [(v >> 16) & 0xffff, v & 0xffff], value=v)

    @staticmethod
    def areg(t):
        t = t.lower()
        return 7 if t == 'sp' else int(t[1])

    @staticmethod
    def split_ops(s):
        ops, depth, cur = [], 0, ''
        for ch in s:
            if ch == '(':
                depth += 1
            elif ch == ')':
                depth -= 1
            if ch == ',' and depth == 0:
                ops.append(cur)
                cur = ''
            else:
                cur += ch
        if cur.strip():
            ops.append(cur)
        return [o.strip() for o in ops]

    # ---- one instruction: list of words (pc = its address) ----
    def insn(self, mn, size, ops, pc, final):
        S = SIZES.get(size, 2)
        sz2 = {1: 0, 2: 1, 4: 2}[S]          # the usual 2-bit size field
        words = []

        def emit_ea_ext(e, at):
            return e.ext(at, S)

        def one_ea(op, e):
            w = [op | e.bits]
            w += emit_ea_ext(e, pc + 2)
            return w

        def branch_target(lbl):
            t = self.eval(lbl, final)
            d = t - (pc + 2)
            if final and not -32768 <= d <= 32767:
                raise AsmError('branch out of range')
            return d & 0xffff

        if mn in ('rts', 'nop'):
            return [0x4E75 if mn == 'rts' else 0x4E71]
        if mn == 'move' or mn == 'movea':
            src, dst = self.ea(ops[0], final), self.ea(ops[1], final)
            msz = {1: 1, 2: 3, 4: 2}[S]
            w = [(msz << 12) | (dst.reg << 9) | (dst.mode << 6) | src.bits]
            w += src.ext(pc + 2, S)
            w += dst.ext(pc + 2 + 2 * (len(w) - 1), S)
            return w
        if mn == 'moveq':
            v = self.eval(ops[0].lstrip('#'), final)
            d = self.ea(ops[1], final)
            if final and not -128 <= v <= 127:
                raise AsmError('moveq out of range')
            return [0x7000 | (d.reg << 9) | (v & 0xff)]
        if mn == 'lea':
            src, dst = self.ea(ops[0], final), self.ea(ops[1], final)
            return [0x41C0 | (dst.reg << 9) | src.bits] + src.ext(pc + 2, 4)
        if mn == 'pea':
            src = self.ea(ops[0], final)
            return [0x4840 | src.bits] + src.ext(pc + 2, 4)
        if mn in ('jmp', 'jsr'):
            src = self.ea(ops[0], final)
            return [(0x4EC0 if mn == 'jmp' else 0x4E80) | src.bits] + src.ext(pc + 2, 4)
        if mn in ('addq', 'subq'):
            v = self.eval(ops[0].lstrip('#'), final)
            d = self.ea(ops[1], final)
            if final and not 1 <= v <= 8:
                raise AsmError('addq/subq range')
            return one_ea(0x5000 | ((v & 7) << 9) | (0x100 if mn == 'subq' else 0) | (sz2 << 6), d)
        if mn in ('addi', 'subi', 'cmpi', 'andi', 'ori', 'eori'):
            base = {'ori': 0x0000, 'andi': 0x0200, 'subi': 0x0400, 'addi': 0x0600, 'eori': 0x0A00, 'cmpi': 0x0C00}[mn]
            imm, d = self.ea(ops[0], final), self.ea(ops[1], final)
            w = [base | (sz2 << 6) | d.bits]
            w += imm.ext(pc + 2, S)
            w += d.ext(pc + 2 + 2 * (len(w) - 1), S)
            return w
        if mn in ('add', 'sub', 'and', 'or', 'cmp', 'eor', 'adda', 'suba', 'cmpa'):
            src, dst = self.ea(ops[0], final), self.ea(ops[1], final)
            if src.mode == 7 and src.reg == 4 and mn in ('add', 'sub', 'and', 'or', 'cmp', 'eor') and dst.mode != 1:
                return self.insn(mn + 'i', size, ops, pc, final)
            base = {'add': 0xD000, 'sub': 0x9000, 'and': 0xC000, 'or': 0x8000, 'cmp': 0xB000, 'eor': 0xB000,
                    'adda': 0xD000, 'suba': 0x9000, 'cmpa': 0xB000}[mn]
            if dst.mode == 1 or mn.endswith('a'):            # address register destination
                opm = 3 if S == 2 else 7
                return [base | (dst.reg << 9) | (opm << 6) | src.bits] + src.ext(pc + 2, S)
            if mn == 'eor' or (dst.mode != 0):              # Dn,<ea>
                if src.mode != 0:
                    raise AsmError('%s needs a data register source here' % mn)
                return [base | (src.reg << 9) | ((4 + sz2) << 6) | dst.bits] + dst.ext(pc + 2, S)
            return [base | (dst.reg << 9) | (sz2 << 6) | src.bits] + src.ext(pc + 2, S)
        if mn in ('tst', 'clr', 'not', 'neg'):
            base = {'tst': 0x4A00, 'clr': 0x4200, 'not': 0x4600, 'neg': 0x4400}[mn]
            return one_ea(base | (sz2 << 6), self.ea(ops[0], final))
        if mn == 'ext':
            d = self.ea(ops[0], final)
            return [0x4880 | (0x40 if S == 4 else 0) | d.reg]
        if mn == 'swap':
            return [0x4840 | self.ea(ops[0], final).reg]
        if mn in ('lsl', 'lsr', 'asl', 'asr', 'rol', 'ror'):
            kind = {'as': 0, 'ls': 1, 'ro': 3}[mn[:2]]
            left = 1 if mn[2] == 'l' else 0
            if len(ops) == 1:          # memory, by one
                d = self.ea(ops[0], final)
                return one_ea(0xE0C0 | (kind << 9) | (left << 8), d)
            d = self.ea(ops[1], final)
            if ops[0].startswith('#'):
                n = self.eval(ops[0][1:], final)
                if final and not 1 <= n <= 8:
                    raise AsmError('shift count range')
                return [0xE000 | ((n & 7) << 9) | (left << 8) | (sz2 << 6) | (kind << 3) | d.reg]
            c = self.ea(ops[0], final)
            return [0xE000 | (c.reg << 9) | (left << 8) | (sz2 << 6) | 0x20 | (kind << 3) | d.reg]
        if mn in ('mulu', 'muls', 'divu', 'divs'):
            base = {'mulu': 0xC0C0, 'muls': 0xC1C0, 'divu': 0x80C0, 'divs': 0x81C0}[mn]
            src, dst = self.ea(ops[0], final), self.ea(ops[1], final)
            S = 2
            return [base | (dst.reg << 9) | src.bits] + src.ext(pc + 2, 2)
        if mn in ('btst', 'bchg', 'bclr', 'bset'):
            k = {'btst': 0, 'bchg': 1, 'bclr': 2, 'bset': 3}[mn]
            d = self.ea(ops[1], final)
            if ops[0].startswith('#'):
                n = self.eval(ops[0][1:], final)
                return [0x0800 | (k << 6) | d.bits, n & 0xff] + d.ext(pc + 4, 1)
            s = self.ea(ops[0], final)
            return [0x0100 | (s.reg << 9) | (k << 6) | d.bits] + d.ext(pc + 2, 1)
        if mn in ('bra', 'bsr') or (mn[0] == 'b' and mn[1:] in CC and mn[1:] not in ('t', 'f')):
            cc = 0 if mn == 'bra' else 1 if mn == 'bsr' else CC[mn[1:]]
            if size in ('s', 'b'):          # the short form: an 8-bit displacement
                d = self.eval(ops[0], final) - (pc + 2)
                if final and (not -128 <= d <= 127 or d == 0):
                    raise AsmError('short branch out of range')
                return [0x6000 | (cc << 8) | (d & 0xff)]
            return [0x6000 | (cc << 8), branch_target(ops[0])]
        if mn.startswith('db') and (mn[2:] in CC or mn == 'dbra'):
            cc = 1 if mn == 'dbra' else CC[mn[2:]]
            d = self.ea(ops[0], final)
            return [0x50C8 | (cc << 8) | d.reg, branch_target(ops[1])]
        raise AsmError('unknown instruction ' + mn)

    # ---- the source ----
    def assemble(self, text):
        lines = []
        for raw in text.split('\n'):
            line = raw.split(';')[0].rstrip()
            if line.strip():
                lines.append(line)
        out = b''
        for final in (False, True):
            pc = self.origin
            self.cur = ''
            out = bytearray()
            for line in lines:
                m = re.match(r'^([A-Za-z_.][A-Za-z0-9_.]*):', line)
                if m:
                    name = m.group(1)
                    if not name.startswith('.'):
                        self.cur = name
                    self.labels[self.scope(name)] = pc
                    line = line[m.end():]
                if not line.strip():
                    continue
                m = re.match(r'^\s*([A-Za-z_][A-Za-z0-9_]*)\s+equ\s+(.*)$', line, re.I)
                if m:
                    self.symbols[m.group(1)] = self.eval(m.group(2), final)
                    continue
                parts = line.strip().split(None, 1)
                op = parts[0].lower()
                args = parts[1] if len(parts) > 1 else ''
                mn, _, size = op.partition('.')
                try:
                    if mn == 'even':
                        if pc & 1:
                            out.append(0)
                            pc += 1
                        continue
                    if mn == 'dc':
                        n = SIZES[size or 'w']
                        for a in self.split_ops(args):
                            if a.startswith('"'):
                                bs = a.strip('"').encode('latin-1')
                                out += bs
                                pc += len(bs)
                                continue
                            v = self.eval(a, final) & ((1 << (8 * n)) - 1)
                            out += v.to_bytes(n, 'big')
                            pc += n
                        continue
                    if mn == 'ds':
                        n = SIZES[size or 'w'] * self.eval(args, final)
                        out += bytes(n)
                        pc += n
                        continue
                    words = self.insn(mn, size or 'w', self.split_ops(args), pc, final)
                except AsmError as e:
                    raise AsmError('%s: %s' % (line.strip(), e))
                if pc & 1:
                    raise AsmError('instruction at an odd address: ' + line.strip())
                for w in words:
                    out += (w & 0xffff).to_bytes(2, 'big')
                pc += 2 * len(words)
        return bytes(out)
