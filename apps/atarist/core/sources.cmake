# The Atari ST's core, for the board (../CMakeLists.txt), the simulator
# (../sim.cmake) and the Mac (../tools/sthost.sh) alike: esp32ste's machine
# (ST and STE; not its TT and Falcon), esp32emu's FAT reader and Musashi's
# 68000 as the Amiga carries it, as README.md says.

set(ST_CORE_DIR ${CMAKE_CURRENT_LIST_DIR})

set(ST_CORE_SRCS
    ${ST_CORE_DIR}/st/st.c
    ${ST_CORE_DIR}/st/mem.c
    ${ST_CORE_DIR}/st/io.c
    ${ST_CORE_DIR}/st/mfp.c
    ${ST_CORE_DIR}/st/video.c
    ${ST_CORE_DIR}/st/fdc.c
    ${ST_CORE_DIR}/st/floppy.c
    ${ST_CORE_DIR}/st/acsi.c
    ${ST_CORE_DIR}/st/ahdi.c
    ${ST_CORE_DIR}/st/psg.c
    ${ST_CORE_DIR}/st/acia.c
    ${ST_CORE_DIR}/st/tos_patch.c
    ${ST_CORE_DIR}/st/gemdos.c
    ${ST_CORE_DIR}/st/audio.c
    ${ST_CORE_DIR}/st/blitter.c
    ${ST_CORE_DIR}/st/buspos.c
    ${ST_CORE_DIR}/diskspace/fat.c
    ${ST_CORE_DIR}/musashi/m68kcpu.c
    ${ST_CORE_DIR}/musashi/generated/m68kops.c)

set(ST_CORE_INCLUDES
    ${ST_CORE_DIR}/st/include
    ${ST_CORE_DIR}/st
    ${ST_CORE_DIR}/diskspace/include
    ${ST_CORE_DIR}/musashi
    ${ST_CORE_DIR}/musashi/generated
    ${ST_CORE_DIR}/emudbg)

# The 68000 as esp32ste sets it (its sdkconfig.defaults): bus errors on,
# whole 4-cycle bus slots, the divisions' real time, a bus error frame's
# whole address, two words of prefetch; no FPU or MMU; the packed opcode
# table (a handler and its cycles in one word: the tables are in PSRAM);
# no debugger; the port (st_core_port.h). No ESP_PLATFORM: the core's
# board paths are esp32emu's runtime's, the app's own are ST_P4OS.
set(ST_CORE_DEFINES
    ST_P4OS
    M68K_NO_FPU
    M68K_PREFETCH
    M68K_BUS_SLOTS
    M68K_FAULT_ADDRESS
    M68K_DIVIDE_TIMING
    M68K_PACKED_TABLE
    EMUDBG_OFF
    NDEBUG)

set(ST_CORE_OPTIONS -O2 -w -include ${ST_CORE_DIR}/st_core_port.h)
