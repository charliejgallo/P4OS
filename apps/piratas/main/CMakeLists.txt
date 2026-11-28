idf_component_register(
    SRCS "piratas.c" "pr_world.c" "pr_sea.c" "pr_render.c" "pr_ship.c" "pr_boat.c" "pr_fx.c" "pr_game.c"
         "pr_hud.c" "pr_text.c" "pr_snd.c" "pr_menu.c" "pr_mem.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the pixel loops is a #pragma in each of those files: the .so is
# compiled by elf_loader.cmake with -Os, and per-file options do not reach it.
