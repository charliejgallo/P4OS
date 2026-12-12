#!/bin/sh
# P4OS - Linux: after buildroot's own target tree is made. $1 is it.
set -e
T="$1"
# the console logs root in at once: a demo, the board's own screen
sed -i 's|^ttyS0::respawn:.*|ttyS0::respawn:/sbin/getty -n -l /sbin/autologin -L ttyS0 0 xterm-256color|' "$T/etc/inittab"
# login already shows /etc/motd (an older overlay had a .profile for it)
rm -f "$T/root/.profile"
