# DOS

A PC of the XT/AT years on the board, booting FreeDOS: an 8088 or a 286
in real mode, CGA, EGA, VGA or Hercules, the speaker, an AdLib and a Sound
Blaster, a serial mouse and the game port. An app of the card (`dos.so`,
`demo.dos`); the PC is its own code, and it carries FreeDOS
(`freedos/README.md`), which it writes to the card the first time.

| Sudoku86 (VGA), the touchpad | FreeDOS's EDIT, the keyboard | The menu |
|---|---|---|
| <img src="../../docs/img/app-dos.jpg" width="200"> | <img src="../../docs/img/app-dos-edit.png" width="200"> | <img src="../../docs/img/app-dos-menu.jpg" width="200"> |

<img src="../../docs/img/land-dos.png" width="560">

*The simulator, with Sudoku86 (Mateusz Viste, BSD-2) and FreeDOS's EDIT
(GPL-2); lying down, the same game on a CGA with the amber phosphor,
strong scanlines and the monitor's mask.*

## What it does

- **The PC:** an 8088 (every instruction, the undocumented aliases too:
  POP CS, SALC, the 60-6F jumps) or a 286 in real mode (the 80186's
  instructions, the 286's flags, faults that return to the instruction);
  640 KB, 512 or 256. No coprocessor, no protected mode and no extended
  memory: programs for the 386 (DPMI, DOS extenders) do not run.
- **The speed:** 4.77 MHz (IBM's XT), 8, 10, 12 or 20 MHz, or as fast as
  the board goes. Each instruction costs its 8088 cycles (the register
  form's, plus the effective address and the bus, 4 a byte); a 286 pays
  them scaled to about a third. Games that time themselves by the CPU run
  as they did. It changes at once, from the menu.
- **The BIOS** is written in C (`xt_bios.c`, `xt_video.c`): each of the
  ROM's interrupts is a stub that traps into it. INT 10h (every mode the
  cards have, palettes, fonts, write string, the VGA's state), 13h
  (CHS and the LBA extensions), 16h, 1Ah (the board's clock), 15h, 11h,
  12h. The 8x8 font is at F000:FA6E, where programs look for it.
- **The video cards:** CGA (text, 320x200x4, 640x200x2, drawn from its
  registers, so 160x100 tricks work), Hercules (the MDA's text and
  720x348), EGA (also 320x200, 640x200 and 640x350 in 16 colours of 64,
  with the planes, latches, write modes 0-2, set/reset, start address,
  offset, pixel panning and the split screen) and VGA (also 640x480x16,
  320x200x256 and its unchained mode X, the DAC, write mode 3; text
  9x16). The retrace bits games wait on follow the beam.
- **Sound:** the speaker (the timer's channel 2, or port 61h toggled by
  hand), an AdLib (an OPL2 of the app's own: envelopes as the chip steps
  them, the four waveforms, feedback, tremolo, vibrato, the rhythm mode)
  and a Sound Blaster 2.0 at 220h, IRQ 7, DMA 1 (8-bit, direct, single
  and auto-init DMA). `BLASTER` is set in `AUTOEXEC.BAT`.
- **The disks:** the card's `dos/c` folder is the PC's C: (a FAT16 disk
  made up from the folder when the PC starts: long names get a short
  alias; what DOS writes goes back to the folder after a pause, when the
  menu opens and when the app closes, file by file, only what changed:
  new, changed, renamed and deleted files and folders). Floppy images
  (`.img`, `.ima`, `.vfd`, 160 KB to 2.88 MB) go in A: and B: and change
  at once (DOS sees a new disk); hard disk images (`.hdd`, `.vhd`, a big
  `.img`, with or without a partition table) and other folders in D:.
  It boots from C: or from A: (the games that boot by themselves).
- **The keyboard on the screen:** a 101-key PC keyboard in six rows
  (function keys, the main block, Ctrl, Alt, the arrows, Home, End, PgUp,
  PgDn), several fingers at once; Shift, Ctrl and Alt tapped alone wait
  for the next key. It shows always, never, or only without a real
  keyboard (watched as the PC runs), and the toolbar hides and shows it.
  A USB keyboard (and a Bluetooth one, the day the system takes them) is
  the PC's key by key, with the PC keyboard's own repeat; its Menu key
  opens the menu.
- **The mouse:** the PC sees a Microsoft serial mouse on COM1, and
  FreeDOS loads CuteMouse for it. A finger on the picture is a touchpad
  (a tap is a click, two fingers the right button, a finger held still
  drags); the toolbar's Mouse key adds a big touchpad and two buttons
  under the picture. A USB or Bluetooth mouse (`aos_ui_hwmouse_handler`)
  is the PC's mouse as it is.
- **A gamepad:** the d-pad is the arrows and A, B, L, R are keys of the
  user's choosing (Ctrl, Alt, Space and Enter by default), or the d-pad
  and the stick are the PC's joystick on the game port, A and B its
  buttons. START opens the menu.
- **The picture:** colour, or a green (IBM 5151), amber or white
  phosphor monitor; scanlines in two strengths, a monitor's aperture
  grille, brightness 60 to 140%, 4:3 or the whole box. The PPA scales it.

## Speed

Measured on the Mac (an M2, one core, `tools/xthost.c`, `-O2`): **about
130 million emulated instructions a second**. FreeDOS at the prompt with
the 286 at 12 MHz takes 1.7% of real time; Sudoku86 in VGA, 2.2%; a 286
asked for 400 MHz runs 54% of real time. In the simulator the PC at 12
MHz uses 2% of a core.

The board is not measured yet. From the other emulators of the card (the
Emulador's Neo Geo, the C64), the P4 runs this kind of interpreter about
55 to 70 times slower than the M2: **an estimated 2 to 2.5 million
instructions a second**, so an XT at 4.77 MHz (0.4 to 0.6 million) should
take a quarter of a core and a 286 at 10-12 MHz be near the limit. The
app logs each 5 s the frames a second, the share of real time and the
instructions a second (`[dos]` in the log); "as fast as it goes" settles
the clock at whatever fills 85% of the frame.

## Tested

- The CPU against SingleStepTests' 8088 suite (MIT): 2.9 million tests,
  all pass but the flags an 8088 pushes on a divide error (undefined).
- FreeDOS boots on the 8088 and the 286, on VGA and the others; `DIR`,
  `MD`, `COPY`, `TYPE`, `DEL`, `REN`, `EDIT` (keyboard and mouse), and the
  files written go back to the folder (checked on the Mac).
- Video: CGA mode 4, EGA 0Dh (write mode 2) and 10h (set/reset), VGA 13h
  (Sudoku86, Paul Reid's Space Invaders) with test programs and games.
- Sound: an AdLib note and a 1 kHz speaker tone recorded to a WAV. The
  Sound Blaster is written to the DSP's documentation and not yet
  checked with a program.
- In the simulator: upright and lying down, the keyboard on the screen,
  the touchpad and its buttons, the menu.
- Not on the board yet, and no 386 programs (FreeDOS's own games repo is
  mostly DJGPP/DPMI ones).

## Files

| | |
|---|---|
| `main/xt.h`, `xt_*.c` | the PC: CPU, machine, BIOS, video, disks, folder, sound, OPL2, fonts |
| `main/ds.h`, `ds_*.c`, `dos.c` | the app: card, worker, picture, keyboard, screen, menu |
| `freedos/` | FreeDOS's files (`tools/mkfreedos.py`), into C by `freedos.cmake` |
| `tools/xthost.c` | the PC in the Mac: boots, types, mouse, screenshots, WAV |
| `tools/xtcpu_test.c`, `sst_conv.py` | the CPU against SingleStepTests |
| `tools/mkfont.py` | the fonts (`main/xt_font.c`) |

## Licences

- The app's code: Apache-2.0, as the rest of P4OS.
- FreeDOS (kernel, FreeCOM, CuteMouse, EDIT and the utilities): GPL-2,
  unchanged binaries with their sources at FreeDOS's mirror
  (`freedos/README.md`).
- The fonts (`main/xt_font.c`): "The Ultimate Oldschool PC Font Pack" by
  VileR (int10h.org), CC BY-SA 4.0: the IBM CGA 8x8, EGA 8x14 and VGA 8x16.
- The CPU tests used in the Mac (not in the app): SingleStepTests/8088,
  MIT.
