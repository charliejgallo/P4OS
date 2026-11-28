idf_component_register(
    SRCS "lumbre.c" "lmb_pack.c" "lmb_data.c" "lmb_gen.c" "lmb_fov.c" "lmb_game.c" "lmb_render.c"
         "lmb_ui.c" "lmb_input.c" "lmb_snd.c" "lmb_save.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the pixel loops is a #pragma in lmb_render.c: the .so is compiled
# by elf_loader.cmake with -Os, and per-file options do not reach it.
