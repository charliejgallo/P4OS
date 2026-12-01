#!/bin/zsh
# Builds the harness (gt_harness.c) for the Mac and runs it:
#   tools/harness.sh solve           every hole against its par
#   tools/harness.sh bake 1 3 a.ppm  a hole's picture
OUT=${GT_HARNESS:-${TMPDIR:-/tmp}/gt_harness}
D=${0:a:h}
cc -O2 -Wall -DGT_HOST -I$D/../main -o $OUT $D/gt_harness.c $D/../main/gt_course.c $D/../main/gt_phys.c \
   $D/../main/gt_holes.c $D/../main/gt_bake.c $D/../main/gt_props.c $D/../main/gt_draw.c $D/../main/gt_theme.c \
   $D/../main/gt_scene.c -lm || exit 1
[ $# -gt 0 ] && exec $OUT "$@"
