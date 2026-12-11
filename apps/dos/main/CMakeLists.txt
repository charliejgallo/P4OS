idf_component_register(
    SRCS "dos.c" "ds_files.c" "ds_run.c" "ds_view.c" "ds_kbd.c" "ds_game.c" "ds_menu.c"
         "xt_cpu.c" "xt_mach.c" "xt_bios.c" "xt_video.c" "xt_disk.c" "xt_vfat.c" "xt_sound.c" "xt_opl.c"
         "xt_font.c" "xt_pm.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
