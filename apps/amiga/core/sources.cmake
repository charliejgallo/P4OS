# The Amiga's core, for the board (../CMakeLists.txt) and the simulator
# (../sim.cmake) alike: esp32ami's machine and esp32emu's Musashi, as
# README.md says. cpu_unit.c compiles mem.c, Musashi's m68kcpu.c and its
# generated opcode handlers in one unit (the bus callbacks inline); the
# disassembler finds the polling loops the machine skips ahead through.

set(AM_CORE_DIR ${CMAKE_CURRENT_LIST_DIR})

set(AM_CORE_SRCS
    ${AM_CORE_DIR}/amiga/amiga.c
    ${AM_CORE_DIR}/amiga/audio.c
    ${AM_CORE_DIR}/amiga/autoconf.c
    ${AM_CORE_DIR}/amiga/blitter.c
    ${AM_CORE_DIR}/amiga/cia.c
    ${AM_CORE_DIR}/amiga/copper.c
    ${AM_CORE_DIR}/amiga/cpu_unit.c
    ${AM_CORE_DIR}/amiga/custom.c
    ${AM_CORE_DIR}/amiga/display.c
    ${AM_CORE_DIR}/amiga/floppy.c
    ${AM_CORE_DIR}/amiga/gayle.c
    ${AM_CORE_DIR}/amiga/hdboard.c
    ${AM_CORE_DIR}/amiga/hdf.c
    ${AM_CORE_DIR}/amiga/input.c
    ${AM_CORE_DIR}/amiga/rtc.c
    ${AM_CORE_DIR}/amiga/space.c
    ${AM_CORE_DIR}/amiga/state.c
    ${AM_CORE_DIR}/amiga/wait.c
    ${AM_CORE_DIR}/amiga/am_rp9_none.c
    ${AM_CORE_DIR}/musashi/m68kdasm.c)

set(AM_CORE_INCLUDES
    ${AM_CORE_DIR}/amiga/include
    ${AM_CORE_DIR}/amiga
    ${AM_CORE_DIR}/musashi
    ${AM_CORE_DIR}/musashi/generated
    ${AM_CORE_DIR}/emudbg)

# The 68000 alone, fixed at compile time (no 68EC020, no FPU, no MMU, no
# translator); no bus errors on the Amiga; instruction words read apart;
# no debugger; the port (am_core_port.h).
set(AM_CORE_DEFINES
    AMI_P4OS
    AMI_68000_ONLY
    M68K_NO_FPU
    M68K_NO_BUS_ERRORS
    M68K_PROGRAM_READS
    M68K_PACKED_TABLE
    EMUDBG_OFF
    NDEBUG)

set(AM_CORE_OPTIONS -O2 -w -include ${AM_CORE_DIR}/am_core_port.h)
