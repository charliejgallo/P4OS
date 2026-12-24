idf_component_register(
    SRCS "karts.c" "kt_render.c" "kt_tex.c" "kt_track.c" "kt_world.c" "kt_seen.c" "kt_mesh.c" "kt_models.c" "kt_game.c"
         "kt_hud.c" "kt_text.c" "kt_menu.c" "kt_mem.c" "kt_theme.c" "kt_save.c" "kt_snd.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the pixel loops is a #pragma in each of those files: the .so is
# compiled by elf_loader.cmake with -Os, and per-file options do not reach it.
