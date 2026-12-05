idf_component_register(
    SRCS "rover.c" "rv_world.c" "rv_render.c" "rv_mesh.c" "rv_game.c" "rv_fx.c" "rv_hud.c" "rv_text.c" "rv_mem.c" "rv_menu.c" "rv_snd.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the pixel loops is a #pragma in each of those files: the .so is
# compiled by elf_loader.cmake with -Os, and per-file options do not reach it.
