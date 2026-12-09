# -O2 for the machine and the picture is a #pragma in each of their files:
# the .so is compiled by elf_loader.cmake with -Os, and per-file options do
# not reach it.
idf_component_register(
    SRCS "ti99.c" "ti_cpu.c" "ti_mach.c" "ti_vdp.c" "ti_snd.c" "ti_fdc.c" "ti_state.c" "ti_type.c"
         "ti_files.c" "ti_media.c" "ti_zip.c" "ti_tinfl.c" "ti_run.c" "ti_view.c" "ti_game.c" "ti_kbd.c"
         "ti_menu.c" "ti_lib.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
