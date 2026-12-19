# DOS

A PC of the XT/AT years on the board, booting FreeDOS: an 8088, or a 286
with its protected mode and up to 4 MB of extended memory, CGA, EGA, VGA
or Hercules, the speaker, an AdLib and a Sound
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
  POP CS, SALC, the 60-6F jumps) or a 286 (the 80186's instructions, the
  286's flags, faults that return to the instruction, and its protected
  mode: below); 640 KB, 512 or 256, and on the 286 1, 2 or 4 MB above
  it. No coprocessor; programs for the 386 (DPMI's 32 bits, DOS/4GW) do
  not run.
- **The 286's protected mode** (`main/xt_pm.c`), what Windows 3.x's
  standard mode (DOSX, KRNL286, HIMEM) and the 16-bit DOS extenders ask
  for: selectors and the descriptor tables (GDT, LDT, IDT) with each
  segment register's hidden descriptor; the four rings; call, interrupt,
  trap and task gates; the 286's TSS and the task switch (JMP, CALL, INT,
  IRET with NT); the exceptions with their error codes (#GP #NP #SS #TS,
  the double fault, the shutdown); LMSW SMSW LGDT LIDT SGDT SIDT LLDT SLDT
  LTR STR LAR LSL VERR VERW ARPL CLTS, and LOADALL (HIMEM's way to the
  extended memory from real mode on a 286); IOPL for CLI STI and the
  ports; CS's limit where an instruction starts (one that runs past it
  is let through). Real mode does not pay for it: a segment's window honours its
  limit with the same one compare, and a fault can only come from the
  slow way.
- **The AT:** the memory above 1 MB, A20 by the 8042 and by port 92h,
  INT 15h 87h (a block across), 88h (how much), 89h (into protected mode
  by the BIOS) and 24h (A20); the RTC's interrupts on IRQ 8 (periodic at
  register A's rate, the update ended, the alarm; register C read to
  acknowledge), its binary and 12-hour formats; the way
  back to real mode, as an AT: the CPU reset by the 8042, port 92h or a
  shutdown, the memory kept, and the BIOS on through 40:67 as the CMOS's
  shutdown byte (0Fh) says; the second 8259, the CMOS with the memory's
  sizes and its checksum.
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

**On the board (2026-12-09, the first version):** FreeDOS at the prompt,
lying down, the 286 at 12 MHz: 40.6 frames a second of 70, the core at
100%, 1.27 million instructions a second. Too slow: DOS spinning at its
prompt, the picture made and copied on the PC's own core, and an
interpreter that paid for every flag.

**What changed (`claude/dos-speed-5a5b38`):**

- **Waiting is sleeping.** A program that asks the keyboard again and
  again (INT 16h, AH 01h/11h) with nothing between (no port, no video
  memory, no other BIOS call, under 1200 instructions apart, six times
  running) sleeps until the next interrupt: DOS at its prompt, a program
  at rest. A delay loop that counts its turns is not taken for waiting.
- **The retrace comes at once.** A program reading the video status
  (3DAh, 3BAh) in a tight loop, as games do to wait for the beam, spends
  the cycles until the status changes in one go.
- **The picture on the other core.** The PC's thread only copies what the
  card shows into a slot (text: 4 KB; mode 13h: 64 KB; registers and
  palette), and LVGL's core draws it (`xt_video_snap`, `xt_video_draw`):
  before, the PC's core drew 288 KB of text and copied it again.
- **The AdLib on the other core.** Its writes are noted with their sample
  and played a frame later beside the next frame
  (`aos_hal_worker_split`, as the C64's SID); the same samples, byte for
  byte, 630 samples (a frame) later.
- **The CPU:** the arithmetic flags lazily (an ADD notes its operands, the
  flags are worked out when read; a conditional jump reads only the flag
  it needs: about 7 RV32 instructions for an ADD instead of 30); each
  segment register with a pointer to its 64 KB when they are plain RAM or
  ROM (one load per access, instruction fetch included); no 64-bit
  divisions in the hot paths (the clock of each port read, the speaker's
  timer four times a sample).

**On the Mac** (an M2, `tools/xthost.c`, best of three, the Mac's time
for 1000 frames of the PC; after: the PC's thread, as the app runs it):

| | before | after |
|---|---|---|
| FreeDOS at the prompt, 286 at 12 MHz | 0.254 s | 0.003 s |
| Sudoku86 at rest (VGA 13h) | 0.397 s | 0.010 s |
| Space Invaders' attract mode (VGA 13h) | 0.496 s | 0.307 s |
| EDIT, typing a line | 0.112 s | 0.104 s |
| a busy loop (no waits), 286 | 133 M instructions/s | 123 M |

The busy loop is a little slower on the M2, which computes eager flags
for free; on the P4, in order, lazy flags are some 2-4 times fewer
instructions for ADD, INC and CMP+Jcc.

**On the board (2026-12-10, after that):** a 22-byte loop run from
AUTOEXEC (ADD, MOV to memory, ADD from memory, INC, MUL, SHL, LOOP), the
286 at "as fast as it goes": 70.1 frames a second, 85% of the core,
8.8-9 MHz, 1.19 million instructions a second. At 360 MHz, some 300
cycles an instruction: the interpreter's own ceiling.

**The interpreter's loop (`claude/dos-cpu-5a5b38`):**

- **One function runs the instructions** (`xt_exec.inc`), not a call
  each: IP, the budget and the count in registers, written back only
  around a call out (an interrupt, a port, the BIOS, a string
  instruction). The prefixes are cases of the same switch; all 256 are
  cases, so the jump table needs no bounds check.
- **The code through one pointer.** CS's window is looked up once an
  instruction; where it can't be read straight (video memory, a hole) or
  near the segment's end, the next 32 bytes are copied and read the same
  way: a fetch is one load, no check.
- **ModR/M in place.** The register form never leaves the case; an
  address comes from a table by mod and r/m (the two registers added,
  the segment, the displacement's size, the 8088's cycles), with no call
  and no switch: before, a call to `modrm()` and the struct it filled.
- **Each case knows its operation.** ADD, OR, ADC... in 00-3F and the
  sixteen conditional jumps are a case each, so the ALU's and the
  condition's switches fold away; SHL, SHR, SAR by one skip the shift
  loop.
- **No multiply an instruction.** A 286 gets its run's budget scaled
  once (cycles × 256 / its scale) and the instructions count the 8088's
  cycles as they are. This also fixes a bug: the 286 rounded each
  instruction's scaled cycles down, so NOP, INC, MOV and ADD between
  registers cost nothing at all, a loop of them never ended the frame,
  and a 286 ran a little faster than its clock.
- **No calls through the PLT.** The app's own functions and data were
  reached through the GOT and the PLT, as a shared object does by
  default (`xt_cpu_push`, `xt_mem_rd`, every global): now hidden, a
  direct call and a PC-relative load. The memory helpers are forced
  inline (GCC had stopped inlining them in the big function) and the
  loop's code is in one section (`.text.xt_hot`).

**On the Mac** (M2, `tools/xthost.c`, the same loop as `LOOP22.COM` and
the cases above; best of three):

| | before | after |
|---|---|---|
| the 22-byte loop, 286: the Mac's instructions an emulated one | 166 | 71 |
| the same, emulated instructions a second | 116 M | 299 M |
| Sudoku86 in CGA, 8088 at 4.77 MHz, 1000 frames | 0.049 s | 0.028 s |
| EDIT, typing a line, 286 at 12 MHz | 0.097 s | 0.049 s |
| Space Invaders' attract mode, 1000 frames | 0.121 s | 0.078 s |

SingleStepTests' 8088 suite gives the same results (2.9 million tests;
the five known files, undefined flags pushed on a divide error), and the
screens of ten cases (prompt, EDIT, Sudoku86 in VGA and CGA, EGA, VGA
mode 12h, CGA, Hercules, Space Invaders) are identical byte for byte on
the 8088. On the 286 two change, by the cycles it now pays: Invaders'
stars elsewhere, and a test typed while it was still booting.

**On the board (69ed254c):** the same loop, 2.47 million instructions a
second (x2.08), 19.3-20 MHz 286, 86% of the core; the profile: 73-75
cycles an instruction, fetch/decode 33-39%, execute 27-29%, memory 1%,
flags 12-13%, loop 19-25%. The account did not close: 360 MHz x 0.86 /
2.47 M is some 125 cycles an instruction. The likely culprit is the
profile itself, which took off each mark at what it cost alone, in a
tight loop: in the CPU's loop, overlapped with the work around it, a
mark costs less, and six marks an instruction over-subtracted are some
50 cycles. Now the board says it outright (below).

**Then (`claude/dos-cpu-5a5b38`, the second round):**

- **Threaded.** Each common opcode's case ends with its own copy of the
  next instruction's start and of the jump through the table (`goto
  *T[op]`, GCC's labels as values): the jump that follows an ADD is
  predicted from what follows ADDs, not from one shared jump that every
  instruction takes, and the two jumps back to a shared "next" are gone.
  The rare ones (BCD, ADC/SBB, the ports, ESC, the 286's own, LDS...)
  keep the shared way: the loop's code is 44 KB, not 55.
- **The code's pointer kept** between instructions while CS and its
  window don't change (a far jump, an interrupt, a call out set it
  again): an instruction's start is one compare.
- **No look at the PIC each instruction.** Its request changes only in a
  call out, and IF only by STI, POPF and IRET: those say it is due.
- **MUL and IMUL** write every arithmetic flag (SF, PF from the high
  half, ZF clear, as an 8088; AF clear, undefined) instead of settling
  the lazy ones first.

**On the Mac** (M2, the Mac's instructions an emulated one, counted by
the processor, not timed: the times varied by two on this Mac):

| | main | 69ed254c | now |
|---|---|---|---|
| the 22-byte loop, 286 | 166 | 71 | 58.5 |
| CPUBUSY (a busy loop), 8088 | 198 | | 120 |
| EDIT, typing a line, 286 | 145 | | 56 |

Space Invaders' attract mode on the 286, as the app runs it (the
picture as a snapshot), takes 5,199 million of the Mac's instructions a
thousand frames, 6,608 on main: most of it is the 64 KB picture and the
AdLib each frame, not the CPU.

**On the board (779a89f6):** 3.08 million instructions a second (x1.25),
24.5 MHz 286; the whole frame 99-100 cycles an instruction, 98 of them
the CPU's loop; the profile now adds up (with its marks 168-173, a mark
13): fetch/decode 31-32%, execute 49-50%, flags 4%, memory 4%, loop
11%.

**Then (the third round):**

- **The threading was not there on the board.** GCC's cross-jumping
  folded every case's copy of the next instruction back into one shared
  jump (clang, in the Mac, had kept them). Now xt_cpu.c is compiled
  without it (`no-crossjumping`, `no-tree-tail-merge`): 90 jumps through
  the table in the loop's code instead of one.
- **SHL, SHR, SAR by one and MUL, IMUL leave their flags lazy** (their
  own kinds of lazy state), as ADD does: no read and write of FLAGS, no
  parity table, each its own case (D0, D1).
- **ModR/M's fields in registers**, not on the stack, and a direct
  address (`[disp16]`) without the table.
- **INC and DEC keep CF in the lazy result** (bit 31), and CF is found by
  a table of where each kind keeps it: no switch.

**On the Mac** (instructions an emulated one): the 22-byte loop 58.5 ->
45.1 (main: 166).

**On the board (26fa76e6):** 3.98 million instructions a second (x1.29;
x3.35 from the start), 32 MHz 286, 76-77 cycles an instruction, 76 of
them the loop. By opcode: `ADD BX,[9002]` 110, `MOV [9000],AX` 106, MUL
101, SHL 64, INC 54, LOOP 47, `ADD AX,BX` 45. A memory operand cost some
60 more than a register, while the parts' profile gave the reads and
writes themselves 4-9%: the address's way, not PSRAM (the PC's state,
8.5 KB, and its memory are in PSRAM, but the few lines a loop uses stay
in the cache).

**Then (the fourth round):**

- **One check between instructions.** Whatever is due after one (TF, an
  interrupt, the single step of the tests) moves the budget aside and
  leaves it 0, so `left <= 0` covers it all; next_rare puts it back.
- **A word's access, one compare:** each segment keeps the limit its
  window allows a word (0xFFFF, or 0 without a window) beside the
  pointer: no NULL check and no 0xFFFF constant.
- **The prefixes in one register** (the segment and REP), and the
  address's offset in 32 bits: no masks, and the segment no longer
  spilled to the stack.
- **The CPU's other functions in its section** (segment loads, the
  interrupt, the pages' slow way): the rare opcodes that took thousands
  of cycles on the board were mostly code fetched cold from PSRAM, and an
  interrupt taken after them counted with them.

**On the Mac** (instructions an emulated one): the 22-byte loop 45.1 ->
42.0 (main: 166).

**On the board (7a537250):** 4.30 million instructions a second (x1.08;
x3.6 from the start), 33-34 MHz 286, 71 cycles an instruction. The
opcode F1 that shows at some 8500 cycles is the BIOS's trap (F1 and a
byte, in the ROM's segment: `xt_bios_hle`), the timer's INT 8 18.2
times a second: its own work is a few words of the BDA; the rest is code
fetched cold (the ROM's stub, the BIOS in C, the PIC's EOI), some
0.04% of the core.

**Then (the fifth round): the blocks' order.** GCC puts the rare ways of
a function at its end; in a 56 KB function they are out of a
conditional branch's reach (4 KB), so each check became a branch over a
jump, taken on the common way: 782 of them in the loop. With
`reorder-blocks-algorithm=simple` they stay near their case: 115, the
common way falls through, and the loop is 4% shorter. GCC already
schedules for an in-order core (its default model, Rocket, single
issue).

**On the board (d00a7882):** 4.94 million instructions a second (x1.15;
x4.15 from the start), 38-40 MHz 286, 62 cycles an instruction. Still the
dearest: `ADD BX,[9002]` and `MOV [9000],AX`, some 60-68 cycles without
the mark.

**Then (the sixth round): the memory operands.**

- **ModR/M in two steps:** the fields first, the address only for a
  memory form. The busiest cases (the ALU's four ModR/M forms, MOV
  88-8B) split there, the register way and the memory way each its own
  code: the memory way reads and writes its operand straight, without
  asking the form again.
- **Fewer values held in registers:** the instruction's start is stored
  (one store an instruction) rather than kept in a register, and the
  segment of an address no longer goes to the stack and back on every
  memory operand. A word read is 32 bits and the start is kept in 32:
  no masks. The loop's code: 16,693 instructions, 17,347 before.

**On the Mac** (instructions an emulated one): the 22-byte loop 42.0 ->
40.4 (main: 166).

**On the board (5a19c670): slower,** 4.74-4.76 million instructions a
second against 4.93-4.95 (-4%), though the Mac gained. That round kept
the instruction's start in memory (a store each instruction) to free a
register; on the board the store cost more than the register it freed.

**Then (the seventh round):**

- **The instruction's start in a register again**, the rest of the sixth
  round kept (ModR/M's forms apart, the 32-bit word read).
- **The PC's state in internal RAM** (xt_t, 8.5 KB), tried and taken
  back: on the board 62.1-62.2 cycles an instruction in internal RAM,
  61.6-62.0 in PSRAM. Its few lines stay in the cache either way, so it
  stays in PSRAM (PSRAM first). This round, as a whole: 4.90-4.95 million
  instructions a second, d00a7882's again.

**The time, and the profile.** Every 5 s, beside the frames a second,
two lines. The first is the whole frame, the frames not profiled, by the
board's cycle counter (`mcycle`) an instruction: the plain loop's own
(two reads a run), the frame's events (the PIT, the keyboard, the sound
made a slice at a time), its end, the picture's snapshot, the sound out;
and the same by the clock:

    [dos] time (N k instructions, not profiled): T cycles an instruction:
          the CPU's loop L, the frame's events E, its end F, the picture P,
          the sound out S; by the clock C ns

The second: one frame in 64 runs a copy of the loop that marks where
each part begins (by turns with the third, below). What a mark costs is made up from the plain loop's
time over the same 5 s (the marked copy made as fast as the plain one),
not measured alone:

    [dos] profile (a frame in 64, N k instructions; with its marks R
          cycles an instruction, a mark M): fetch/decode %, execute %,
          memory %, flags %, I/O %, loop %

fetch/decode: the opcode, prefixes, ModR/M and immediates; execute: the
case's own work, the ALU, the jump to the case; memory: the data's reads
and writes and the stack; flags: worked out from the lazy state (a
conditional jump, ADC, PUSHF); I/O: ports, INT, the BIOS, the
exceptions; loop: between instructions (the count, the budget, the
interrupts). Those frames are left out of the "as fast as it goes"
speed's measure. The third line, from the other profiled frames: each
instruction timed start to start and added to its opcode (the last byte
of its prefixes; an interrupt taken after it counts with it), the ten
that took the most, their share and their cycles each:

    [dos] opcodes (a frame in 128, N k instructions; cycles an instruction):
          F7 22.1% 2.5, 03 20.7% 2.4, ...

In the Mac (`xthost -P`, every frame, a mark at its
cost alone) the loop above gives fetch/decode 29%, execute 47%, memory
5%, flags 3%, loop 17%. **To be measured on the board** with the same
`.COM`.

## Windows 3.x

Windows 3.0, 3.1 and 3.11 run in **standard mode** on the 286 (`WIN /S`;
enhanced mode wants a 386): DOSX, KRNL286, HIMEM.SYS, the VGA driver
(640x480, 16 colours), Windows's own serial mouse driver on COM1 and its
keyboard driver. Windows is not in the app: the user puts their own copy.

**Installing it**, with the 286, 1 MB of extended memory or more (the PC
tab) and VGA:

1. The six disks' images in `dos/` on the card; in the menu (Disks), the
   first in A:. At the prompt: `A:` and `SETUP`. Custom Setup (C) shows
   what it found: VGA, "Microsoft, or IBM PS/2" for the mouse (it is the
   serial one too), the keyboard.
2. When Setup asks for the next disk, change A: from the menu and press
   Enter. Setup's second half is Windows itself, already in standard mode.
3. Setup writes `C:\CONFIG.SYS` with `DEVICE=C:\WINDOWS\HIMEM.SYS`, but the
   app's FreeDOS reads `C:\FDCONFIG.SYS`: that line goes there (before the
   `SHELL=` line). And the `SMARTDRV` line Setup puts first in
   `AUTOEXEC.BAT` is better taken out: its write-behind cache can keep
   writes from reaching the card when the app is closed.
4. `WIN /S`.

Idle, Windows doesn't halt: its kernel loops calling INT 2Fh AX=1689h.
The app takes that call as a HLT (the CPU asleep until the next
interrupt), so an idle Windows leaves the board alone.

Or the same folder (`C:\WINDOWS`) installed elsewhere, copied to the
card's `dos/c/`, with the two files as above.

**Checked in `xthost`** with the user's Windows 3.11 (the retail disks):
Setup from A: (the disks changed as it asked), its Windows half, HIMEM.SYS
3.07 (A20 by port 92h, the HMA), and `WIN /S` to the Program Manager in
3 s of the emulated PC at 39 MHz (20 million instructions), the board's
"as fast as it goes" rate; the mouse and the keyboard in it, Solitaire.
What it took: the CMOS's shutdown byte 09h (how DOSX comes back to real
mode: a triple fault, then the BIOS's block move return), and a bug of the
folder disk, found here: a file changed in place (Setup writes the
owner's name into `USER.EXE`) went back to the card as zeros except for
the bytes changed, so Windows would not start ("Error loading
USER.EXE"). Any program that rewrote part of a file lost the rest.

Its start, measured in `xthost` (`tools/xt_ipprof.c` samples where the
guest runs): 60% of its instructions are in real mode, a third of them in
FreeDOS's kernel reading files; DOSX comes back to real mode 900 times
(a #GP, then a triple fault), and each of those threw the rest of the
CPU's slice away until it was kept (3.3 s to the Program Manager at
39 MHz, 2.8 now; 11.5 s at 8 MHz, the board's rate in Windows, 11.1).
The folder disk reads its files 32 KB at a time (86 reads of the card for
the 1693 sectors Windows reads to start, not 1693).

## ELKS

ELKS (Linux for the 8086 and the 286, GPL) boots from its own images, as
any other disk: not in the app; the user puts them in `dos/` from ELKS's
releases (github.com/ghaerr/elks). A floppy (`fd1440-minix.img`, any
`.img` up to 2880 KB) goes in A: with "boot from A:" in the menu; a hard
disk (`hd32mbr-minix.img`, an `.img` above that) in C:. Both read 32 KB
at a time from the card, and what ELKS writes goes back to the image.
Checked with 0.9.2 in `xthost` and in the simulator's app, on the 8088
(14 s to the login at 4.77 MHz) and the 286 (2 s; with extended memory its
kernel goes to the HMA): the login (`root`), the shell, `ls`, `ps`, `df`,
a file copied and compared, written and read again in the next boot.

## Tested

- The CPU against SingleStepTests' 8088 suite (MIT): 2.9 million tests,
  all pass but the flags an 8088 pushes on a divide error (undefined).
- The 286's protected mode and the AT's memory with `tools/pmtest.s`
  (PMTEST.COM, built by `tools/pmtest.sh`; `tools/pmcheck.py` reads its
  46 results): INT 15h 87h and 88h, A20 both ways, a GDT and an IDT, the
  extended memory through a descriptor, #DE #UD #GP #NP #SS with their
  error codes, LAR LSL VERR VERW, ring 3 by IRET, a call gate to ring 0
  with a parameter copied and RETF to ring 3, INT through a ring 3 trap
  gate (the stack from the TSS), CLI at CPL 3 (#GP) and with IOPL 3, a
  conforming segment, an expand-down one, a task switch and its IRET,
  IRQ 0 through the IDT, the way back by the 8042 (CMOS 0Ah, 40:67), a
  triple fault and the same way back, LOADALL from real mode, a near jump
  past a code segment's limit (#GP), the RTC's periodic IRQ 8 with its
  own INT 70h, INT 15h 89h and the reset back. All pass, in `xthost` and
  in the simulator's app; the first 40, also on the board.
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
- Windows 3.11 in standard mode, the user's copy (above).
- ELKS 0.9.2 from a floppy and a hard disk image (above).
- Not yet: Windows on the board, FreeDOS's own XMS driver (HIMEMX wants a
  386; Windows's HIMEM.SYS does it), and 386 programs (FreeDOS's own games
  repo is mostly DJGPP/DPMI ones).

## Files

| | |
|---|---|
| `main/xt.h`, `xt_*.c` | the PC: CPU, machine, BIOS, video, disks, folder, sound, OPL2, fonts |
| `main/xt_pm.c` | the 286's protected mode: descriptors, gates, tasks, exceptions, LOADALL |
| `main/xt_exec.inc` | the CPU's loop, in `xt_cpu.c` twice: plain and with the profile |
| `main/ds.h`, `ds_*.c`, `dos.c` | the app: card, worker, picture, keyboard, screen, menu |
| `freedos/` | FreeDOS's files (`tools/mkfreedos.py`), into C by `freedos.cmake` |
| `tools/xthost.c` | the PC in the Mac: boots, types, mouse, screenshots, WAV, the profile (`-P`) |
| `tools/xtcpu_test.c`, `sst_conv.py` | the CPU against SingleStepTests |
| `tools/pmtest.s`, `pmtest.sh`, `pmcheck.py` | the 286's protected mode and the AT's memory, from DOS |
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
