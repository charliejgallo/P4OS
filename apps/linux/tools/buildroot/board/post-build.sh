#!/bin/sh
# P4OS - Linux: after buildroot's own target tree is made. $1 is it.
set -e
T="$1"
# the console logs root in at once: a demo, the board's own screen
sed -i 's|^ttyS0::respawn:.*|ttyS0::respawn:/sbin/getty -n -l /sbin/autologin -L ttyS0 0 xterm-256color|' "$T/etc/inittab"
# login already shows /etc/motd (an older overlay had a .profile for it)
rm -f "$T/root/.profile"
# The boot to the prompt, as short as it goes on a machine of some 8 M
# instructions a second (each script is a shell and its programs, a few
# million instructions): no syslogd and klogd (dmesg reads the kernel's
# own), no sysctl, no modules, no crond, no saved random seed. The
# network stays.
for s in S01seedrng S01syslogd S02klogd S02sysctl S11modules S40network S50crond; do
    rm -f "$T/etc/init.d/$s"
done
