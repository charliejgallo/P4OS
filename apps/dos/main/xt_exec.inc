/*
 * P4OS - DOS: the CPU's loop, included twice by xt_cpu.c: as cpu_exec, and
 * with XT_PROF 1 as cpu_exec_prof, the same instructions with the time of
 * each part taken (xt_cpu_profile()).
 *
 * One function runs the instructions until the budget is spent: IP, the
 * budget and the count live in registers, the code's window (CS's) is
 * looked up once an instruction, the prefixes are cases of the same switch
 * and a ModR/M with a register is decoded in place. Whatever is called out
 * of here and may look at the CPU (an interrupt, the BIOS, a port, a
 * string instruction) gets them written back first (SAVE) and read again
 * after (LOAD).
 */

#if XT_PROF
#define P_TO(p)  prof_to(&pf, p)
/* a part inside the instruction, back to the execution after it */
#define P_IN(part, expr) ({ P_TO(part); __typeof__(expr) v_ = (expr); P_TO(XT_PROF_EXEC); v_; })
#define P_DO(part, stmt) do { P_TO(part); stmt; P_TO(XT_PROF_EXEC); } while (0)
#else
#define P_TO(p)  ((void)0)
#define P_IN(part, expr) (expr)
#define P_DO(part, stmt) do { stmt; } while (0)
#endif

/* The budget here (left) is in the 8088's cycles, as the instructions
 * count them: a 286's run gets more of them (m->cyc * 256 / cscale) and
 * no instruction scales its own. Written back in m->cyc's cycles, the
 * 256ths left over in m->cyc_frac; a call out that takes cycles (the
 * BIOS, a status read) changes m->cyc, and the difference comes back. */
#define SAVE() do {                                                     \
        int64_t t_ = (int64_t)left * m->cscale;                         \
        m->ip = (uint16_t)ip;                                           \
        m->ip0 = (uint16_t)ip0;                                         \
        saved = m->cyc = (int32_t)(t_ >> 8);                            \
        m->cyc_frac = (uint8_t)(t_ & 255);                              \
        m->icount = icount;                                             \
    } while (0)
#define LOAD() do {                                                     \
        ip = m->ip;                                                     \
        if (UNLIKELY(m->cyc != saved))                                  \
            left += (int32_t)(((int64_t)(m->cyc - saved) << 8) / m->cscale); \
    } while (0)
/* a call out, the state written back and read again */
#define OUTCALL(part, stmt) P_DO(part, SAVE(); stmt; LOAD())

/* the code: cp[ip], CS's window or a copy of the next bytes (code_copy) */
#define FETCH8_RAW()  (cp[ip++])
#define FETCH8()      P_IN(XT_PROF_DECODE, FETCH8_RAW())
#define FETCH16_RAW() (ip += 2, (uint16_t)(cp[ip - 2] | cp[ip - 1] << 8))
#define FETCH16()     P_IN(XT_PROF_DECODE, FETCH16_RAW())

/* memory, through the segments' windows */
#undef PUSH
#undef POP
#define RB(s, o)      P_IN(XT_PROF_MEM, rb_s(m, s, o))
#define RW(s, o)      P_IN(XT_PROF_MEM, rw_s(m, s, o))
#define WB(s, o, v)   P_DO(XT_PROF_MEM, wb_s(m, s, o, v))
#define WW(s, o, v)   P_DO(XT_PROF_MEM, ww_s(m, s, o, v))
#define PUSH(v)       P_DO(XT_PROF_MEM, SP -= 2; ww_s(m, XS_SS, SP, (uint16_t)(v)))
#define POP()         P_IN(XT_PROF_MEM, pop16(m))

/* the flags, from the lazy state */
#define COND(c)       P_IN(XT_PROF_FLAGS, cond(m, c))
#define CF_NOW()      P_IN(XT_PROF_FLAGS, cf_now(m))
#define ZF_NOW()      P_IN(XT_PROF_FLAGS, zf_now(m))
#define FLAGS_NOW()   P_IN(XT_PROF_FLAGS, flags_now(m))
#define FSYNC()       P_DO(XT_PROF_FLAGS, flags_sync(m))
#define FLAGS_PUSHED() P_IN(XT_PROF_FLAGS, xt_cpu_flags(m))

#define R8(i)         (*r8p(m, i))

/* ModR/M, decoded in place: an address from the table, no call */
#define MODRM() do {                                                    \
        P_TO(XT_PROF_DECODE);                                           \
        uint8_t b_ = FETCH8_RAW();                                      \
        e.mod = b_ >> 6;                                                \
        e.reg = (b_ >> 3) & 7;                                          \
        e.rm = b_ & 7;                                                  \
        if (e.mod != 3) {                                               \
            uint32_t d_ = EA_TAB[(b_ >> 3 & 0x18) | e.rm];              \
            uint32_t o_ = (uint32_t)m->r.w[d_ & 15] + m->r.w[(d_ >> 4) & 15]; \
            unsigned l_ = (d_ >> 10) & 3;                               \
            if (l_ == 1) o_ += (uint32_t)(int32_t)(int8_t)cp[ip];       \
            else if (l_ == 2) o_ += (uint32_t)(cp[ip] | cp[ip + 1] << 8); \
            ip += l_;                                                   \
            e.off = (uint16_t)o_;                                       \
            e.seg = seg >= 0 ? seg : (int)((d_ >> 8) & 3);              \
            left -= (int32_t)(d_ >> 12);                                \
        }                                                               \
        P_TO(XT_PROF_EXEC);                                             \
    } while (0)

#define GET8()   (e.mod == 3 ? R8(e.rm) : (left -= 4, RB(e.seg, e.off)))
#define GET16()  (e.mod == 3 ? m->r.w[e.rm] : (left -= 8, RW(e.seg, e.off)))
#define PUT8(v)  do { uint8_t v_ = (uint8_t)(v); if (e.mod == 3) R8(e.rm) = v_; else { left -= 4; WB(e.seg, e.off, v_); } } while (0)
#define PUT16(v) do { uint16_t v_ = (uint16_t)(v); if (e.mod == 3) m->r.w[e.rm] = v_; else { left -= 8; WW(e.seg, e.off, v_); } } while (0)

/* the 286's exceptions and the invalid opcodes */
#define FAULT(n)  OUTCALL(XT_PROF_IO, fault(m, n))
#define INVALID() do { if (m->is286) FAULT(6); } while (0)

#define ACCOUNT() do { icount++; } while (0)

static void EXEC_ATTR EXEC_NAME(xt_t *m, bool once)
{
    uint32_t ip = m->ip;                    /* past 0xFFFF only inside one */
    uint32_t ip0 = ip;
    uint32_t icount = m->icount;
    int32_t saved = m->cyc;
    int32_t left = m->cscale == 256 ? saved
                                    : (int32_t)((((int64_t)saved << 8) + m->cyc_frac) / m->cscale);
    const uint8_t *cp;
    uint8_t cbuf[32];
    unsigned rare = once ? 2 : 0;           /* 1: TF, a trap after this one; 2: once */
    int seg, rep;
    uint8_t op;
    ea_t e = { 0, 0, 0, 0, 0 };              /* (set by MODRM before any use) */
#if XT_PROF
    const uint32_t icount0 = icount;
    prof_t pf;
    prof_begin(&pf);
#endif

    if (once) {
        rare |= (FL & XF_TF) != 0;
        goto start;
    }
    if (left <= 0) goto out;
    if (m->no_irq) {
        m->no_irq = false;
        rare |= (FL & XF_TF) != 0;
        goto start;
    }
    goto slow;

    /* TF is looked at where it can have changed: here at the start, after
     * an interrupt, POPF, IRET, the BIOS (slow) */
next:
    P_TO(XT_PROF_LOOP);
    ACCOUNT();
    if (UNLIKELY(rare)) goto next_rare;
    if (LIKELY(left > 0) && LIKELY(!m->irq_ready)) goto start;
    if (left <= 0) goto out;
    goto slow;

next_slow:                                  /* POPF, IRET, HLT, the BIOS */
    P_TO(XT_PROF_LOOP);
    ACCOUNT();
next_rare:
    if (UNLIKELY(rare & 1)) {
        rare &= ~1u;
        OUTCALL(XT_PROF_LOOP, xt_cpu_int(m, 1));
    }
    if (UNLIKELY(rare & 2) || left <= 0) goto out;
slow:
    P_TO(XT_PROF_LOOP);
    if (m->irq_ready && (FL & XF_IF)) {
        int v = xt_pic_ack(m);
        if (v >= 0) {
            OUTCALL(XT_PROF_LOOP, xt_cpu_int(m, (uint8_t)v));
            left -= 61;
        }
    }
    if (m->halted) {
        left = 0;                           /* nothing until the next event */
        goto out;
    }
    rare = (rare & ~1u) | ((FL & XF_TF) != 0);
    goto start;

next_noirq:                                 /* MOV SS, POP SS, STI: one more first */
    P_TO(XT_PROF_LOOP);
    ACCOUNT();
    if (UNLIKELY(rare & 1)) {
        rare &= ~1u;
        OUTCALL(XT_PROF_LOOP, xt_cpu_int(m, 1));
    }
    if (UNLIKELY(rare & 2) || left <= 0) {
        m->no_irq = true;
        goto out;
    }
    rare |= (FL & XF_TF) != 0;

start:
#ifdef XT_TRACE
    {
        uint16_t *t = xt_trace[xt_trace_n++ & 1023];
        t[0] = m->s[XS_CS]; t[1] = ip; t[2] = AX; t[3] = m->r.w[XR_SP]; t[4] = BX; t[5] = DX;
    }
#endif
    P_TO(XT_PROF_DECODE);
    seg = -1;
    rep = 0;
    cp = m->srd[XS_CS];
    if (UNLIKELY(cp == NULL || ip > 0xFFE0)) {
        ip &= 0xFFFF;
        cp = code_copy(m, cbuf, (uint16_t)ip);
    }
    ip0 = ip;
    op = FETCH8_RAW();
dispatch:
    P_TO(XT_PROF_EXEC);
    switch (op) {
    /* the prefixes: the next byte, the same switch */
    case 0x26: seg = XS_ES; goto prefix;
    case 0x2E: seg = XS_CS; goto prefix;
    case 0x36: seg = XS_SS; goto prefix;
    case 0x3E: seg = XS_DS; goto prefix;
    case 0xF0: goto prefix;
    case 0xF2: rep = 2; goto prefix;
    case 0xF3: rep = 1; goto prefix;
    prefix:
        left -= 2;
        P_TO(XT_PROF_DECODE);
        if (UNLIKELY(ip - ip0 >= 16)) {     /* a long run of them: the code again */
            ip &= 0xFFFF;
            cp = code_copy(m, cbuf, (uint16_t)ip);
        }
        op = FETCH8_RAW();
        goto dispatch;

    /* the ALU: 00-3F but the prefixes and the BCD; the operation known in
     * each case (A), the ALU's switch gone */
#define ALU_EB_GB(A) { MODRM(); uint8_t r_ = alu8(m, A, GET8(), R8(e.reg)); if (A != 7) PUT8(r_); left -= 3; break; }
#define ALU_EW_GW(A) { MODRM(); uint16_t r_ = alu16(m, A, GET16(), m->r.w[e.reg]); if (A != 7) PUT16(r_); left -= 3; break; }
#define ALU_GB_EB(A) { MODRM(); uint8_t s_ = GET8(); uint8_t r_ = alu8(m, A, R8(e.reg), s_); if (A != 7) R8(e.reg) = r_; left -= 3; break; }
#define ALU_GW_EW(A) { MODRM(); uint16_t s_ = GET16(); uint16_t r_ = alu16(m, A, m->r.w[e.reg], s_); if (A != 7) m->r.w[e.reg] = r_; left -= 3; break; }
#define ALU_AL_IB(A) { uint8_t s_ = FETCH8(); uint8_t r_ = alu8(m, A, AL, s_); if (A != 7) AL = r_; left -= 4; break; }
#define ALU_AX_IW(A) { uint16_t s_ = FETCH16(); uint16_t r_ = alu16(m, A, AX, s_); if (A != 7) AX = r_; left -= 4; break; }
    case 0x00: ALU_EB_GB(0)
    case 0x01: ALU_EW_GW(0)
    case 0x02: ALU_GB_EB(0)
    case 0x03: ALU_GW_EW(0)
    case 0x04: ALU_AL_IB(0)
    case 0x05: ALU_AX_IW(0)
    case 0x08: ALU_EB_GB(1)
    case 0x09: ALU_EW_GW(1)
    case 0x0A: ALU_GB_EB(1)
    case 0x0B: ALU_GW_EW(1)
    case 0x0C: ALU_AL_IB(1)
    case 0x0D: ALU_AX_IW(1)
    case 0x10: ALU_EB_GB(2)
    case 0x11: ALU_EW_GW(2)
    case 0x12: ALU_GB_EB(2)
    case 0x13: ALU_GW_EW(2)
    case 0x14: ALU_AL_IB(2)
    case 0x15: ALU_AX_IW(2)
    case 0x18: ALU_EB_GB(3)
    case 0x19: ALU_EW_GW(3)
    case 0x1A: ALU_GB_EB(3)
    case 0x1B: ALU_GW_EW(3)
    case 0x1C: ALU_AL_IB(3)
    case 0x1D: ALU_AX_IW(3)
    case 0x20: ALU_EB_GB(4)
    case 0x21: ALU_EW_GW(4)
    case 0x22: ALU_GB_EB(4)
    case 0x23: ALU_GW_EW(4)
    case 0x24: ALU_AL_IB(4)
    case 0x25: ALU_AX_IW(4)
    case 0x28: ALU_EB_GB(5)
    case 0x29: ALU_EW_GW(5)
    case 0x2A: ALU_GB_EB(5)
    case 0x2B: ALU_GW_EW(5)
    case 0x2C: ALU_AL_IB(5)
    case 0x2D: ALU_AX_IW(5)
    case 0x30: ALU_EB_GB(6)
    case 0x31: ALU_EW_GW(6)
    case 0x32: ALU_GB_EB(6)
    case 0x33: ALU_GW_EW(6)
    case 0x34: ALU_AL_IB(6)
    case 0x35: ALU_AX_IW(6)
    case 0x38: ALU_EB_GB(7)
    case 0x39: ALU_EW_GW(7)
    case 0x3A: ALU_GB_EB(7)
    case 0x3B: ALU_GW_EW(7)
    case 0x3C: ALU_AL_IB(7)
    case 0x3D: ALU_AX_IW(7)
#undef ALU_EB_GB
#undef ALU_EW_GW
#undef ALU_GB_EB
#undef ALU_GW_EW
#undef ALU_AL_IB
#undef ALU_AX_IW

    case 0x06: case 0x0E: case 0x16: case 0x1E:
        PUSH(m->s[op >> 3]);
        left -= 14;
        break;
    case 0x07: case 0x1F: {
        uint16_t v = POP();
        xt_cpu_setseg(m, op >> 3, v);
        left -= 12;
        break;
    }
    case 0x17: {
        uint16_t v = POP();
        xt_cpu_setseg(m, XS_SS, v);
        left -= 12;
        goto next_noirq;
    }
    case 0x0F:
        if (!m->is286) {
            uint16_t v = POP();
            xt_cpu_setseg(m, XS_CS, v);             /* POP CS, the 8086's */
            left -= 12;
            break;
        }
        {
            uint8_t o2 = FETCH8();
            if (o2 == 0x01) {
                MODRM();
                if (e.reg == 4) PUT16(0xFFF0);                      /* SMSW */
                else if (e.reg == 6) (void)GET16();                 /* LMSW: real mode stays */
                else FAULT(6);
            } else if (o2 == 0x05 || o2 == 0x06) {
                /* LOADALL, CLTS: nothing to do in real mode */
            } else {
                FAULT(6);
            }
            left -= 3;
        }
        break;

    case 0x27: {                                    /* DAA */
        FSYNC();
        uint8_t al = AL;
        bool cf = FL & XF_CF, af = FL & XF_AF;
        bool ncf = false, naf = false;
        if ((al & 0x0F) > 9 || af) {
            AL = (uint8_t)(AL + 6);
            naf = true;
        }
        if (al > (af ? 0x9F : 0x99) || cf) {
            AL = (uint8_t)(AL + 0x60);
            ncf = true;
        }
        FL = (uint16_t)((FL & ~(XF_CF | XF_AF | XF_OF)) | (ncf ? XF_CF : 0) | (naf ? XF_AF : 0) |
                        ((~al & AL & 0x80) ? XF_OF : 0));
        szp8(m, AL);
        left -= 4;
        break;
    }
    case 0x2F: {                                    /* DAS */
        FSYNC();
        uint8_t al = AL;
        bool cf = FL & XF_CF, af = FL & XF_AF;
        bool ncf = false, naf = false;
        if ((al & 0x0F) > 9 || af) {
            AL = (uint8_t)(AL - 6);
            naf = true;
        }
        if (al > (af ? 0x9F : 0x99) || cf) {
            AL = (uint8_t)(AL - 0x60);
            ncf = true;
        }
        FL = (uint16_t)((FL & ~(XF_CF | XF_AF | XF_OF)) | (ncf ? XF_CF : 0) | (naf ? XF_AF : 0) |
                        ((al & ~AL & 0x80) ? XF_OF : 0));
        szp8(m, AL);
        left -= 4;
        break;
    }
    case 0x37: case 0x3F: {                         /* AAA, AAS */
        FSYNC();
        bool adj = (AL & 0x0F) > 9 || (FL & XF_AF);
        uint8_t al = AL;
        if (adj) {
            if (op == 0x37) {
                if (m->is286) AX = (uint16_t)(AX + 0x106);
                else {
                    AL = (uint8_t)(AL + 6);
                    AH = (uint8_t)(AH + 1);
                }
            } else {
                if (m->is286) AX = (uint16_t)(AX - 6), AH = (uint8_t)(AH - 1);
                else {
                    AL = (uint8_t)(AL - 6);
                    AH = (uint8_t)(AH - 1);
                }
            }
        }
        szp8(m, AL);
        FL = (uint16_t)((FL & ~(XF_CF | XF_AF | XF_OF)) | (adj ? XF_CF | XF_AF : 0));
        if (op == 0x37 && adj && al >= 0x7A && al <= 0x7F) FL |= XF_OF;
        if (op == 0x3F && adj && al >= 0x80 && al <= 0x85) FL |= XF_OF;
        AL &= 0x0F;
        left -= 8;
        break;
    }

    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: {
        uint16_t *r = &m->r.w[op & 7];
        unsigned cf = CF_NOW();
        *r = inc16(m, *r, false, cf);
        left -= 2;
        break;
    }
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: {
        uint16_t *r = &m->r.w[op & 7];
        unsigned cf = CF_NOW();
        *r = inc16(m, *r, true, cf);
        left -= 2;
        break;
    }
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57:
        PUSH(m->r.w[op & 7]);
        left -= 15;
        break;
    case 0x54:
        if (m->is286) PUSH(SP);
        else {
            SP -= 2;
            WW(XS_SS, SP, SP);
        }
        left -= 15;
        break;
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
        uint16_t v = POP();
        m->r.w[op & 7] = v;
        left -= 12;
        break;
    }

    case 0x60:
        if (!m->is286) goto jcc;
        {
            uint16_t sp = SP;
            PUSH(AX); PUSH(CX); PUSH(DX); PUSH(BX); PUSH(sp); PUSH(BP); PUSH(SI); PUSH(DI);
            left -= 36;
        }
        break;
    case 0x61:
        if (!m->is286) goto jcc;
        DI = POP(); SI = POP(); BP = POP(); (void)POP(); BX = POP(); DX = POP(); CX = POP(); AX = POP();
        left -= 51;
        break;
    case 0x62:
        if (!m->is286) goto jcc;
        MODRM();
        if (e.mod == 3) {
            FAULT(6);
            break;
        }
        {
            int16_t v = (int16_t)m->r.w[e.reg];
            int16_t lo = (int16_t)RW(e.seg, e.off), hi = (int16_t)RW(e.seg, (uint16_t)(e.off + 2));
            if (v < lo || v > hi) FAULT(5);
            left -= 33;
        }
        break;
    case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:
        if (!m->is286) goto jcc;
        FAULT(6);
        break;
    case 0x68:
        if (!m->is286) goto jcc;
        {
            uint16_t v = FETCH16();
            PUSH(v);
        }
        left -= 10;
        break;
    case 0x6A:
        if (!m->is286) goto jcc;
        {
            uint16_t v = (uint16_t)(int8_t)FETCH8();
            PUSH(v);
        }
        left -= 10;
        break;
    case 0x69: case 0x6B:
        if (!m->is286) goto jcc;
        {
            MODRM();
            int32_t a = (int16_t)GET16();
            int32_t b = op == 0x69 ? (int16_t)FETCH16() : (int8_t)FETCH8();
            int32_t r = a * b;
            FSYNC();
            m->r.w[e.reg] = (uint16_t)r;
            bool ov = r != (int16_t)r;
            FL = (uint16_t)((FL & ~(XF_CF | XF_OF)) | (ov ? XF_CF | XF_OF : 0));
            left -= 80;
        }
        break;
    case 0x6C: case 0x6D: case 0x6E: case 0x6F:
        if (!m->is286) goto jcc;
        OUTCALL(XT_PROF_IO, left -= strop(m, op, seg, rep ? 1 : 0));
        break;

    /* the conditional jumps, each its condition known */
#define JCC(C) {                                                        \
        int8_t d_ = (int8_t)FETCH8();                                   \
        if (COND(C)) {                                                  \
            ip = (uint16_t)(ip + d_);                                   \
            left -= 16;                                                  \
        } else {                                                        \
            left -= 4;                                                   \
        }                                                               \
        break;                                                          \
    }
    case 0x70: JCC(0)
    case 0x71: JCC(1)
    case 0x72: JCC(2)
    case 0x73: JCC(3)
    case 0x74: JCC(4)
    case 0x75: JCC(5)
    case 0x76: JCC(6)
    case 0x77: JCC(7)
    case 0x78: JCC(8)
    case 0x79: JCC(9)
    case 0x7A: JCC(10)
    case 0x7B: JCC(11)
    case 0x7C: JCC(12)
    case 0x7D: JCC(13)
    case 0x7E: JCC(14)
    case 0x7F: JCC(15)
#undef JCC
    jcc: {                                          /* the 8086's 60-6F */
        int8_t d = (int8_t)FETCH8();
        if (COND(op & 15)) {
            ip = (uint16_t)(ip + d);
            left -= 16;
        } else {
            left -= 4;
        }
        break;
    }

    case 0x80: case 0x82: {
        MODRM();
        uint8_t v = GET8();
        uint8_t r = alu8(m, e.reg, v, FETCH8());
        if (e.reg != 7) PUT8(r);
        left -= 4;
        break;
    }
    case 0x81: case 0x83: {
        MODRM();
        uint16_t v = GET16();
        uint16_t imm = op == 0x81 ? FETCH16() : (uint16_t)(int8_t)FETCH8();
        uint16_t r = alu16(m, e.reg, v, imm);
        if (e.reg != 7) PUT16(r);
        left -= 4;
        break;
    }
    case 0x84:
        MODRM();
        logic8(m, (uint8_t)(GET8() & R8(e.reg)));
        left -= 3;
        break;
    case 0x85:
        MODRM();
        logic16(m, (uint16_t)(GET16() & m->r.w[e.reg]));
        left -= 3;
        break;
    case 0x86: {
        MODRM();
        uint8_t v = GET8();
        PUT8(R8(e.reg));
        R8(e.reg) = v;
        left -= 4;
        break;
    }
    case 0x87: {
        MODRM();
        uint16_t v = GET16();
        PUT16(m->r.w[e.reg]);
        m->r.w[e.reg] = v;
        left -= 4;
        break;
    }
    case 0x88:
        MODRM();
        PUT8(R8(e.reg));
        left -= 2;
        break;
    case 0x89:
        MODRM();
        PUT16(m->r.w[e.reg]);
        left -= 2;
        break;
    case 0x8A: {
        MODRM();
        uint8_t v = GET8();
        R8(e.reg) = v;
        left -= 2;
        break;
    }
    case 0x8B: {
        MODRM();
        uint16_t v = GET16();
        m->r.w[e.reg] = v;
        left -= 2;
        break;
    }
    case 0x8C:
        MODRM();
        if (m->is286 && e.reg > 3) {
            FAULT(6);
            break;
        }
        PUT16(m->s[e.reg & 3]);
        left -= 2;
        break;
    case 0x8D:
        MODRM();
        if (e.mod == 3) {
            INVALID();
            break;
        }
        m->r.w[e.reg] = e.off;
        left -= 2;
        break;
    case 0x8E: {
        MODRM();
        int s = e.reg & 3;
        if (m->is286 && (e.reg > 3 || s == XS_CS)) {
            FAULT(6);
            break;
        }
        uint16_t v = GET16();
        xt_cpu_setseg(m, s, v);
        left -= 2;
        if (s == XS_SS) {
            goto next_noirq;
        }
        break;
    }
    case 0x8F: {
        MODRM();
        uint16_t v = POP();
        PUT16(v);
        left -= 12;
        break;
    }

    case 0x90:
        left -= 3;
        break;
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
        uint16_t t = AX;
        AX = m->r.w[op & 7];
        m->r.w[op & 7] = t;
        left -= 3;
        break;
    }
    case 0x98: AX = (uint16_t)(int8_t)AL; left -= 2; break;
    case 0x99: DX = (AX & 0x8000) ? 0xFFFF : 0; left -= 5; break;
    case 0x9A: {
        uint16_t nip = FETCH16(), ncs = FETCH16();
        PUSH(m->s[XS_CS]);
        PUSH((uint16_t)ip);
        xt_cpu_setseg(m, XS_CS, ncs);
        ip = nip;
        left -= 36;
        break;
    }
    case 0x9B: left -= 3; break;
    case 0x9C: {
        uint16_t f = FLAGS_PUSHED();
        PUSH(f);
        left -= 14;
        break;
    }
    case 0x9D: {
        uint16_t f = POP();
        set_flags(m, f);
        left -= 12;
        goto next_slow;
    }
    case 0x9E: FSYNC(); FL = (uint16_t)((FL & 0xFF00) | (AH & 0xD5)); left -= 4; break;
    case 0x9F: FSYNC(); AH = (uint8_t)((FL & 0xD5) | 0x02); left -= 4; break;

    case 0xA0: { uint16_t o = FETCH16(); AL = RB(seg < 0 ? XS_DS : seg, o); left -= 14; break; }
    case 0xA1: { uint16_t o = FETCH16(); AX = RW(seg < 0 ? XS_DS : seg, o); left -= 18; break; }
    case 0xA2: { uint16_t o = FETCH16(); WB(seg < 0 ? XS_DS : seg, o, AL); left -= 14; break; }
    case 0xA3: { uint16_t o = FETCH16(); WW(seg < 0 ? XS_DS : seg, o, AX); left -= 18; break; }
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
        OUTCALL(XT_PROF_MEM, left -= strop(m, op, seg, rep));
        break;
    case 0xA8: { uint8_t v = FETCH8(); logic8(m, (uint8_t)(AL & v)); left -= 4; break; }
    case 0xA9: { uint16_t v = FETCH16(); logic16(m, (uint16_t)(AX & v)); left -= 4; break; }

    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: {
        uint8_t v = FETCH8();
        R8(op & 7) = v;
        left -= 4;
        break;
    }
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: {
        uint16_t v = FETCH16();
        m->r.w[op & 7] = v;
        left -= 4;
        break;
    }

    case 0xC0: case 0xC1:
        if (!m->is286) {
            op = (uint8_t)(op + 2);                 /* the 8086's aliases of C2/C3 */
            goto ret_near;
        }
        MODRM();
        if (op == 0xC0) {
            uint8_t v = GET8();
            int n = FETCH8() & 31;
            left -= 4 * n;
            PUT8(shift(m, e.reg, v, n, false));
        } else {
            uint16_t v = GET16();
            int n = FETCH8() & 31;
            left -= 4 * n;
            PUT16(shift(m, e.reg, v, n, true));
        }
        left -= 5;
        break;
    case 0xC2: case 0xC3:
    ret_near: {
        uint16_t n = op == 0xC2 ? FETCH16() : 0;
        ip = POP();
        SP = (uint16_t)(SP + n);
        left -= 20;
        break;
    }
    case 0xC4: case 0xC5:
        MODRM();
        if (e.mod == 3) {
            INVALID();
            break;
        }
        {
            uint16_t v = RW(e.seg, e.off), s = RW(e.seg, (uint16_t)(e.off + 2));
            m->r.w[e.reg] = v;
            xt_cpu_setseg(m, op == 0xC4 ? XS_ES : XS_DS, s);
        }
        left -= 24;
        break;
    case 0xC6:
        MODRM();
        PUT8(FETCH8());
        left -= 4;
        break;
    case 0xC7:
        MODRM();
        PUT16(FETCH16());
        left -= 4;
        break;
    case 0xC8:
        if (!m->is286) {
            op = 0xCA;
            goto ret_far;
        }
        {
            uint16_t size = FETCH16();
            uint8_t level = FETCH8() & 31;
            PUSH(BP);
            uint16_t frame = SP;
            for (int i = 1; i < level; i++) {
                BP -= 2;
                uint16_t v = RW(XS_SS, BP);
                PUSH(v);
            }
            if (level) PUSH(frame);
            BP = frame;
            SP = (uint16_t)(SP - size);
            left -= 15 + 4 * level;
        }
        break;
    case 0xC9:
        if (!m->is286) {
            op = 0xCB;
            goto ret_far;
        }
        SP = BP;
        BP = POP();
        left -= 8;
        break;
    case 0xCA: case 0xCB:
    ret_far: {
        uint16_t n = op == 0xCA ? FETCH16() : 0;
        ip = POP();
        uint16_t s = POP();
        xt_cpu_setseg(m, XS_CS, s);
        SP = (uint16_t)(SP + n);
        left -= 32;
        break;
    }
    case 0xCC: OUTCALL(XT_PROF_IO, xt_cpu_int(m, 3)); left -= 72; break;
    case 0xCD: { uint8_t n = FETCH8(); OUTCALL(XT_PROF_IO, xt_cpu_int(m, n)); left -= 71; break; }
    case 0xCE:
        if (FLAGS_NOW() & XF_OF) {
            OUTCALL(XT_PROF_IO, xt_cpu_int(m, 4));
            left -= 73;
        } else {
            left -= 4;
        }
        break;
    case 0xCF: {
        ip = POP();
        uint16_t s = POP();
        xt_cpu_setseg(m, XS_CS, s);
        uint16_t f = POP();
        set_flags(m, f);
        left -= 44;
        goto next_slow;
    }

    case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
        MODRM();
        int n = (op & 2) ? CL : 1;
        if (m->is286) n &= 31;
        left -= 4 * n;
        if (op & 1) {
            uint16_t v = GET16();
            PUT16(n == 1 && e.reg >= 4 && e.reg != 6 ? shift1(m, e.reg, v, 0x8000) : shift(m, e.reg, v, n, true));
        } else {
            uint8_t v = GET8();
            PUT8(n == 1 && e.reg >= 4 && e.reg != 6 ? shift1(m, e.reg, v, 0x80) : shift(m, e.reg, v, n, false));
        }
        left -= 2;
        break;
    }
    case 0xD4: {                                    /* AAM */
        uint8_t b = FETCH8();
        if (!b) {
            FAULT(0);
            break;
        }
        FSYNC();
        uint8_t al = AL;
        AH = (uint8_t)(al / b);
        AL = (uint8_t)(al % b);
        szp8(m, AL);
        FL &= (uint16_t)~(XF_CF | XF_OF | XF_AF);
        left -= 83;
        break;
    }
    case 0xD5: {                                    /* AAD: an ADD of AL and AH*b */
        uint8_t b = FETCH8();
        uint8_t t = (uint8_t)(AH * b);
        AL = add8(m, AL, t, 0);
        AH = 0;
        left -= 60;
        break;
    }
    case 0xD6: AL = CF_NOW() ? 0xFF : 0; left -= 3; break;   /* SALC */
    case 0xD7: AL = RB(seg < 0 ? XS_DS : seg, (uint16_t)(BX + AL)); left -= 11; break;
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
        MODRM();                                    /* no coprocessor: nothing happens */
        left -= 2;
        break;

    case 0xE0: case 0xE1: {
        int8_t d = (int8_t)FETCH8();
        CX--;
        bool z = ZF_NOW();
        if (CX && (op == 0xE1) == z) {
            ip = (uint16_t)(ip + d);
            left -= 17;
        } else {
            left -= 5;
        }
        break;
    }
    case 0xE2: {
        int8_t d = (int8_t)FETCH8();
        if (--CX) {
            ip = (uint16_t)(ip + d);
            left -= 17;
        } else {
            left -= 5;
        }
        break;
    }
    case 0xE3: {
        int8_t d = (int8_t)FETCH8();
        if (!CX) {
            ip = (uint16_t)(ip + d);
            left -= 18;
        } else {
            left -= 6;
        }
        break;
    }
    case 0xE4: { uint8_t p = FETCH8(); OUTCALL(XT_PROF_IO, AL = xt_in(m, p)); left -= 10; break; }
    case 0xE5: {
        uint8_t p = FETCH8();
        OUTCALL(XT_PROF_IO, AL = xt_in(m, p); AH = xt_in(m, (uint8_t)(p + 1)));
        left -= 14;
        break;
    }
    case 0xE6: { uint8_t p = FETCH8(); OUTCALL(XT_PROF_IO, xt_out(m, p, AL)); left -= 10; break; }
    case 0xE7: {
        uint8_t p = FETCH8();
        OUTCALL(XT_PROF_IO, xt_out(m, p, AL); xt_out(m, (uint8_t)(p + 1), AH));
        left -= 14;
        break;
    }
    case 0xE8: {
        uint16_t d = FETCH16();
        PUSH((uint16_t)ip);
        ip = (uint16_t)(ip + d);
        left -= 23;
        break;
    }
    case 0xE9: { uint16_t d = FETCH16(); ip = (uint16_t)(ip + d); left -= 15; break; }
    case 0xEA: {
        uint16_t nip = FETCH16(), ncs = FETCH16();
        xt_cpu_setseg(m, XS_CS, ncs);
        ip = nip;
        left -= 15;
        break;
    }
    case 0xEB: { int8_t d = (int8_t)FETCH8(); ip = (uint16_t)(ip + d); left -= 15; break; }
    case 0xEC: OUTCALL(XT_PROF_IO, AL = xt_in(m, DX)); left -= 8; break;
    case 0xED: OUTCALL(XT_PROF_IO, AL = xt_in(m, DX); AH = xt_in(m, (uint16_t)(DX + 1))); left -= 12; break;
    case 0xEE: OUTCALL(XT_PROF_IO, xt_out(m, DX, AL)); left -= 8; break;
    case 0xEF: OUTCALL(XT_PROF_IO, xt_out(m, DX, AL); xt_out(m, (uint16_t)(DX + 1), AH)); left -= 12; break;

    case 0xF1:                                      /* the BIOS, from the ROM */
        if (m->s[XS_CS] != 0xF000) {
            goto prefix;                            /* elsewhere a LOCK, as on an 8088 */
        }
        {
            uint8_t id = FETCH8();
            m->hle_count[id]++;
            OUTCALL(XT_PROF_IO, xt_bios_hle(m, id));
            left -= 30;
        }
        goto next_slow;
    case 0xF4:
        m->halted = true;
        left -= 2;
        goto next_slow;
    case 0xF5: FSYNC(); FL ^= XF_CF; left -= 2; break;
    case 0xF6: case 0xF7: {
        MODRM();
        bool w = op & 1;
        switch (e.reg) {
        case 0: case 1:
            if (w) {
                uint16_t v = GET16();
                logic16(m, (uint16_t)(v & FETCH16()));
            } else {
                uint8_t v = GET8();
                logic8(m, (uint8_t)(v & FETCH8()));
            }
            left -= 5;
            break;
        case 2:
            if (w) PUT16(~GET16());
            else PUT8(~GET8());
            left -= 3;
            break;
        case 3:
            if (w) PUT16(sub16(m, 0, GET16(), 0));
            else PUT8(sub8(m, 0, GET8(), 0));
            left -= 3;
            break;
        case 4: case 5: {
            bool sign = e.reg == 5;
            bool ov;
            FSYNC();
            if (w) {
                uint16_t v = GET16();
                uint32_t r;
                if (sign) r = (uint32_t)((int32_t)(int16_t)AX * (int16_t)v);
                else r = (uint32_t)AX * v;
                AX = (uint16_t)r;
                DX = (uint16_t)(r >> 16);
                ov = sign ? (int32_t)r != (int16_t)r : (r >> 16) != 0;
                left -= sign ? 134 : 118;
            } else {
                uint8_t v = GET8();
                if (sign) AX = (uint16_t)((int16_t)(int8_t)AL * (int8_t)v);
                else AX = (uint16_t)(AL * v);
                ov = sign ? (int16_t)AX != (int8_t)AL : AH != 0;
                left -= sign ? 80 : 70;
            }
            FL = (uint16_t)((FL & ~(XF_CF | XF_OF)) | (ov ? XF_CF | XF_OF : 0));
            if (!m->is286) {
                /* the 8088 leaves ZF, SF, PF from the high half */
                if (w) szp16(m, DX);
                else szp8(m, AH);
                FL &= (uint16_t)~XF_ZF;
            }
            break;
        }
        default: {
            bool sign = e.reg == 7;
            bool ok;
            if (w) {
                ok = div16(m, GET16(), sign);
                left -= sign ? 174 : 152;
            } else {
                ok = div8(m, GET8(), sign);
                left -= sign ? 112 : 85;
            }
            if (!ok) FAULT(0);
            break;
        }
        }
        break;
    }
    case 0xF8: FSYNC(); FL &= (uint16_t)~XF_CF; left -= 2; break;
    case 0xF9: FSYNC(); FL |= XF_CF; left -= 2; break;
    case 0xFA: FL &= (uint16_t)~XF_IF; left -= 2; break;
    case 0xFB:
        FL |= XF_IF;
        left -= 2;
        goto next_noirq;
    case 0xFC: FL &= (uint16_t)~XF_DF; left -= 2; break;
    case 0xFD: FL |= XF_DF; left -= 2; break;
    case 0xFE: {
        MODRM();
        if (e.reg <= 1) {
            uint8_t v = GET8();
            unsigned cf = CF_NOW();
            PUT8(inc8(m, v, e.reg == 1, cf));
        } else {
            INVALID();
            break;
        }
        left -= 3;
        break;
    }
    case 0xFF: {
        MODRM();
        switch (e.reg) {
        case 0: case 1: {
            uint16_t v = GET16();
            unsigned cf = CF_NOW();
            PUT16(inc16(m, v, e.reg == 1, cf));
            left -= 3;
            break;
        }
        case 2: {
            uint16_t t = GET16();
            PUSH((uint16_t)ip);
            ip = t;
            left -= 21;
            break;
        }
        case 3: {
            if (e.mod == 3) {
                INVALID();
                break;
            }
            uint16_t nip = RW(e.seg, e.off), ncs = RW(e.seg, (uint16_t)(e.off + 2));
            PUSH(m->s[XS_CS]);
            PUSH((uint16_t)ip);
            xt_cpu_setseg(m, XS_CS, ncs);
            ip = nip;
            left -= 53;
            break;
        }
        case 4:
            ip = GET16();
            left -= 11;
            break;
        case 5: {
            if (e.mod == 3) {
                INVALID();
                break;
            }
            uint16_t nip = RW(e.seg, e.off), ncs = RW(e.seg, (uint16_t)(e.off + 2));
            xt_cpu_setseg(m, XS_CS, ncs);
            ip = nip;
            left -= 24;
            break;
        }
        default: {
            if (e.reg == 7 && m->is286) {
                FAULT(6);
                break;
            }
            if (e.mod == 3 && e.rm == XR_SP && !m->is286) {
                SP -= 2;
                WW(XS_SS, SP, SP);
            } else {
                uint16_t v = GET16();
                PUSH(v);
            }
            left -= 16;
            break;
        }
        }
        break;
    }
    default:                                        /* all 256 are cases above */
        __builtin_unreachable();
    }
    goto next;

out:
    P_TO(XT_PROF_LOOP);
    SAVE();
#if XT_PROF
    prof_end(&pf, icount - icount0);
#endif
}

#undef P_TO
#undef P_IN
#undef P_DO
#undef SAVE
#undef LOAD
#undef OUTCALL
#undef FETCH8_RAW
#undef FETCH8
#undef FETCH16
#undef FETCH16_RAW
#undef RB
#undef RW
#undef WB
#undef WW
#undef PUSH
#undef POP
#undef COND
#undef CF_NOW
#undef ZF_NOW
#undef FLAGS_NOW
#undef FSYNC
#undef FLAGS_PUSHED
#undef R8
#undef MODRM
#undef GET8
#undef GET16
#undef PUT8
#undef PUT16
#undef FAULT
#undef INVALID
#undef ACCOUNT
