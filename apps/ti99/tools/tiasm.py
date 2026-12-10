#!/usr/bin/env python3
"""
P4OS - TI-99/4A: a small TMS9900 assembler, for the app's own test and
demo cartridges (tools/mkdemo.py). Not TI's Editor/Assembler: enough of
its syntax for programs written here.

    label   OPCODE operands    ; comment
    * a comment line

Directives: AORG addr, EQU, DATA a,b,..., BYTE a,b,..., TEXT 'abc',
EVEN, BSS n. Numbers: 123, >7F (hex), 'A'. Expressions: + - * / and
labels, '$' the current address. Operands as TI writes them: R3 or 3,
*R3, *R3+, @addr, @addr(R3).

    asm = Asm(); asm.source(text); data = asm.assemble()   # bytes from the
                                                           # first AORG
"""
import re
import sys

# two operands: opcode
FMT1 = {'SZC': 0x4000, 'SZCB': 0x5000, 'S': 0x6000, 'SB': 0x7000, 'C': 0x8000, 'CB': 0x9000,
        'A': 0xA000, 'AB': 0xB000, 'MOV': 0xC000, 'MOVB': 0xD000, 'SOC': 0xE000, 'SOCB': 0xF000}
JUMPS = {'JMP': 0x1000, 'JLT': 0x1100, 'JLE': 0x1200, 'JEQ': 0x1300, 'JHE': 0x1400, 'JGT': 0x1500,
         'JNE': 0x1600, 'JNC': 0x1700, 'JOC': 0x1800, 'JNO': 0x1900, 'JL': 0x1A00, 'JH': 0x1B00, 'JOP': 0x1C00}
CRUBIT = {'SBO': 0x1D00, 'SBZ': 0x1E00, 'TB': 0x1F00}
FMT3 = {'COC': 0x2000, 'CZC': 0x2400, 'XOR': 0x2800, 'MPY': 0x3800, 'DIV': 0x3C00}   # src, Wd
FMT4 = {'LDCR': 0x3000, 'STCR': 0x3400}                                           # src, count
FMT5 = {'SRA': 0x0800, 'SRL': 0x0900, 'SLA': 0x0A00, 'SRC': 0x0B00}                # Wr, count
FMT6 = {'BLWP': 0x0400, 'B': 0x0440, 'X': 0x0480, 'CLR': 0x04C0, 'NEG': 0x0500, 'INV': 0x0540,
        'INC': 0x0580, 'INCT': 0x05C0, 'DEC': 0x0600, 'DECT': 0x0640, 'BL': 0x0680, 'SWPB': 0x06C0,
        'SETO': 0x0700, 'ABS': 0x0740}
IMM = {'LI': 0x0200, 'AI': 0x0220, 'ANDI': 0x0240, 'ORI': 0x0260, 'CI': 0x0280}    # Wr, imm
REG1 = {'STWP': 0x02A0, 'STST': 0x02C0}
IMM1 = {'LWPI': 0x02E0, 'LIMI': 0x0300}
NONE = {'IDLE': 0x0340, 'RSET': 0x0360, 'RTWP': 0x0380, 'CKON': 0x03A0, 'CKOF': 0x03C0, 'LREX': 0x03E0}


class AsmError(Exception):
    pass


class Asm:
    def __init__(self):
        self.lines = []
        self.sym = {}

    def source(self, text):
        for n, line in enumerate(text.splitlines(), 1):
            self.lines.append((n, line))

    # ---- expressions ----
    def value(self, expr, pc, strict):
        expr = expr.strip()
        tokens = re.findall(r">[0-9A-Fa-f]+|'[^']'|\d+|[A-Za-z_][A-Za-z0-9_]*|\$|[-+*/()]", expr)
        out = []
        for t in tokens:
            if t.startswith('>'):
                out.append(str(int(t[1:], 16)))
            elif t.startswith("'"):
                out.append(str(ord(t[1])))
            elif t == '$':
                out.append(str(pc))
            elif re.match(r'[A-Za-z_]', t):
                if t.upper() in self.sym:
                    out.append(str(self.sym[t.upper()]))
                elif strict:
                    raise AsmError('unknown symbol ' + t)
                else:
                    out.append('0')
            elif t == '/':
                out.append('//')
            else:
                out.append(t)
        return eval(''.join(out)) & 0xFFFF if out else 0

    def reg(self, s, pc, strict):
        s = s.strip()
        if re.match(r'^[Rr]\d+$', s):
            return int(s[1:])
        return self.value(s, pc, strict) & 15

    # an operand: (T, S, extra word or None)
    def operand(self, s, pc, strict):
        s = s.strip()
        if s.startswith('*'):
            r = s[1:]
            if r.endswith('+'):
                return 3, self.reg(r[:-1], pc, strict), None
            return 1, self.reg(r, pc, strict), None
        if s.startswith('@'):
            m = re.match(r'^@(.*)\(\s*([Rr]?\d+)\s*\)$', s)
            if m:
                r = self.reg(m.group(2), pc, strict)
                if r == 0:
                    raise AsmError('R0 cannot index')
                return 2, r, self.value(m.group(1), pc, strict)
            return 2, 0, self.value(s[1:], pc, strict)
        return 0, self.reg(s, pc, strict), None

    @staticmethod
    def split_ops(s):
        out, depth, cur, q = [], 0, '', False
        for ch in s:
            if ch == "'":
                q = not q
            if ch == '(' and not q:
                depth += 1
            if ch == ')' and not q:
                depth -= 1
            if ch == ',' and depth == 0 and not q:
                out.append(cur)
                cur = ''
            else:
                cur += ch
        if cur.strip():
            out.append(cur)
        return [o.strip() for o in out]

    # ---- one line: its bytes ----
    def line(self, op, args, pc, strict):
        ops = self.split_ops(args) if args else []
        if op == 'DATA':
            out = b''
            for o in ops:
                v = self.value(o, pc, strict)
                out += bytes([v >> 8, v & 255])
            return out
        if op == 'BYTE':
            return bytes(self.value(o, pc, strict) & 255 for o in ops)
        if op == 'TEXT':
            m = re.match(r"^'(.*)'$", args.strip())
            return m.group(1).encode('latin-1')
        if op == 'BSS':
            return bytes(self.value(ops[0], pc, strict))
        if op == 'EVEN':
            return b'\0' if pc & 1 else b''
        words = []
        if op in FMT1:
            ts, s, xs = self.operand(ops[0], pc, strict)
            td, d, xd = self.operand(ops[1], pc, strict)
            words = [FMT1[op] | td << 10 | d << 6 | ts << 4 | s] + [x for x in (xs, xd) if x is not None]
        elif op in JUMPS or op in CRUBIT:
            if op in JUMPS:
                t = self.value(ops[0], pc, strict)
                disp = (t - (pc + 2)) // 2 if strict else 0
                if strict and not -128 <= disp <= 127:
                    raise AsmError('jump too far')
                words = [JUMPS[op] | (disp & 255)]
            else:
                words = [CRUBIT[op] | (self.value(ops[0], pc, strict) & 255)]
        elif op in FMT3:
            ts, s, xs = self.operand(ops[0], pc, strict)
            d = self.reg(ops[1], pc, strict)
            words = [FMT3[op] | d << 6 | ts << 4 | s] + ([xs] if xs is not None else [])
        elif op in FMT4:
            ts, s, xs = self.operand(ops[0], pc, strict)
            c = self.value(ops[1], pc, strict) & 15
            words = [FMT4[op] | c << 6 | ts << 4 | s] + ([xs] if xs is not None else [])
        elif op in FMT5:
            r = self.reg(ops[0], pc, strict)
            c = self.value(ops[1], pc, strict) & 15
            words = [FMT5[op] | c << 4 | r]
        elif op in FMT6:
            ts, s, xs = self.operand(ops[0], pc, strict)
            words = [FMT6[op] | ts << 4 | s] + ([xs] if xs is not None else [])
        elif op in IMM:
            words = [IMM[op] | self.reg(ops[0], pc, strict), self.value(ops[1], pc, strict)]
        elif op in REG1:
            words = [REG1[op] | self.reg(ops[0], pc, strict)]
        elif op in IMM1:
            words = [IMM1[op], self.value(ops[0], pc, strict)]
        elif op in NONE:
            words = [NONE[op]]
        elif op in ('NOP',):
            words = [0x1000]
        elif op in ('RT',):
            words = [0x045B]
        else:
            raise AsmError('unknown instruction ' + op)
        return b''.join(bytes([w >> 8 & 255, w & 255]) for w in words)

    def parse(self, raw):
        if raw.startswith('*'):
            return None
        text = self.strip_comment(raw)
        if not text.strip():
            return None
        label = None
        if text[0] not in ' \t':
            parts = text.split(None, 1)
            label = parts[0].rstrip(':').upper()
            text = parts[1] if len(parts) > 1 else ''
        parts = text.strip().split(None, 1)
        op = parts[0].upper() if parts else ''
        args = parts[1] if len(parts) > 1 else ''
        return label, op, args

    @staticmethod
    def strip_comment(raw):
        q = False
        for i, ch in enumerate(raw):
            if ch == "'":
                q = not q
            if ch == ';' and not q:
                return raw[:i].rstrip()
        return raw.rstrip()

    def assemble(self):
        out = None
        for strict in (False, True):
            pc, base, out = 0, None, bytearray()
            for n, raw in self.lines:
                try:
                    p = self.parse(raw)
                    if not p:
                        continue
                    label, op, args = p
                    if op == 'EQU':
                        self.sym[label] = self.value(args, pc, strict)
                        continue
                    if op == 'AORG':
                        pc = self.value(args, pc, strict)
                        if base is None:
                            base = pc
                        if strict and pc - base > len(out):
                            out.extend(b'\0' * (pc - base - len(out)))
                        if label:
                            self.sym[label] = pc
                        continue
                    if op == 'END':
                        break
                    if op not in ('BYTE', 'TEXT', 'BSS') and op and pc & 1:
                        pc += 1
                        if strict:
                            out.append(0)
                    if label:
                        self.sym[label] = pc
                    if not op:
                        continue
                    b = self.line(op, args, pc, strict)
                    if strict:
                        if base is None:
                            base = 0
                        off = pc - base
                        if off > len(out):
                            out.extend(b'\0' * (off - len(out)))
                        out[off:off + len(b)] = b
                    pc += len(b)
                except AsmError as e:
                    raise AsmError('line %d: %s: %s' % (n, e, raw.strip()))
        return bytes(out)


if __name__ == '__main__':
    a = Asm()
    a.source(open(sys.argv[1]).read())
    data = a.assemble()
    open(sys.argv[2], 'wb').write(data)
    print('%d bytes' % len(data))
