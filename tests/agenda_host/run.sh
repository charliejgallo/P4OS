#!/bin/bash
# The Agenda's engine (apps/agenda/main/agd_*.c) on the Mac, under ASan and
# UBSan: the repetitions of RFC 5545 with every example it gives and some
# thousands made up against a slow second opinion; the time zones against
# the system's; iCalendar read, written and read again; what is changed of
# a series; tasks, birthdays and vCard.
#
#   tests/agenda_host/run.sh
set -e
cd "$(dirname "$0")"
M=../../apps/agenda/main
out=$(mktemp -d)
trap 'rc=$?; rm -rf "$out"; exit $rc' EXIT
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -DAGD_HOST -I"$M" -o "$out/t" main.c \
   $M/agd_util.c $M/agd_tz.c $M/agd_zones.c $M/agd_rule.c $M/agd_model.c $M/agd_ics.c $M/agd_vcf.c

pids=()
for part in all 1 2 3 4; do
    python3 -u test.py "$out" $part > "$out/$part.txt" 2>&1 &
    pids+=($!)
done
rc=0
for p in "${pids[@]}"; do wait $p || rc=1; done
cat "$out"/{1,2,3,4,all}.txt
[ $rc = 0 ] && echo "all passed" || { echo "FAILED"; exit 1; }
