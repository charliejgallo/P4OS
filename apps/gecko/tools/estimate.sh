#!/bin/sh
# GECKO - a frame's time on the board, from instructions counted on the Mac
# (tools/bench.c): the bench's frames against Visor 3D's renders, whose time
# on one board core is known (105 ms), over two cores (x1.75, Planeo's).
#   apps/gecko/tools/estimate.sh <bench> <pack> <mila_hd.m3d> [frames]
B=$1; P=$2; M=$3; N=${4:-400}
ins() { /usr/bin/time -l "$@" 2>&1 >/dev/null | awk '/instructions retired/ {print $1}'; }
CAL=$(ins "$B" cal "$M")
for V in 0 1; do
  for W in 0 1 2 3; do
    I1=$(GKB_NOCAL=1 GKB_VIEW=$V ins "$B" "$P" "$M" /tmp 1 $W)
    IN=$(GKB_NOCAL=1 GKB_VIEW=$V ins "$B" "$P" "$M" /tmp "$N" $W)
    awk -v cal="$CAL" -v a="$I1" -v b="$IN" -v n="$N" -v v="$V" -v w="$W" 'BEGIN {
      f = (b - a) / (n - 1); ms = f / (cal / 30) * 105 / 1.75;
      printf "%s world %d: %.1f M instructions a frame, ~%.1f ms on two board cores (%.0f fps)\n",
             v ? "lying" : "upright", w, f / 1e6, ms, 1000 / ms }'
  done
done
