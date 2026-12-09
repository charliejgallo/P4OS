# -O2 for the machine and the picture is a #pragma in each of their files:
# the .so is compiled by elf_loader.cmake with -Os, and per-file options do
# not reach it.
idf_component_register(
    SRCS "spectrum.c" "zx_z80.c" "zx_mach.c" "zx_ay.c" "zx_tape.c" "zx_fdc.c" "zx_snap.c" "zx_type.c"
         "zx_files.c" "zx_zip.c" "zx_tinfl.c" "zx_run.c" "zx_view.c" "zx_game.c" "zx_kbd.c" "zx_menu.c"
         "zx_lib.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
