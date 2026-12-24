The disks that come with P4OS's PC 386
======================================

freedos.img   FreeDOS, with EDIT, FORMAT, FIND, MEM and a mouse
edit.img      FreeDOS that starts its text editor
video.img     the video card's test: a key goes on to the next picture
sonido.img    the sound's test: the speaker, the AdLib, the Sound Blaster
cdsetup.img   installs Windows 95 from a CD that doesn't boot by itself:
              it copies its WIN95 folder to C: and starts the installer
tonos.iso     a CD with sounds: three .WAV of tones, two pieces and a
              scale in MIDI

Nothing of Windows is in them. They may be copied and given to anybody.

The programs of FreeDOS are free software under the GNU General Public
License, version 2 (COPYING.TXT, here and on each floppy), with no warranty.
They are FreeDOS 1.3's, taken unchanged from its packages, but for two
bytes of the kernel's configuration (no wait for F5 and F8, no list of the
drives). The source of each is in the SOURCE folder of its package, in
https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base/

  file                      package       version
  KERNEL.SYS                kernel.zip    2043
  COMMAND.COM               freecom.zip   0.85a
  CTMOUSE.EXE               ctmouse.zip   2.1 beta 4
  EDIT.EXE, EDIT.HLP        edit.zip      0.9b
  FORMAT.EXE                format.zip    0.92
  FIND.COM                  find.zip      3.0b
  MEM.EXE                   mem.zip       1.12
  CHOICE.EXE                choice.zip    4.4a

The rest is P4OS's own, under the MIT licence, with its source in
https://github.com/charliejgallo/P4OS in apps/pc386/tools: the boot sector (boot.S),
SOUND.COM (sound.S), VIDEO.COM (video.S), CDCOPY.COM (cdcopy.c), and the CD
(mkcd.py, songs.py). BACH.MID is the prelude in C major, BWV 846, and
ELISE.MID the start of Fuer Elise, WoO 59: both long in the public domain,
and typed in note by note for P4OS.
