#!/usr/bin/env python3
"""The native emitter's loops, made to give the core back (gen_upy.sh runs this).

    patch_native.py <upy folder>

MicroPython's bytecode looks at the clock and at a pending Stop every 64
jumps (MICROPY_VM_HOOK_*); the machine code that @micropython.native and
@micropython.viper make has no such place, so a loop of theirs that never
ends could not be stopped, and it kept the core from the system's small
tasks until the hang watchdog restarted the board. This adds one to every
jump backwards, for RV32: a word counted down and, at zero, a call through
mp_fun_table to p4py_native_poll() (main/p4py_rt.c).
"""
import sys

root = sys.argv[1].rstrip("/") + "/py/"


def edit(name, *pairs):
    s = open(root + name).read()
    for a, b in pairs:
        if s.count(a) != 1:
            sys.exit("patch_native.py: %s: %d places for: %s" % (name, s.count(a), a.splitlines()[0]))
        s = s.replace(a, b)
    open(root + name, "w").write(s)


edit("nativeglue.h",
     ("    const mp_obj_fun_builtin_var_t *stream_write_obj;\n} mp_fun_table_t;\n",
      "    const mp_obj_fun_builtin_var_t *stream_write_obj;\n"
      "    uint32_t (*p4py_poll)(uint32_t keep);       // P4OS: a loop's turn to give the core back\n"
      "} mp_fun_table_t;\n\n"
      "// P4OS (p4py_rt.c): jumps left before the next one\n"
      "extern uint32_t p4py_native_left;\n"
      "uint32_t p4py_native_poll(uint32_t keep);\n"))
edit("nativeglue.c",
     ("    &mp_stream_write_obj,\n};\n", "    &mp_stream_write_obj,\n    p4py_native_poll,\n};\n"))
edit("asmrv32.h",
     ("void asm_rv32_emit_jump(asm_rv32_t *state, mp_uint_t label);\n",
      "void asm_rv32_emit_jump(asm_rv32_t *state, mp_uint_t label);\n"
      "void asm_rv32_emit_poll(asm_rv32_t *state, mp_uint_t label);        // P4OS\n"))
edit("asmrv32.c",
     ("void asm_rv32_emit_jump_if_reg_eq(",
      """// P4OS: before a jump backwards, count one down and at zero call
// p4py_native_poll(), which hands REG_RET (the jump's condition) back. The
// label is behind when this pass has placed it already: the passes that only
// measure start with every label at the end of memory.
void asm_rv32_emit_poll(asm_rv32_t *state, mp_uint_t label) {
    if (state->base.label_offsets[label] > state->base.code_offset) {
        return;
    }
    mp_uint_t upper = 0;
    mp_uint_t lower = 0;
    split_immediate((mp_int_t)(uintptr_t)&p4py_native_left, &upper, &lower);
    // lui  temp0, HI(&left)
    // lw   temp1, LO(&left)(temp0)
    // addi temp1, temp1, -1
    // sw   temp1, LO(&left)(temp0)
    // bne  temp1, zero, over the call
    asm_rv32_opcode_lui(state, REG_TEMP0, upper);
    asm_rv32_opcode_lw(state, REG_TEMP1, REG_TEMP0, lower);
    asm_rv32_opcode_addi(state, REG_TEMP1, REG_TEMP1, -1);
    asm_rv32_opcode_sw(state, REG_TEMP1, REG_TEMP0, lower);
    asm_rv32_opcode_bne(state, REG_TEMP1, ASM_RV32_REG_ZERO, 4 + 6);
    // lw.. c.jalr: six bytes, the entry is past what c.lw reaches
    asm_rv32_emit_call_ind(state, offsetof(mp_fun_table_t, p4py_poll) / sizeof(void *));
}

void asm_rv32_emit_jump_if_reg_eq("""),
     ('#include "py/asmrv32.h"\n', '#include "py/asmrv32.h"\n#include "py/nativeglue.h"         // P4OS: the poll\n'))
edit("emitnative.c",
     ("    need_stack_settled(emit);\n    ASM_JUMP(emit->as, label);\n    emit_post(emit);\n    mp_asm_base_suppress_code",
      "    need_stack_settled(emit);\n    #if N_RV32\n    asm_rv32_emit_poll(emit->as, label);        // P4OS\n    #endif\n"
      "    ASM_JUMP(emit->as, label);\n    emit_post(emit);\n    mp_asm_base_suppress_code"),
     ("    need_stack_settled(emit);\n    // Emit the jump\n",
      "    need_stack_settled(emit);\n    #if N_RV32\n    asm_rv32_emit_poll(emit->as, label);        // P4OS\n    #endif\n"
      "    // Emit the jump\n"))
# A native function with a try, a with or its own globals keeps its place
# through nlr_push(). This port's is setjmp (mpconfigport.h says why), and the
# RV32 emitter knows only MicroPython's own assembly: it saved no registers,
# and the first exception jumped to nowhere (2026-12-22, a restart).
edit("emitnrv32.c",
     ("#define NLR_BUF_IDX_LOCAL_1 (6) // S3\n",
      "#define NLR_BUF_IDX_LOCAL_1 (6) // S3\n"
      "// P4OS: this port's exceptions go by setjmp (MICROPY_NLR_SETJMP), and so\n"
      "// must the native code's. S3 is at the same word of newlib's jmp_buf.\n"
      "#define N_NLR_SETJMP (1)\n"))
print("native loops and exceptions: patched")
