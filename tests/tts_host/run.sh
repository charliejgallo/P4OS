#!/bin/bash
# PicoTTS on the Mac with P4OS's copy: tests/tts_host/run.sh <voices dir> <es-ES|en-US|...> "<text>" <out.wav>
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); P=$R/components/picotts; L=$P/pico/lib
B=${TMPDIR:-/tmp}/tts_host; mkdir -p $B/shim
# macOS has no <endian.h>
[ -f $B/shim/endian.h ] || echo '#include <machine/endian.h>' > $B/shim/endian.h
if [ ! -x $B/tts ] || [ -n "$(find $P $R/tests/tts_host -newer $B/tts -name '*.[ch]' | head -1)" ]; then
  OBJS=""
  for f in $L/*.c $P/esp_picorsrc.c $P/pico_port.c $R/tests/tts_host/main.c; do
    case $(basename $f) in picorsrc.c) continue;; esac       # esp_picorsrc.c includes it
    o=$B/$(basename $f .c).o
    extra=""; [ "$(basename $f)" = picoos.c ] && extra="-Dpicoos_quick_exp=picoos_quick_nope"
    cc -O2 -w -I$B/shim -I$L -I$P $extra -c $f -o $o
    OBJS="$OBJS $o"
  done
  cc -o $B/tts $OBJS -lm
fi
$B/tts "$@"
