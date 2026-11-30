idf_component_register(
    SRCS "puentes.c" "pu_ui.c" "pu_input.c" "pu_save.c" "pu_snd.c" "pu_phys.c" "pu_terrain.c" "pu_levels.c"
         "pu_gfx.c" "pu_draw.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the physics and the pixel loops is a #pragma in those files: the
# .so is compiled by elf_loader.cmake with -Os, and per-file options do not
# reach it.
