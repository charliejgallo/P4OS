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
/* the opcodes' profile: an instruction's time, start to start, to its opcode */
#define P_OPSTART() prof_op(&pf)
#define P_OP()   (pf.op = op)
/* a part inside the instruction, back to the execution after it */
#define P_IN(part, expr) ({ P_TO(part); __typeof__(expr) v_ = (expr); P_TO(XT_PROF_EXEC); v_; })
#define P_DO(part, stmt) do { P_TO(part); stmt; P_TO(XT_PROF_EXEC); } while (0)
#else
#define P_TO(p)  ((void)0)
#define P_OPSTART() ((void)0)
#define P_OP()   ((void)0)
#define P_IN(part, expr) (expr)
#define P_DO(part, stmt) do { stmt; } while (0)
#endif

/* The budget here (left) is in the 8088's cycles, as the instructions
 * count them: a 286's run gets more of them (m->cyc * 256 / cscale) and
 * no instruction scales its own. Written back in m->cyc's cycles, the
 * 256ths left over in m->cyc_frac; a call out that takes cycles (the
 * BIOS, a status read) changes m->cyc, and the difference comes back. */
#define SAVE() do {                                                     \
        int64_t t_ = (int64_t)(left + bias) * m->cscale;                \
        m->ip = (uint16_t)ip;                                           \
        m->ip0 = ip0;                                                   \
        saved = m->cyc = (int32_t)(t_ >> 8);                            \
        m->cyc_frac = (uint8_t)(t_ & 255);                              \
        m->icount = icount;                                             \
    } while (0)
#define LOAD() do {                                                     \
        ip = m->ip;                                                     \
        lim = 0;                    /* CS, its window: maybe others */  \
        if (m->irq_ready) DUE(4);                                       \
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
/* The window's one compare, or the slow way; that one may leave a
 * protected-mode fault waiting (a limit, the rights): then the
 * instruction stops there, undone, and the fault is delivered from its
 * start (pm_pending). Real mode never has one. */
#define PMCHK() do { if (UNLIKELY(m->pmfault)) goto pm_pending; } while (0)
#define RB(s, o) P_IN(XT_PROF_MEM, ({                                   \
        int rbs_ = (s);                                                 \
        uint32_t rbo_ = (o);                                            \
        uint8_t rbv_;                                                   \
        if (LIKELY(rbo_ < m->srlimb[rbs_])) rbv_ = m->srd[rbs_][rbo_];  \
        else { rbv_ = rb_slow(m, rbs_, rbo_); PMCHK(); }                \
        rbv_; }))
#define RW(s, o) P_IN(XT_PROF_MEM, ({                                   \
        int rws_ = (s);                                                 \
        uint32_t rwo_ = (o), rwv_;                                      \
        if (LIKELY(rwo_ < m->srlim[rws_])) {                            \
            const uint8_t *rwp_ = m->srd[rws_];                         \
            rwv_ = (uint32_t)rwp_[rwo_] | (uint32_t)rwp_[rwo_ + 1] << 8; \
        } else { rwv_ = rw_slow(m, rws_, rwo_); PMCHK(); }              \
        rwv_; }))
#define WB(s, o, v) P_DO(XT_PROF_MEM, {                                 \
        int wbs_ = (s);                                                 \
        uint32_t wbo_ = (o);                                            \
        uint8_t wbv_ = (uint8_t)(v);                                    \
        if (LIKELY(wbo_ < m->swlimb[wbs_])) m->swr[wbs_][wbo_] = wbv_;  \
        else { wb_slow(m, wbs_, wbo_, wbv_); PMCHK(); } })
#define WW(s, o, v) P_DO(XT_PROF_MEM, {                                 \
        int wws_ = (s);                                                 \
        uint32_t wwo_ = (o);                                            \
        uint16_t wwv_ = (uint16_t)(v);                                  \
        if (LIKELY(wwo_ < m->swlim[wws_])) {                            \
            uint8_t *wwp_ = m->swr[wws_];                               \
            wwp_[wwo_] = (uint8_t)wwv_;                                 \
            wwp_[wwo_ + 1] = (uint8_t)(wwv_ >> 8);                      \
        } else { ww_slow(m, wws_, wwo_, wwv_); PMCHK(); } })
/* the stack: SP moves once the write is done (a fault leaves it) */
#define PUSH(v) do {                                                    \
        uint16_t puv_ = (uint16_t)(v), pus_ = (uint16_t)(SP - 2);       \
        WW(XS_SS, pus_, puv_);                                          \
        SP = pus_;                                                      \
    } while (0)
#define POP() ({ uint16_t pov_ = (uint16_t)RW(XS_SS, SP); SP = (uint16_t)(SP + 2); pov_; })
/* the top of the stack, SP not moved yet */
#define PEEK(n) ((uint16_t)RW(XS_SS, (uint16_t)(SP + (n))))

/* the flags, from the lazy state */
#define COND(c)       P_IN(XT_PROF_FLAGS, cond(m, c))
#define CF_NOW()      P_IN(XT_PROF_FLAGS, cf_now(m))
#define ZF_NOW()      P_IN(XT_PROF_FLAGS, zf_now(m))
#define FLAGS_NOW()   P_IN(XT_PROF_FLAGS, flags_now(m))
#define FSYNC()       P_DO(XT_PROF_FLAGS, flags_sync(m))
#define FLAGS_PUSHED() P_IN(XT_PROF_FLAGS, xt_cpu_flags(m))

#define R8(i)         (*r8p(m, i))

/* the prefixes: the segment given (-1 none), DS or it, REP */
#define SEGOVR        ((int)(pfx & 7) - 1)
#define DSEG          ((pfx & 7) ? (int)(pfx & 7) - 1 : XS_DS)
#define REP           (pfx >> 3)

/* ModR/M, decoded in place: MODRM_F the fields, MODRM_EA a memory form's
 * address (from the table, or [disp16] straight), MODRM both. The busiest
 * cases split themselves on the form after MODRM_F, each way its own code. */
#define MODRM_F() do {                                                  \
        P_TO(XT_PROF_DECODE);                                           \
        e_b = FETCH8_RAW();                                             \
        e_mod = e_b >> 6;                                               \
        e_reg = (e_b >> 3) & 7;                                         \
        e_rm = e_b & 7;                                                 \
    } while (0)

#define MODRM_EA() do {                                                 \
        if ((e_b & 0xC7) == 0x06) {         /* [disp16]: no registers */\
            e_off = (uint32_t)(cp[ip] | cp[ip + 1] << 8);               \
            ip += 2;                                                    \
            e_seg = (pfx & 7) ? (int)(pfx & 7) - 1 : XS_DS;             \
            left -= 6;                                                  \
        } else {                                                        \
            uint32_t d_ = EA_TAB[(e_b >> 3 & 0x18) | e_rm];             \
            uint32_t o_ = (uint32_t)m->r.w[d_ & 15] + m->r.w[(d_ >> 4) & 15]; \
            unsigned l_ = (d_ >> 10) & 3;                               \
            if (l_ == 1) o_ += (uint32_t)(int32_t)(int8_t)cp[ip];       \
            else if (l_ == 2) o_ += (uint32_t)(cp[ip] | cp[ip + 1] << 8); \
            ip += l_;                                                   \
            e_off = o_ & 0xFFFF;                                        \
            e_seg = (pfx & 7) ? (int)(pfx & 7) - 1 : (int)((d_ >> 8) & 3); \
            left -= (int32_t)(d_ >> 12);                                \
        }                                                               \
        P_TO(XT_PROF_EXEC);                                             \
    } while (0)

#define MODRM() do {                                                    \
        MODRM_F();                                                      \
        if (LIKELY(e_mod == 3)) P_TO(XT_PROF_EXEC);                     \
        else MODRM_EA();                                                \
    } while (0)

#define GET8()   (e_mod == 3 ? R8(e_rm) : (left -= 4, RB(e_seg, e_off)))
#define GET16()  (e_mod == 3 ? m->r.w[e_rm] : (left -= 8, RW(e_seg, e_off)))
#define PUT8(v)  do { uint8_t v_ = (uint8_t)(v); if (e_mod == 3) R8(e_rm) = v_; else { left -= 4; WB(e_seg, e_off, v_); } } while (0)
#define PUT16(v) do { uint16_t v_ = (uint16_t)(v); if (e_mod == 3) m->r.w[e_rm] = v_; else { left -= 8; WW(e_seg, e_off, v_); } } while (0)

/* the 286's exceptions and the invalid opcodes */
#define PMFAULT(v, e) do { xt_pm_raise(m, v, e); goto pm_pending; } while (0)
#define FAULT(n) do {                                                   \
        if (UNLIKELY(m->pm)) PMFAULT(n, 0);                             \
        OUTCALL(XT_PROF_IO, fault(m, n));                               \
    } while (0)
/* a call into xt_pm.c: its fault, if any, waits; the instruction stops */
#define PMCALL(stmt) do { OUTCALL(XT_PROF_IO, stmt); PMCHK(); } while (0)
/* the same, lighter, for what only moves CS:IP, the stack and the
 * segments (far jumps, calls, returns, INT n): IP handed over, no budget
 * written back; CS's window again; an IRQ looked at if IF may have come */
#define PMCALL_IP(stmt) P_DO(XT_PROF_IO, {                              \
        m->ip = (uint16_t)ip;                                           \
        stmt;                                                           \
        ip = m->ip;                                                     \
        lim = 0;                                                        \
        if (m->irq_ready) DUE(4);                                       \
        PMCHK(); })
/* a segment register: real mode at once; protected mode, its descriptor */
#define LOADSEG(sr, v) do {                                             \
        int lss_ = (sr);                                                \
        uint16_t lsv_ = (uint16_t)(v);                                  \
        if (UNLIKELY(m->pm)) {                                          \
            xt_pm_load_seg(m, lss_, lsv_);  /* its fault, if any, waits */ \
            PMCHK();                                                    \
        }                                                               \
        else xt_cpu_setseg(m, lss_, lsv_);                              \
    } while (0)
/* protected mode: what CPL > IOPL may not do */
#define IOPL_CHECK() do { if (UNLIKELY(m->pm) && m->cpl > ((FL >> 12) & 3)) PMFAULT(13, 0); } while (0)
#define CPL0_CHECK() do { if (UNLIKELY(m->pm) && m->cpl) PMFAULT(13, 0); } while (0)
#define INVALID() do { if (m->is286) FAULT(6); } while (0)

#ifdef XT_IPPROF                            /* xthost: every 1024th instruction's CS:IP */
extern void xt_ipprof(xt_t *m, uint32_t ip);
#define ACCOUNT() do { if (!(++icount & 1023)) xt_ipprof(m, ip0); } while (0)
#else
#define ACCOUNT() do { icount++; } while (0)
#endif

/* Something to look at after this instruction (rare's bits): the budget
 * is moved aside (bias) and left made 0, so that the one check between
 * instructions, left <= 0, catches it too; next_rare puts it back. */
#define DUE(bits) do { rare |= (bits); bias += left; left = 0; } while (0)

/* The end of an instruction, the next one's start and its jump: each case
 * its own copy (threaded), so the jump to the next case is predicted from
 * this one, and no jump back to a shared "next". The rest: next_rare. */
#ifdef XT_TRACE
#define NEXT() goto next
#else
#define NEXT() do {                                                     \
        P_TO(XT_PROF_LOOP);                                             \
        ACCOUNT();                                                      \
        /* the common way falls through to the jump; the rare ones are   \
         * plain jumps after it, each from a block of its own (the empty \
         * asm: GCC would fold the block into the branch, which then     \
         * can't reach: a conditional branch reaches 4 KB, the loop is   \
         * 60, and it becomes a branch over a jump, taken every time) */ \
        if (LIKELY(left > 0)) {                                         \
            P_OPSTART();                                                \
            P_TO(XT_PROF_DECODE);                                       \
            pfx = 0;                                                    \
            if (LIKELY(ip < lim)) {                                     \
                ip0 = ip;                                               \
                op = FETCH8_RAW();                                      \
                P_OP();                                                 \
                P_TO(XT_PROF_EXEC);                                     \
                goto *T[op];                                            \
            }                                                           \
            STUB();                                                     \
            goto refill;                                                \
        }                                                               \
        STUB();                                                         \
        goto next_rare;                                                 \
    } while (0)
#define STUB() __asm__ volatile("")
#endif

/* CS changed: the code's pointer again */
#define SETCS(v) do { xt_cpu_setseg(m, XS_CS, v); lim = 0; } while (0)

static void EXEC_ATTR EXEC_NAME(xt_t *m, bool once)
{
    uint32_t ip = m->ip;                    /* past 0xFFFF only inside one */
    uint32_t icount = m->icount;
    int32_t saved = m->cyc;
    int32_t left = m->cscale == 256 ? saved
                                    : (int32_t)((((int64_t)saved << 8) + m->cyc_frac) / m->cscale);
    /* the code: cp[ip] while ip < lim; lim 0 when CS or its window may
     * have changed, or cp is a copy (code_copy) good for one instruction */
    const uint8_t *cp = NULL;
    uint32_t lim = 0;
    uint32_t ip0 = ip;                      /* the instruction's start: in a register (with
                                             * a store an instruction instead the board
                                             * ran 4% slower) */
    uint8_t cbuf[32];
    /* 1: TF, a trap after this one; 2: once; 4: an interrupt may be due */
    unsigned rare = 0;
    int32_t bias = 0;                       /* the budget moved aside by DUE */
    /* the prefixes, one register: the segment's + 1 in bits 0-2 (0 none),
     * REP's 1 (REPE) or 2 (REPNE) in bits 3-4 */
    unsigned pfx;
    uint8_t op;
    /* the ModR/M: its fields and the address (set by MODRM before any use) */
    unsigned e_mod = 0, e_reg = 0, e_rm = 0, e_b = 0;
    int e_seg = 0;
    uint32_t e_off = 0;                     /* 16 bits, kept in 32 */
    static const void *const T[256] = {
        &&op_00, &&op_01, &&op_02, &&op_03, &&op_04, &&op_05, &&op_06, &&op_07,
        &&op_08, &&op_09, &&op_0A, &&op_0B, &&op_0C, &&op_0D, &&op_0E, &&op_0F,
        &&op_10, &&op_11, &&op_12, &&op_13, &&op_14, &&op_15, &&op_16, &&op_17,
        &&op_18, &&op_19, &&op_1A, &&op_1B, &&op_1C, &&op_1D, &&op_1E, &&op_1F,
        &&op_20, &&op_21, &&op_22, &&op_23, &&op_24, &&op_25, &&op_26, &&op_27,
        &&op_28, &&op_29, &&op_2A, &&op_2B, &&op_2C, &&op_2D, &&op_2E, &&op_2F,
        &&op_30, &&op_31, &&op_32, &&op_33, &&op_34, &&op_35, &&op_36, &&op_37,
        &&op_38, &&op_39, &&op_3A, &&op_3B, &&op_3C, &&op_3D, &&op_3E, &&op_3F,
        &&op_40, &&op_41, &&op_42, &&op_43, &&op_44, &&op_45, &&op_46, &&op_47,
        &&op_48, &&op_49, &&op_4A, &&op_4B, &&op_4C, &&op_4D, &&op_4E, &&op_4F,
        &&op_50, &&op_51, &&op_52, &&op_53, &&op_54, &&op_55, &&op_56, &&op_57,
        &&op_58, &&op_59, &&op_5A, &&op_5B, &&op_5C, &&op_5D, &&op_5E, &&op_5F,
        &&op_60, &&op_61, &&op_62, &&op_63, &&op_64, &&op_65, &&op_66, &&op_67,
        &&op_68, &&op_69, &&op_6A, &&op_6B, &&op_6C, &&op_6D, &&op_6E, &&op_6F,
        &&op_70, &&op_71, &&op_72, &&op_73, &&op_74, &&op_75, &&op_76, &&op_77,
        &&op_78, &&op_79, &&op_7A, &&op_7B, &&op_7C, &&op_7D, &&op_7E, &&op_7F,
        &&op_80, &&op_81, &&op_82, &&op_83, &&op_84, &&op_85, &&op_86, &&op_87,
        &&op_88, &&op_89, &&op_8A, &&op_8B, &&op_8C, &&op_8D, &&op_8E, &&op_8F,
        &&op_90, &&op_91, &&op_92, &&op_93, &&op_94, &&op_95, &&op_96, &&op_97,
        &&op_98, &&op_99, &&op_9A, &&op_9B, &&op_9C, &&op_9D, &&op_9E, &&op_9F,
        &&op_A0, &&op_A1, &&op_A2, &&op_A3, &&op_A4, &&op_A5, &&op_A6, &&op_A7,
        &&op_A8, &&op_A9, &&op_AA, &&op_AB, &&op_AC, &&op_AD, &&op_AE, &&op_AF,
        &&op_B0, &&op_B1, &&op_B2, &&op_B3, &&op_B4, &&op_B5, &&op_B6, &&op_B7,
        &&op_B8, &&op_B9, &&op_BA, &&op_BB, &&op_BC, &&op_BD, &&op_BE, &&op_BF,
        &&op_C0, &&op_C1, &&op_C2, &&op_C3, &&op_C4, &&op_C5, &&op_C6, &&op_C7,
        &&op_C8, &&op_C9, &&op_CA, &&op_CB, &&op_CC, &&op_CD, &&op_CE, &&op_CF,
        &&op_D0, &&op_D1, &&op_D2, &&op_D3, &&op_D4, &&op_D5, &&op_D6, &&op_D7,
        &&op_D8, &&op_D9, &&op_DA, &&op_DB, &&op_DC, &&op_DD, &&op_DE, &&op_DF,
        &&op_E0, &&op_E1, &&op_E2, &&op_E3, &&op_E4, &&op_E5, &&op_E6, &&op_E7,
        &&op_E8, &&op_E9, &&op_EA, &&op_EB, &&op_EC, &&op_ED, &&op_EE, &&op_EF,
        &&op_F0, &&op_F1, &&op_F2, &&op_F3, &&op_F4, &&op_F5, &&op_F6, &&op_F7,
        &&op_F8, &&op_F9, &&op_FA, &&op_FB, &&op_FC, &&op_FD, &&op_FE, &&op_FF,
    };
#if XT_PROF
    const uint32_t icount0 = icount;
    prof_t pf;
    prof_begin(&pf);
#endif

    if (once) {
        DUE(2 | ((FL & XF_TF) != 0));
        goto start;
    }
    if (left <= 0) goto out;
    if (m->no_irq) {
        m->no_irq = false;
        if (FL & XF_TF) DUE(1);
        if (m->irq_ready) DUE(4);
        goto start;
    }
    goto slow;

    /* Between two instructions: the count and the budget. The rest only
     * when something is due (rare): the PIC's request changes only in a
     * call out (LOAD) and IF only by STI, POPF, IRET; TF is looked at
     * there too, and after an interrupt. */
next:
    P_TO(XT_PROF_LOOP);
    ACCOUNT();
    if (LIKELY(left > 0)) goto start;
    goto next_rare;

next_slow:                                  /* POPF, IRET, HLT, the BIOS */
    P_TO(XT_PROF_LOOP);
    ACCOUNT();
    rare |= 4;
next_rare:
    left += bias;                           /* the budget back */
    bias = 0;
    if (UNLIKELY(rare & 1)) {
        rare &= ~1u;
        ip0 = ip;                           /* a fault delivering it: from here */
        OUTCALL(XT_PROF_LOOP, xt_cpu_int(m, 1));
        PMCHK();
    }
    if (UNLIKELY(rare & 2) || left <= 0) goto out;
    if (!(rare & 4)) goto start;
slow:
    P_TO(XT_PROF_LOOP);
    rare &= ~4u;
    if (m->irq_ready && (FL & XF_IF)) {
        int v = xt_pic_ack(m);
        if (v >= 0) {
            ip0 = ip;
            OUTCALL(XT_PROF_LOOP, xt_cpu_int(m, (uint8_t)v));
            m->idle_woke = true;
            PMCHK();
            left -= 61;
        }
    }
    if (m->halted) {
        left = 0;                           /* nothing until the next event */
        goto out;
    }
    rare &= ~1u;
    if (FL & XF_TF) DUE(1);
    goto start;

next_noirq:                                 /* MOV SS, POP SS, STI: one more first */
    P_TO(XT_PROF_LOOP);
    ACCOUNT();
    left += bias;
    bias = 0;
    if (UNLIKELY(rare & 1)) {
        rare &= ~1u;
        ip0 = ip;
        OUTCALL(XT_PROF_LOOP, xt_cpu_int(m, 1));
        PMCHK();
    }
    if (UNLIKELY(rare & 2) || left <= 0) {
        m->no_irq = true;
        goto out;
    }
    if (FL & XF_TF) DUE(1);
    if (m->irq_ready) DUE(4);               /* after the next one */

start:
#ifdef XT_TRACE
    {
        uint16_t *t = xt_trace[xt_trace_n++ & 1023];
        t[0] = m->s[XS_CS]; t[1] = ip; t[2] = AX; t[3] = m->r.w[XR_SP]; t[4] = BX; t[5] = DX;
    }
#endif
    P_OPSTART();
    P_TO(XT_PROF_DECODE);
    pfx = 0;
    if (LIKELY(ip < lim)) goto fetch;
refill:                                     /* CS's window, or a copy */
    if (UNLIKELY(m->pm) && ip > m->slimit[XS_CS]) {     /* past CS's limit: #GP(0) */
        ip0 = ip;
        PMFAULT(13, 0);
    }
    cp = m->cwin;
    if (LIKELY(cp != NULL) && ip < m->cwlim) {
        lim = m->cwlim;
    } else {
        ip &= 0xFFFF;
        cp = code_copy(m, cbuf, (uint16_t)ip);
        lim = 0;
    }
fetch:
    ip0 = ip;
    op = FETCH8_RAW();
dispatch:
    P_OP();
    P_TO(XT_PROF_EXEC);
    goto *T[op];
    /* The cases, entered by T: the switch is only their frame (a break
     * still leaves it, for the next instruction at "next"). */
    switch (op) {
    /* the prefixes: the next byte, the same switch */
    case 0x26: op_26: pfx = (pfx & ~7u) | (XS_ES + 1); goto prefix;
    case 0x2E: op_2E: pfx = (pfx & ~7u) | (XS_CS + 1); goto prefix;
    case 0x36: op_36: pfx = (pfx & ~7u) | (XS_SS + 1); goto prefix;
    case 0x3E: op_3E: pfx = (pfx & ~7u) | (XS_DS + 1); goto prefix;
    case 0xF0: op_F0: goto prefix;
    case 0xF2: op_F2: pfx = (pfx & 7u) | 2 << 3; goto prefix;
    case 0xF3: op_F3: pfx = (pfx & 7u) | 1 << 3; goto prefix;
    prefix:
        left -= 2;
        P_TO(XT_PROF_DECODE);
        if (UNLIKELY(ip - ip0 >= 16)) {     /* a long run of them: the code again */
            ip &= 0xFFFF;
            cp = code_copy(m, cbuf, (uint16_t)ip);
            lim = 0;
        }
        op = FETCH8_RAW();
        goto dispatch;

    /* the ALU: 00-3F but the prefixes and the BCD; the operation known in
     * each case (A), the ALU's switch gone; ADC and SBB, rarer, by the
     * shared way to the next */
#define ALU_NEXT(A) do { if ((A) == 2 || (A) == 3) goto next; NEXT(); } while (0)
/* the four ModR/M forms, the register way and the memory way apart */
#define ALU_EB_GB(A) {                                                  \
        MODRM_F();                                                      \
        if (e_mod == 3) {                                               \
            P_TO(XT_PROF_EXEC);                                         \
            uint8_t r_ = alu8(m, A, R8(e_rm), R8(e_reg));               \
            if (A != 7) R8(e_rm) = r_;                                  \
            left -= 3;                                                  \
            ALU_NEXT(A);                                                \
        }                                                               \
        MODRM_EA();                                                     \
        uint8_t r_ = alu8(m, A, RB(e_seg, e_off), R8(e_reg));           \
        if (A != 7) WB(e_seg, e_off, r_);                               \
        left -= (A != 7) ? 11 : 7;                                      \
        ALU_NEXT(A);                                                    \
    }
#define ALU_EW_GW(A) {                                                  \
        MODRM_F();                                                      \
        if (e_mod == 3) {                                               \
            P_TO(XT_PROF_EXEC);                                         \
            uint16_t r_ = alu16(m, A, m->r.w[e_rm], m->r.w[e_reg]);     \
            if (A != 7) m->r.w[e_rm] = r_;                              \
            left -= 3;                                                  \
            ALU_NEXT(A);                                                \
        }                                                               \
        MODRM_EA();                                                     \
        uint16_t r_ = alu16(m, A, RW(e_seg, e_off), m->r.w[e_reg]);     \
        if (A != 7) WW(e_seg, e_off, r_);                               \
        left -= (A != 7) ? 19 : 11;                                     \
        ALU_NEXT(A);                                                    \
    }
#define ALU_GB_EB(A) {                                                  \
        MODRM_F();                                                      \
        if (e_mod == 3) {                                               \
            P_TO(XT_PROF_EXEC);                                         \
            uint8_t r_ = alu8(m, A, R8(e_reg), R8(e_rm));               \
            if (A != 7) R8(e_reg) = r_;                                 \
            left -= 3;                                                  \
            ALU_NEXT(A);                                                \
        }                                                               \
        MODRM_EA();                                                     \
        uint8_t s_ = RB(e_seg, e_off);                                  \
        uint8_t r_ = alu8(m, A, R8(e_reg), s_);                         \
        if (A != 7) R8(e_reg) = r_;                                     \
        left -= 7;                                                      \
        ALU_NEXT(A);                                                    \
    }
#define ALU_GW_EW(A) {                                                  \
        MODRM_F();                                                      \
        if (e_mod == 3) {                                               \
            P_TO(XT_PROF_EXEC);                                         \
            uint16_t r_ = alu16(m, A, m->r.w[e_reg], m->r.w[e_rm]);     \
            if (A != 7) m->r.w[e_reg] = r_;                             \
            left -= 3;                                                  \
            ALU_NEXT(A);                                                \
        }                                                               \
        MODRM_EA();                                                     \
        uint16_t s_ = RW(e_seg, e_off);                                 \
        uint16_t r_ = alu16(m, A, m->r.w[e_reg], s_);                   \
        if (A != 7) m->r.w[e_reg] = r_;                                 \
        left -= 11;                                                     \
        ALU_NEXT(A);                                                    \
    }
#define ALU_AL_IB(A) { uint8_t s_ = FETCH8(); uint8_t r_ = alu8(m, A, AL, s_); if (A != 7) AL = r_; left -= 4; ALU_NEXT(A); }
#define ALU_AX_IW(A) { uint16_t s_ = FETCH16(); uint16_t r_ = alu16(m, A, AX, s_); if (A != 7) AX = r_; left -= 4; ALU_NEXT(A); }
    case 0x00: op_00: ALU_EB_GB(0)
    case 0x01: op_01: ALU_EW_GW(0)
    case 0x02: op_02: ALU_GB_EB(0)
    case 0x03: op_03: ALU_GW_EW(0)
    case 0x04: op_04: ALU_AL_IB(0)
    case 0x05: op_05: ALU_AX_IW(0)
    case 0x08: op_08: ALU_EB_GB(1)
    case 0x09: op_09: ALU_EW_GW(1)
    case 0x0A: op_0A: ALU_GB_EB(1)
    case 0x0B: op_0B: ALU_GW_EW(1)
    case 0x0C: op_0C: ALU_AL_IB(1)
    case 0x0D: op_0D: ALU_AX_IW(1)
    case 0x10: op_10: ALU_EB_GB(2)
    case 0x11: op_11: ALU_EW_GW(2)
    case 0x12: op_12: ALU_GB_EB(2)
    case 0x13: op_13: ALU_GW_EW(2)
    case 0x14: op_14: ALU_AL_IB(2)
    case 0x15: op_15: ALU_AX_IW(2)
    case 0x18: op_18: ALU_EB_GB(3)
    case 0x19: op_19: ALU_EW_GW(3)
    case 0x1A: op_1A: ALU_GB_EB(3)
    case 0x1B: op_1B: ALU_GW_EW(3)
    case 0x1C: op_1C: ALU_AL_IB(3)
    case 0x1D: op_1D: ALU_AX_IW(3)
    case 0x20: op_20: ALU_EB_GB(4)
    case 0x21: op_21: ALU_EW_GW(4)
    case 0x22: op_22: ALU_GB_EB(4)
    case 0x23: op_23: ALU_GW_EW(4)
    case 0x24: op_24: ALU_AL_IB(4)
    case 0x25: op_25: ALU_AX_IW(4)
    case 0x28: op_28: ALU_EB_GB(5)
    case 0x29: op_29: ALU_EW_GW(5)
    case 0x2A: op_2A: ALU_GB_EB(5)
    case 0x2B: op_2B: ALU_GW_EW(5)
    case 0x2C: op_2C: ALU_AL_IB(5)
    case 0x2D: op_2D: ALU_AX_IW(5)
    case 0x30: op_30: ALU_EB_GB(6)
    case 0x31: op_31: ALU_EW_GW(6)
    case 0x32: op_32: ALU_GB_EB(6)
    case 0x33: op_33: ALU_GW_EW(6)
    case 0x34: op_34: ALU_AL_IB(6)
    case 0x35: op_35: ALU_AX_IW(6)
    case 0x38: op_38: ALU_EB_GB(7)
    case 0x39: op_39: ALU_EW_GW(7)
    case 0x3A: op_3A: ALU_GB_EB(7)
    case 0x3B: op_3B: ALU_GW_EW(7)
    case 0x3C: op_3C: ALU_AL_IB(7)
    case 0x3D: op_3D: ALU_AX_IW(7)
#undef ALU_EB_GB
#undef ALU_EW_GW
#undef ALU_GB_EB
#undef ALU_GW_EW
#undef ALU_AL_IB
#undef ALU_AX_IW
#undef ALU_NEXT

    case 0x06: op_06: case 0x0E: op_0E: case 0x16: op_16: case 0x1E: op_1E:
        PUSH(m->s[op >> 3]);
        left -= 14;
        NEXT();
    case 0x07: op_07: case 0x1F: op_1F: {
        uint16_t v = PEEK(0);
        LOADSEG(op >> 3, v);
        SP = (uint16_t)(SP + 2);
        left -= 12;
        NEXT();
    }
    case 0x17: op_17: {
        uint16_t v = PEEK(0);
        LOADSEG(XS_SS, v);
        SP = (uint16_t)(SP + 2);
        left -= 12;
        goto next_noirq;
    }
    case 0x0F: op_0F:
        if (!m->is286) {
            uint16_t v = POP();
            SETCS(v);             /* POP CS, the 8086's */
            left -= 12;
            break;
        }
        {
            /* the 286's own: protected mode's system instructions */
            uint8_t o2 = FETCH8();
            switch (o2) {
            case 0x00:                              /* SLDT STR LLDT LTR VERR VERW */
                if (!m->pm) {
                    FAULT(6);
                    break;
                }
                MODRM();
                switch (e_reg) {
                case 0: PUT16(m->ldt_sel); break;
                case 1: PUT16(m->tr_sel); break;
                case 2: { uint16_t v = GET16(); CPL0_CHECK(); PMCALL(xt_pm_lldt(m, v)); break; }
                case 3: { uint16_t v = GET16(); CPL0_CHECK(); PMCALL(xt_pm_ltr(m, v)); break; }
                case 4: case 5: {
                    uint16_t v = GET16(), o;
                    bool z = xt_pm_probe(m, v, e_reg == 4 ? 2 : 3, &o);
                    FSYNC();
                    FL = (uint16_t)((FL & ~XF_ZF) | (z ? XF_ZF : 0));
                    break;
                }
                default: FAULT(6);
                }
                left -= 15;
                break;
            case 0x01:                              /* SGDT SIDT LGDT LIDT SMSW LMSW */
                MODRM();
                if (e_reg <= 3) {
                    if (e_mod == 3) {
                        FAULT(6);
                        break;
                    }
                    uint32_t *bp = e_reg & 1 ? &m->idt_base : &m->gdt_base;
                    uint16_t *lp = e_reg & 1 ? &m->idt_limit : &m->gdt_limit;
                    if (e_reg <= 1) {               /* the 286 stores FFh as the top byte */
                        WW(e_seg, e_off, *lp);
                        WW(e_seg, (uint16_t)(e_off + 2), (uint16_t)*bp);
                        WW(e_seg, (uint16_t)(e_off + 4), (uint16_t)(0xFF00 | (*bp >> 16)));
                    } else {
                        CPL0_CHECK();
                        uint16_t l = (uint16_t)RW(e_seg, e_off), b0 = (uint16_t)RW(e_seg, (uint16_t)(e_off + 2));
                        uint8_t b2 = RB(e_seg, (uint16_t)(e_off + 4));
                        *lp = l;
                        *bp = b0 | (uint32_t)b2 << 16;
                    }
                } else if (e_reg == 4) {
                    PUT16(0xFFF0 | m->msw);
                } else if (e_reg == 6) {            /* LMSW: PE may be set, not cleared */
                    uint16_t v = GET16();
                    CPL0_CHECK();
                    bool was = m->pm;
                    m->msw = (uint16_t)((m->msw & XMSW_PE) | (v & 0x0F));
                    if (!was && (m->msw & XMSW_PE)) {
                        m->pm = true;
                        m->cpl = 0;
                        xt_cpu_remap(m);            /* the windows by the rights now */
                        lim = 0;
                    }
                } else {
                    FAULT(6);
                }
                left -= 11;
                break;
            case 0x02: case 0x03: {                 /* LAR, LSL */
                if (!m->pm) {
                    FAULT(6);
                    break;
                }
                MODRM();
                uint16_t v = GET16(), o = 0;
                bool z = xt_pm_probe(m, v, o2 == 0x02 ? 0 : 1, &o);
                if (z) m->r.w[e_reg] = o;
                FSYNC();
                FL = (uint16_t)((FL & ~XF_ZF) | (z ? XF_ZF : 0));
                left -= 16;
                break;
            }
            case 0x05:                              /* LOADALL */
                CPL0_CHECK();
                OUTCALL(XT_PROF_IO, xt_pm_loadall(m));
                lim = 0;
                left -= 195;
                break;
            case 0x06:                              /* CLTS */
                CPL0_CHECK();
                m->msw &= (uint16_t)~XMSW_TS;
                left -= 2;
                break;
            default:
                FAULT(6);
            }
        }
        goto next_slow;

    case 0x27: op_27: {                                    /* DAA */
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
    case 0x2F: op_2F: {                                    /* DAS */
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
    case 0x37: op_37: case 0x3F: op_3F: {                         /* AAA, AAS */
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

    case 0x40: op_40: case 0x41: op_41: case 0x42: op_42: case 0x43: op_43: case 0x44: op_44: case 0x45: op_45: case 0x46: op_46: case 0x47: op_47: {
        uint16_t *r = &m->r.w[op & 7];
        unsigned cf = CF_NOW();
        *r = inc16(m, *r, false, cf);
        left -= 2;
        NEXT();
    }
    case 0x48: op_48: case 0x49: op_49: case 0x4A: op_4A: case 0x4B: op_4B: case 0x4C: op_4C: case 0x4D: op_4D: case 0x4E: op_4E: case 0x4F: op_4F: {
        uint16_t *r = &m->r.w[op & 7];
        unsigned cf = CF_NOW();
        *r = inc16(m, *r, true, cf);
        left -= 2;
        NEXT();
    }
    case 0x50: op_50: case 0x51: op_51: case 0x52: op_52: case 0x53: op_53: case 0x55: op_55: case 0x56: op_56: case 0x57: op_57:
        PUSH(m->r.w[op & 7]);
        left -= 15;
        NEXT();
    case 0x54: op_54:
        if (m->is286) PUSH(SP);
        else {
            SP -= 2;
            WW(XS_SS, SP, SP);
        }
        left -= 15;
        NEXT();
    case 0x58: op_58: case 0x59: op_59: case 0x5A: op_5A: case 0x5B: op_5B: case 0x5C: op_5C: case 0x5D: op_5D: case 0x5E: op_5E: case 0x5F: op_5F: {
        uint16_t v = POP();
        m->r.w[op & 7] = v;
        left -= 12;
        NEXT();
    }

    case 0x60: op_60:
        if (!m->is286) goto jcc;
        {
            uint16_t sp = SP;
            PUSH(AX); PUSH(CX); PUSH(DX); PUSH(BX); PUSH(sp); PUSH(BP); PUSH(SI); PUSH(DI);
            left -= 36;
        }
        break;
    case 0x61: op_61:
        if (!m->is286) goto jcc;
        DI = POP(); SI = POP(); BP = POP(); (void)POP(); BX = POP(); DX = POP(); CX = POP(); AX = POP();
        left -= 51;
        break;
    case 0x62: op_62:
        if (!m->is286) goto jcc;
        MODRM();
        if (e_mod == 3) {
            FAULT(6);
            break;
        }
        {
            int16_t v = (int16_t)m->r.w[e_reg];
            int16_t lo = (int16_t)RW(e_seg, e_off), hi = (int16_t)RW(e_seg, (uint16_t)(e_off + 2));
            if (v < lo || v > hi) FAULT(5);
            left -= 33;
        }
        break;
    case 0x63: op_63:
        if (!m->is286) goto jcc;
        if (!m->pm) {
            FAULT(6);
            break;
        }
        {                                           /* ARPL: the selector's RPL raised to the register's */
            MODRM();
            uint16_t d = GET16(), r = m->r.w[e_reg];
            bool z = (d & 3) < (r & 3);
            if (z) PUT16((d & ~3) | (r & 3));
            FSYNC();
            FL = (uint16_t)((FL & ~XF_ZF) | (z ? XF_ZF : 0));
            left -= 10;
        }
        break;
    case 0x64: op_64: case 0x65: op_65: case 0x66: op_66: case 0x67: op_67:
        if (!m->is286) goto jcc;
        FAULT(6);
        break;
    case 0x68: op_68:
        if (!m->is286) goto jcc;
        {
            uint16_t v = FETCH16();
            PUSH(v);
        }
        left -= 10;
        break;
    case 0x6A: op_6A:
        if (!m->is286) goto jcc;
        {
            uint16_t v = (uint16_t)(int8_t)FETCH8();
            PUSH(v);
        }
        left -= 10;
        break;
    case 0x69: op_69: case 0x6B: op_6B:
        if (!m->is286) goto jcc;
        {
            MODRM();
            int32_t a = (int16_t)GET16();
            int32_t b = op == 0x69 ? (int16_t)FETCH16() : (int8_t)FETCH8();
            int32_t r = a * b;
            FSYNC();
            m->r.w[e_reg] = (uint16_t)r;
            bool ov = r != (int16_t)r;
            FL = (uint16_t)((FL & ~(XF_CF | XF_OF)) | (ov ? XF_CF | XF_OF : 0));
            left -= 80;
        }
        break;
    case 0x6C: op_6C: case 0x6D: op_6D: case 0x6E: op_6E: case 0x6F: op_6F:
        if (!m->is286) goto jcc;
        IOPL_CHECK();
        OUTCALL(XT_PROF_IO, left -= strop(m, op, SEGOVR, REP ? 1 : 0));
        PMCHK();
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
        break;                                                         \
    }
    case 0x70: op_70: JCC(0)
    case 0x71: op_71: JCC(1)
    case 0x72: op_72: JCC(2)
    case 0x73: op_73: JCC(3)
    case 0x74: op_74: JCC(4)
    case 0x75: op_75: JCC(5)
    case 0x76: op_76: JCC(6)
    case 0x77: op_77: JCC(7)
    case 0x78: op_78: JCC(8)
    case 0x79: op_79: JCC(9)
    case 0x7A: op_7A: JCC(10)
    case 0x7B: op_7B: JCC(11)
    case 0x7C: op_7C: JCC(12)
    case 0x7D: op_7D: JCC(13)
    case 0x7E: op_7E: JCC(14)
    case 0x7F: op_7F: JCC(15)
#undef JCC
    jcc: {                                          /* the 8086's 60-6F */
        int8_t d = (int8_t)FETCH8();
        if (COND(op & 15)) {
            ip = (uint16_t)(ip + d);
            left -= 16;
        } else {
            left -= 4;
        }
        NEXT();
    }

    case 0x80: op_80: case 0x82: op_82: {
        MODRM();
        uint8_t v = GET8();
        uint8_t r = alu8(m, e_reg, v, FETCH8());
        if (e_reg != 7) PUT8(r);
        left -= 4;
        NEXT();
    }
    case 0x81: op_81: case 0x83: op_83: {
        MODRM();
        uint16_t v = GET16();
        uint16_t imm = op == 0x81 ? FETCH16() : (uint16_t)(int8_t)FETCH8();
        uint16_t r = alu16(m, e_reg, v, imm);
        if (e_reg != 7) PUT16(r);
        left -= 4;
        NEXT();
    }
    case 0x84: op_84:
        MODRM();
        logic8(m, (uint8_t)(GET8() & R8(e_reg)));
        left -= 3;
        NEXT();
    case 0x85: op_85:
        MODRM();
        logic16(m, (uint16_t)(GET16() & m->r.w[e_reg]));
        left -= 3;
        NEXT();
    case 0x86: op_86: {
        MODRM();
        uint8_t v = GET8();
        PUT8(R8(e_reg));
        R8(e_reg) = v;
        left -= 4;
        NEXT();
    }
    case 0x87: op_87: {
        MODRM();
        uint16_t v = GET16();
        PUT16(m->r.w[e_reg]);
        m->r.w[e_reg] = v;
        left -= 4;
        NEXT();
    }
    /* MOV: the register way and the memory way apart */
    case 0x88: op_88:
        MODRM_F();
        if (e_mod == 3) {
            P_TO(XT_PROF_EXEC);
            R8(e_rm) = R8(e_reg);
            left -= 2;
            NEXT();
        }
        MODRM_EA();
        WB(e_seg, e_off, R8(e_reg));
        left -= 6;
        NEXT();
    case 0x89: op_89:
        MODRM_F();
        if (e_mod == 3) {
            P_TO(XT_PROF_EXEC);
            m->r.w[e_rm] = m->r.w[e_reg];
            left -= 2;
            NEXT();
        }
        MODRM_EA();
        WW(e_seg, e_off, m->r.w[e_reg]);
        left -= 10;
        NEXT();
    case 0x8A: op_8A:
        MODRM_F();
        if (e_mod == 3) {
            P_TO(XT_PROF_EXEC);
            R8(e_reg) = R8(e_rm);
            left -= 2;
            NEXT();
        }
        MODRM_EA();
        R8(e_reg) = RB(e_seg, e_off);
        left -= 6;
        NEXT();
    case 0x8B: op_8B:
        MODRM_F();
        if (e_mod == 3) {
            P_TO(XT_PROF_EXEC);
            m->r.w[e_reg] = m->r.w[e_rm];
            left -= 2;
            NEXT();
        }
        MODRM_EA();
        m->r.w[e_reg] = RW(e_seg, e_off);
        left -= 10;
        NEXT();
    case 0x8C: op_8C:
        MODRM();
        if (m->is286 && e_reg > 3) {
            FAULT(6);
            break;
        }
        PUT16(m->s[e_reg & 3]);
        left -= 2;
        break;
    case 0x8D: op_8D:
        MODRM();
        if (e_mod == 3) {
            INVALID();
            break;
        }
        m->r.w[e_reg] = e_off;
        left -= 2;
        NEXT();
    case 0x8E: op_8E: {
        MODRM();
        int s = e_reg & 3;
        if (m->is286 && (e_reg > 3 || s == XS_CS)) {
            FAULT(6);
            break;
        }
        uint16_t v = GET16();
        LOADSEG(s, v);
        if (s == XS_CS) lim = 0;                    /* MOV CS, the 8086's */
        left -= 2;
        if (s == XS_SS) {
            goto next_noirq;
        }
        NEXT();
    }
    case 0x8F: op_8F: {
        MODRM();
        uint16_t v = POP();
        PUT16(v);
        left -= 12;
        break;
    }

    case 0x90: op_90:
        left -= 3;
        NEXT();
    case 0x91: op_91: case 0x92: op_92: case 0x93: op_93: case 0x94: op_94: case 0x95: op_95: case 0x96: op_96: case 0x97: op_97: {
        uint16_t t = AX;
        AX = m->r.w[op & 7];
        m->r.w[op & 7] = t;
        left -= 3;
        break;
    }
    case 0x98: op_98: AX = (uint16_t)(int8_t)AL; left -= 2; break;
    case 0x99: op_99: DX = (AX & 0x8000) ? 0xFFFF : 0; left -= 5; break;
    case 0x9A: op_9A: {
        uint16_t nip = FETCH16(), ncs = FETCH16();
        if (UNLIKELY(m->pm)) {
            PMCALL_IP(xt_pm_far(m, ncs, nip, true));
            left -= 41;
            break;
        }
        PUSH(m->s[XS_CS]);
        PUSH((uint16_t)ip);
        SETCS(ncs);
        ip = nip;
        left -= 36;
        break;
    }
    case 0x9B: op_9B:                               /* WAIT: TS with MP, #NM */
        if ((m->msw & (XMSW_MP | XMSW_TS)) == (XMSW_MP | XMSW_TS)) FAULT(7);
        left -= 3;
        break;
    case 0x9C: op_9C: {
        uint16_t f = FLAGS_PUSHED();
        PUSH(f);
        left -= 14;
        NEXT();
    }
    case 0x9D: op_9D: {
        uint16_t f = POP();
        if (UNLIKELY(m->pm)) xt_pm_popf(m, f);
        else set_flags(m, f);
        left -= 12;
        goto next_slow;
    }
    case 0x9E: op_9E: FSYNC(); FL = (uint16_t)((FL & 0xFF00) | (AH & 0xD5)); left -= 4; break;
    case 0x9F: op_9F: FSYNC(); AH = (uint8_t)((FL & 0xD5) | 0x02); left -= 4; break;

    case 0xA0: op_A0: { uint16_t o = FETCH16(); AL = RB(DSEG, o); left -= 14; break; }
    case 0xA1: op_A1: { uint16_t o = FETCH16(); AX = RW(DSEG, o); left -= 18; NEXT(); }
    case 0xA2: op_A2: { uint16_t o = FETCH16(); WB(DSEG, o, AL); left -= 14; break; }
    case 0xA3: op_A3: { uint16_t o = FETCH16(); WW(DSEG, o, AX); left -= 18; NEXT(); }
    case 0xA4: op_A4: case 0xA5: op_A5: case 0xA6: op_A6: case 0xA7: op_A7: case 0xAA: op_AA: case 0xAB: op_AB: case 0xAC: op_AC: case 0xAD: op_AD: case 0xAE: op_AE: case 0xAF: op_AF:
        OUTCALL(XT_PROF_MEM, left -= strop(m, op, SEGOVR, (int)REP));
        PMCHK();
        NEXT();
    case 0xA8: op_A8: { uint8_t v = FETCH8(); logic8(m, (uint8_t)(AL & v)); left -= 4; NEXT(); }
    case 0xA9: op_A9: { uint16_t v = FETCH16(); logic16(m, (uint16_t)(AX & v)); left -= 4; NEXT(); }

    case 0xB0: op_B0: case 0xB1: op_B1: case 0xB2: op_B2: case 0xB3: op_B3: case 0xB4: op_B4: case 0xB5: op_B5: case 0xB6: op_B6: case 0xB7: op_B7: {
        uint8_t v = FETCH8();
        R8(op & 7) = v;
        left -= 4;
        NEXT();
    }
    case 0xB8: op_B8: case 0xB9: op_B9: case 0xBA: op_BA: case 0xBB: op_BB: case 0xBC: op_BC: case 0xBD: op_BD: case 0xBE: op_BE: case 0xBF: op_BF: {
        uint16_t v = FETCH16();
        m->r.w[op & 7] = v;
        left -= 4;
        NEXT();
    }

    case 0xC0: op_C0: case 0xC1: op_C1:
        if (!m->is286) {
            op = (uint8_t)(op + 2);                 /* the 8086's aliases of C2/C3 */
            goto ret_near;
        }
        MODRM();
        if (op == 0xC0) {
            uint8_t v = GET8();
            int n = FETCH8() & 31;
            left -= 4 * n;
            if (e_reg >= 4 && e_reg != 6 && n && n < 8) PUT8(shiftn(m, (int)e_reg, v, n, false));
            else PUT8(shift(m, e_reg, v, n, false));
        } else {
            uint16_t v = GET16();
            int n = FETCH8() & 31;
            left -= 4 * n;
            if (e_reg >= 4 && e_reg != 6 && n && n < 16) PUT16(shiftn(m, (int)e_reg, v, n, true));
            else PUT16(shift(m, e_reg, v, n, true));
        }
        left -= 5;
        NEXT();
    case 0xC2: op_C2: case 0xC3: op_C3:
    ret_near: {
        uint16_t n = op == 0xC2 ? FETCH16() : 0;
        ip = POP();
        SP = (uint16_t)(SP + n);
        left -= 20;
        NEXT();
    }
    case 0xC4: op_C4: case 0xC5: op_C5:
        MODRM();
        if (e_mod == 3) {
            INVALID();
            break;
        }
        {
            uint16_t v = RW(e_seg, e_off), s = RW(e_seg, (uint16_t)(e_off + 2));
            LOADSEG(op == 0xC4 ? XS_ES : XS_DS, s);
            m->r.w[e_reg] = v;
        }
        left -= 24;
        break;
    case 0xC6: op_C6:
        MODRM();
        PUT8(FETCH8());
        left -= 4;
        break;
    case 0xC7: op_C7:
        MODRM();
        PUT16(FETCH16());
        left -= 4;
        NEXT();
    case 0xC8: op_C8:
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
    case 0xC9: op_C9:
        if (!m->is286) {
            op = 0xCB;
            goto ret_far;
        }
        SP = BP;
        BP = POP();
        left -= 8;
        break;
    case 0xCA: op_CA: case 0xCB: op_CB:
    ret_far: {
        uint16_t n = op == 0xCA ? FETCH16() : 0;
        if (UNLIKELY(m->pm)) {
            PMCALL_IP(xt_pm_retf(m, n));
            left -= 32;
            break;
        }
        ip = POP();
        uint16_t s = POP();
        SETCS(s);
        SP = (uint16_t)(SP + n);
        left -= 32;
        break;
    }
    case 0xCC: op_CC:
        if (UNLIKELY(m->pm)) PMCALL_IP(xt_pm_int_soft(m, 3));
        else OUTCALL(XT_PROF_IO, xt_cpu_int(m, 3));
        left -= 72;
        break;
    case 0xCD: op_CD: {
        uint8_t n = FETCH8();
#ifndef XT_NO_WIN_IDLE                      /* (-DXT_NO_WIN_IDLE: xthost's measure without it) */
        /* Windows's kernel, nothing to do (INT 2Fh AX=1689h, its idle loop,
         * no HLT): asleep until the next interrupt, then the call goes on
         * (once), as an IRET to the INT finds idle_woke */
        if (UNLIKELY(n == 0x2F) && AX == 0x1689 && (FL & XF_IF)) {
            if (!m->idle_woke) {
                m->halted = true;
                m->idle_halts++;
                ip = ip0;
                left -= 2;
                goto next_slow;
            }
            m->idle_woke = false;
        }
#endif
        if (UNLIKELY(m->pm)) PMCALL_IP(xt_pm_int_soft(m, n));
        else OUTCALL(XT_PROF_IO, xt_cpu_int(m, n));
        left -= 71;
        NEXT();
    }
    case 0xCE: op_CE:
        if (FLAGS_NOW() & XF_OF) {
            if (UNLIKELY(m->pm)) PMCALL_IP(xt_pm_int_soft(m, 4));
            else OUTCALL(XT_PROF_IO, xt_cpu_int(m, 4));
            left -= 73;
        } else {
            left -= 4;
        }
        break;
    case 0xCF: op_CF: {
        if (UNLIKELY(m->pm)) {
            PMCALL_IP(xt_pm_iret(m));
            left -= 44;
            goto next_slow;
        }
        ip = POP();
        uint16_t s = POP();
        SETCS(s);
        uint16_t f = POP();
        set_flags(m, f);
        left -= 44;
        goto next_slow;
    }

    case 0xD0: op_D0: {                             /* by one: SHL, SHR, SAR lazily */
        MODRM();
        uint8_t v = GET8();
        if (e_reg >= 4 && e_reg != 6) PUT8(shift1(m, (int)e_reg, v, false));
        else PUT8(shift(m, (int)e_reg, v, 1, false));
        left -= 6;
        NEXT();
    }
    case 0xD1: op_D1: {
        MODRM();
        uint16_t v = GET16();
        if (e_reg >= 4 && e_reg != 6) PUT16(shift1(m, (int)e_reg, v, true));
        else PUT16(shift(m, (int)e_reg, v, 1, true));
        left -= 6;
        NEXT();
    }
    case 0xD2: op_D2: case 0xD3: op_D3: {          /* by CL */
        MODRM();
        int n = CL;
        if (m->is286) n &= 31;
        left -= 4 * n;
        if (op & 1) {
            uint16_t v = GET16();
            if (e_reg >= 4 && e_reg != 6 && n && n < 16) PUT16(shiftn(m, (int)e_reg, v, n, true));
            else PUT16(shift(m, (int)e_reg, v, n, true));
        } else {
            uint8_t v = GET8();
            if (e_reg >= 4 && e_reg != 6 && n && n < 8) PUT8(shiftn(m, (int)e_reg, v, n, false));
            else PUT8(shift(m, (int)e_reg, v, n, false));
        }
        left -= 2;
        NEXT();
    }
    case 0xD4: op_D4: {                                    /* AAM */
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
    case 0xD5: op_D5: {                                    /* AAD: an ADD of AL and AH*b */
        uint8_t b = FETCH8();
        uint8_t t = (uint8_t)(AH * b);
        AL = add8(m, AL, t, 0);
        AH = 0;
        left -= 60;
        break;
    }
    case 0xD6: op_D6: AL = CF_NOW() ? 0xFF : 0; left -= 3; break;   /* SALC */
    case 0xD7: op_D7: AL = RB(DSEG, (uint16_t)(BX + AL)); left -= 11; break;
    case 0xD8: op_D8: case 0xD9: op_D9: case 0xDA: op_DA: case 0xDB: op_DB: case 0xDC: op_DC: case 0xDD: op_DD: case 0xDE: op_DE: case 0xDF: op_DF:
        MODRM();                                    /* no coprocessor: nothing happens */
        if (m->msw & (XMSW_EM | XMSW_TS)) FAULT(7); /* #NM: an emulator's, a task's */
        left -= 2;
        break;

    case 0xE0: op_E0: case 0xE1: op_E1: {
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
    case 0xE2: op_E2: {
        int8_t d = (int8_t)FETCH8();
        if (--CX) {
            ip = (uint16_t)(ip + d);
            left -= 17;
        } else {
            left -= 5;
        }
        NEXT();
    }
    case 0xE3: op_E3: {
        int8_t d = (int8_t)FETCH8();
        if (!CX) {
            ip = (uint16_t)(ip + d);
            left -= 18;
        } else {
            left -= 6;
        }
        break;
    }
    case 0xE4: op_E4: { uint8_t p = FETCH8(); IOPL_CHECK(); OUTCALL(XT_PROF_IO, AL = xt_in(m, p)); left -= 10; break; }
    case 0xE5: op_E5: {
        uint8_t p = FETCH8();
        IOPL_CHECK();
        OUTCALL(XT_PROF_IO, AL = xt_in(m, p); AH = xt_in(m, (uint8_t)(p + 1)));
        left -= 14;
        break;
    }
    case 0xE6: op_E6: { uint8_t p = FETCH8(); IOPL_CHECK(); OUTCALL(XT_PROF_IO, xt_out(m, p, AL)); left -= 10; break; }
    case 0xE7: op_E7: {
        uint8_t p = FETCH8();
        IOPL_CHECK();
        OUTCALL(XT_PROF_IO, xt_out(m, p, AL); xt_out(m, (uint8_t)(p + 1), AH));
        left -= 14;
        break;
    }
    case 0xE8: op_E8: {
        uint16_t d = FETCH16();
        PUSH((uint16_t)ip);
        ip = (uint16_t)(ip + d);
        left -= 23;
        NEXT();
    }
    case 0xE9: op_E9: { uint16_t d = FETCH16(); ip = (uint16_t)(ip + d); left -= 15; NEXT(); }
    case 0xEA: op_EA: {
        uint16_t nip = FETCH16(), ncs = FETCH16();
        if (UNLIKELY(m->pm)) {
            PMCALL_IP(xt_pm_far(m, ncs, nip, false));
            left -= 15;
            break;
        }
        SETCS(ncs);
        ip = nip;
        left -= 15;
        break;
    }
    case 0xEB: op_EB: { int8_t d = (int8_t)FETCH8(); ip = (uint16_t)(ip + d); left -= 15; NEXT(); }
    case 0xEC: op_EC: IOPL_CHECK(); OUTCALL(XT_PROF_IO, AL = xt_in(m, DX)); left -= 8; break;
    case 0xED: op_ED: IOPL_CHECK(); OUTCALL(XT_PROF_IO, AL = xt_in(m, DX); AH = xt_in(m, (uint16_t)(DX + 1))); left -= 12; break;
    case 0xEE: op_EE: IOPL_CHECK(); OUTCALL(XT_PROF_IO, xt_out(m, DX, AL)); left -= 8; break;
    case 0xEF: op_EF: IOPL_CHECK(); OUTCALL(XT_PROF_IO, xt_out(m, DX, AL); xt_out(m, (uint16_t)(DX + 1), AH)); left -= 12; break;

    case 0xF1: op_F1:                                      /* the BIOS, from the ROM */
        if (m->s[XS_CS] != 0xF000 || m->pm) {
            goto prefix;                            /* elsewhere a LOCK, as on an 8088 */
        }
        {
            uint8_t id = FETCH8();
            m->hle_count[id]++;
            OUTCALL(XT_PROF_IO, xt_bios_hle(m, id));
            left -= 30;
            PMCHK();                            /* INT 15h 89h: a bad GDT */
        }
        goto next_slow;
    case 0xF4: op_F4:
        CPL0_CHECK();
        m->halted = true;
        left -= 2;
        goto next_slow;
    case 0xF5: op_F5: FSYNC(); FL ^= XF_CF; left -= 2; break;
    case 0xF6: op_F6: case 0xF7: op_F7: {
        MODRM();
        bool w = op & 1;
        switch (e_reg) {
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
            /* CF and OF; SF, PF from the high half and ZF clear, as an
             * 8088 leaves them (a 286's are undefined: the same), AF clear
             * (undefined): left lazy, LF_MUL */
            bool sign = e_reg == 5;
            bool ov;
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
            m->lop = w ? LF_MUL16 : LF_MUL8;
            m->lres = (w ? DX : AH) | (uint32_t)ov << (w ? 16 : 8);
            break;
        }
        default: {
            bool sign = e_reg == 7;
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
        NEXT();
    }
    case 0xF8: op_F8: FSYNC(); FL &= (uint16_t)~XF_CF; left -= 2; NEXT();
    case 0xF9: op_F9: FSYNC(); FL |= XF_CF; left -= 2; NEXT();
    case 0xFA: op_FA: IOPL_CHECK(); FL &= (uint16_t)~XF_IF; left -= 2; break;
    case 0xFB: op_FB:
        IOPL_CHECK();
        FL |= XF_IF;
        left -= 2;
        goto next_noirq;
    case 0xFC: op_FC: FL &= (uint16_t)~XF_DF; left -= 2; NEXT();
    case 0xFD: op_FD: FL |= XF_DF; left -= 2; break;
    case 0xFE: op_FE: {
        MODRM();
        if (e_reg <= 1) {
            uint8_t v = GET8();
            unsigned cf = CF_NOW();
            PUT8(inc8(m, v, e_reg == 1, cf));
        } else {
            INVALID();
            break;
        }
        left -= 3;
        NEXT();
    }
    case 0xFF: op_FF: {
        MODRM();
        switch (e_reg) {
        case 0: case 1: {
            uint16_t v = GET16();
            unsigned cf = CF_NOW();
            PUT16(inc16(m, v, e_reg == 1, cf));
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
            if (e_mod == 3) {
                INVALID();
                break;
            }
            uint16_t nip = RW(e_seg, e_off), ncs = RW(e_seg, (uint16_t)(e_off + 2));
            if (UNLIKELY(m->pm)) {
                PMCALL_IP(xt_pm_far(m, ncs, nip, true));
                left -= 53;
                break;
            }
            PUSH(m->s[XS_CS]);
            PUSH((uint16_t)ip);
            SETCS(ncs);
            ip = nip;
            left -= 53;
            break;
        }
        case 4:
            ip = GET16();
            left -= 11;
            break;
        case 5: {
            if (e_mod == 3) {
                INVALID();
                break;
            }
            uint16_t nip = RW(e_seg, e_off), ncs = RW(e_seg, (uint16_t)(e_off + 2));
            if (UNLIKELY(m->pm)) {
                PMCALL_IP(xt_pm_far(m, ncs, nip, false));
                left -= 24;
                break;
            }
            SETCS(ncs);
            ip = nip;
            left -= 24;
            break;
        }
        default: {
            if (e_reg == 7 && m->is286) {
                FAULT(6);
                break;
            }
            if (e_mod == 3 && e_rm == XR_SP && !m->is286) {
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
        NEXT();
    }
    default:                                        /* all 256 are cases above */
        __builtin_unreachable();
    }
    goto next;

pm_pending:                                 /* a protected-mode fault: from the instruction's start */
    ip = ip0;
    OUTCALL(XT_PROF_IO, xt_pm_deliver(m));
    goto next_slow;

out:
    P_OPSTART();
    P_TO(XT_PROF_LOOP);
    SAVE();
#if XT_PROF
    prof_end(&pf, icount - icount0);
#endif
}

#undef P_TO
#undef P_IN
#undef P_DO
#undef P_OPSTART
#undef P_OP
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
#undef SEGOVR
#undef DSEG
#undef REP
#undef MODRM
#undef MODRM_F
#undef MODRM_EA
#undef GET8
#undef GET16
#undef PUT8
#undef PUT16
#undef FAULT
#undef PMFAULT
#undef PMCALL
#undef PMCALL_IP
#undef PMCHK
#undef LOADSEG
#undef IOPL_CHECK
#undef CPL0_CHECK
#undef PEEK
#undef INVALID
#undef ACCOUNT
#undef DUE
#undef SETCS
#undef NEXT
#undef STUB
