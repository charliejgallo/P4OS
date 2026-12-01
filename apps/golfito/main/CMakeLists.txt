idf_component_register(
    SRCS "golfito.c" "gt_ui.c" "gt_course.c" "gt_holes.c" "gt_phys.c" "gt_bake.c" "gt_props.c" "gt_scene.c"
         "gt_draw.c" "gt_theme.c" "gt_snd.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the painter and the physics is a #pragma in those files: the .so is
# compiled by elf_loader.cmake with -Os, and per-file options do not reach it.
