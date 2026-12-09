# -O2 for the machine and the picture is a #pragma in the c64_*.c files and
# cx_view.c: the .so is compiled by elf_loader.cmake with -Os, and per-file
# options do not reach it. tools/c64host.c runs the machine on the Mac.
idf_component_register(
    SRCS "c64app.c" "c64_main.c" "c64_mem.c" "c64_c128.c" "cz80.c" "c64_vic.c" "c64_cia.c" "c64_sid.c" "c64_drive.c" "c64_media.c"
         "cx_files.c" "cx_zip.c" "cx_tinfl.c" "cx_run.c" "cx_view.c" "cx_kbd.c" "cx_game.c" "cx_menu.c"
         "cx_lib.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
