idf_component_register(
    SRCS "billar.c" "bi_menu.c" "bi_hud.c" "bi_input.c" "bi_audio.c" "bi_render.c" "bi_mesh.c"
         "bi_phys.c" "bi_game.c" "bi_ai.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the physics, the board's thinking and the pixel loops is a
# #pragma in those files: the .so is compiled by elf_loader.cmake with -Os,
# and per-file options do not reach it.
