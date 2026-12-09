# -O2 for the machine and the picture is a #pragma in ab_avr.c and ab_view.c:
# the .so is compiled by elf_loader.cmake with -Os, and per-file options do
# not reach it.
idf_component_register(
    SRCS "arduboy.c" "ab_avr.c" "ab_files.c" "ab_zip.c" "ab_tinfl.c" "ab_run.c" "ab_view.c" "ab_game.c"
         "ab_menu.c" "ab_lib.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
