idf_component_register(
    SRCS "pc386.c" "p3_files.c" "p3_run.c" "p3_kbd.c" "p3_game.c" "p3_menu.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
