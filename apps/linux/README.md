# Linux

A RISC-V computer emulated on the board that boots a real Linux, with an
MMU and virtual memory, to a shell on its console. Id `demo.linux`. The
follow-up to the old computers of 0.40 (DOS with FreeDOS and Windows 3.11,
the Amiga, the C64...): what the board can do with a modern operating
system.

- **The machine** (`core/`): one 32-bit RISC-V hart, RV32IMA, in supervisor
  and user mode with Sv32 paging; the SBI below the kernel answered in C;
  a PLIC; a 16550A serial port; virtio-blk, virtio-net and virtio-console
  over MMIO; a Goldfish RTC. After semu (sysprog21/semu, MIT): its machine, this app's
  interpreter.
- **The guest** (`tools/buildroot/`): Linux 6.12 LTS with a config of its
  own (`board/linux.fragment`, as little as boots this machine), musl and
  busybox, htop, sl and ascii-invaders, built with buildroot to fit the
  board's memory: it boots in 8 MB. An ext4 disk of 32 MB, with its
  journal, so the app closing without saving (or the board losing power)
  leaves it whole.
- **The app** (`main/`): the systems on the card, the console (an xterm
  with 256 colours, the SSH client's terminal), the keyboard with Ctrl,
  Esc, Tab and the arrows, the menu, and the machine kept on the card
  when the app closes, to carry on where it was.

## Why semu

| | MMU | the CPU | Linux | the devices | for this board |
|---|---|---|---|---|---|
| **semu** (chosen) | Sv32 | RV32IMA, S and U mode, SBI in C | 6.x, a stock kernel | PLIC, 8250, virtio-blk/net/rng/gpu... | small (2000 lines for the hart), C, MIT, and a 32-bit guest's pointers and pages are half a 64-bit one's |
| mini-rv32ima | none | RV32IMA in M mode | nommu Linux | a UART, a timer | simpler and faster, but no MMU: no fork, no real processes; not "a real Linux" |
| TinyEMU | Sv39/48 | RV64GC with FPU | 64-bit Linux | virtio, a framebuffer | a 64-bit hart with an FPU and compressed instructions, emulated on a 32-bit core: every register and address twice the work, and twice the memory |

semu runs the kernel in S mode directly, with the SBI in the emulator,
so there is no OpenSBI to emulate in M mode, and the guest is the most
ordinary RISC-V Linux there is. Its devices and its semantics (what each
CSR does, the traps, the page walk with its A and D bits, SUM and MXR)
were taken as they are; the interpreter is this app's own, written for
the board's core (below), and the devices too, smaller: a 16550A with a
FIFO instead of semu's plain 8250 (sixteen characters an interrupt, not
one), the device tree made at run time (no dtc), no SMP.

## On the card

```
apps/linux_p4.pak         the Store's pack (kernel and disk, 7 MB: the disk's
                          zero blocks left out), parts .1, .2... if over 7 MB
linux/p4os/Image          the kernel (4 MB)
linux/p4os/rootfs.ext4    its disk (32 MB): what Linux saves stays here
linux/p4os/name           what the list calls it
linux/p4os/cmdline.txt    the kernel's command line (optional)
linux/p4os/state.bin      where it was left, while the app is closed
```

The first time the app opens it puts the pack's system in `linux/p4os/`
(14 s on the board: the disk is 32 MB to write). A newer pack replaces the
kernel and keeps the disk, which is the user's. When the newer pack brings
another disk (the pack says which, `disk.ver`, a CRC of it; the folder
keeps which one it has, `.diskver`), the list offers it: "Usar el nuevo"
puts it in place and keeps the user's as `rootfs.ext4.old` (one, the
last), "Seguir con el mío" keeps the user's and does not ask again for
that disk. A snapshot of the old disk is dropped with it.

Tried in the simulator as it happens: an old install (its disk with
buildroot's slow boot and a `/root/notas.txt` of the user's, no
`.diskver`), the new pack in `apps/`, the app opened: the kernel updated,
the offer, "Usar el nuevo", the new disk booting with the short `rcS` and
`ping` and `wget` to 10.0.2.2 at its first prompt; `rootfs.ext4.old` still
has the notes.

What the user saved on the old disk stays in `rootfs.ext4.old`, an
ordinary ext4 image: a computer reads it (`debugfs`, or mounted with a
loop device on Linux; `rootfs.ext4.old` renamed to `rootfs.ext4` boots it
again, too). Better, and left for later: the machine with a second disk
(`/dev/vdb`, a second virtio-blk), the old one attached to it the first
time the new one boots, and its `rcS` copying the old `/root` across
before the prompt. Any folder of `linux/` with an `Image` is a
system in the list: another kernel and disk can be put next to it, as
long as they are for this machine (RV32IMA, no compressed instructions,
no FPU; the devices above, from the device tree).

## Using it

- **The list:** a tap on a system boots it, or brings it back where it
  was ("Sigue donde quedó"). Under them, the settings: the machine's
  memory (automatic: what PSRAM has free, less 3 MB, 16 MB at most; or 8
  to 32 MB),
  the keyboard on the screen (without a real keyboard, always, never), the
  letters' size, and keeping where it was.
- **The console:** Linux logs in as root on the serial console by itself.
  The bar on top says how the boot goes, then the instructions a second.
  A tap on the terminal shows or hides the keyboard; a finger dragged goes
  back through what scrolled past. A USB or Bluetooth keyboard types
  straight in. The shell's console is the machine's virtio console
  (`hvc0`; the kernel's own lines still come by the UART, `ttyS0`, to the
  same terminal; on a disk from before 0.42 the shell is there too, so the
  keys go to `hvc0` once something was written to it, and to the UART until
  then): the app gives it the terminal's size, and when the board
  turns (or the keyboard comes up) the new size goes to the guest as a
  config change, which Linux's hvc driver turns into the tty's window size
  and a SIGWINCH. `top`, `htop` and `vi` redraw themselves at once, even in
  the middle of a command (`stty size; sleep 4; stty size` gives `41 65`
  then `21 116`); coming back from a snapshot the size is given again.
  What scrolled past keeps the width it was written at.
- **The menu** (the bar's dots, or the board's BOOT button): save and quit,
  restart, power off without saving.
- **Going back** saves the machine and returns to the list: the RAM's
  pages that are not all zero, the hart, the devices and the console's last
  16 KB (shown again when it comes back). The guest's clock stops while it
  is on the card.
- **The network:** the guest's `eth0` is on a network of its own,
  10.0.2.0/24, as QEMU's user networking: 10.0.2.15 by DHCP, the gateway
  10.0.2.2, the name server 10.0.2.3. Nothing goes out as Ethernet: the
  app takes the guest's packets apart and does them with the board's own
  sockets (`main/lnx_net.c`): TCP (a connection of the board's for each of
  the guest's), UDP, DNS to the board's name server, `ping` through the
  board's. 10.0.2.2 is the board itself: `wget -O - http://10.0.2.2/api/info`
  reads its portal. Nothing reaches the guest from outside.

## Speed

The interpreter is written for the board's core, an in-order RV32 at
360 MHz, with what DOS and the Amiga measured there
(`apps/dos/README.md`, "Speed"; `apps/amiga/README.md`):

- **One function runs the instructions, threaded** (`core/rv32_cpu.c`):
  each case ends with its own copy of the next instruction's start and of
  the jump through the table (GCC's labels as values; `no-crossjumping`
  and `no-tree-tail-merge` so GCC keeps them apart, and
  `reorder-blocks-algorithm=simple` so the rare ways stay within a
  branch's reach). The table is indexed by the opcode and funct3 together
  (1024 entries): ADDI, LW, BNE, SLLI... each reach their own code in one
  jump. Without compressed instructions every instruction is one aligned
  word.
- **The code through one pointer:** the current page's bytes in the host's
  memory. The next instruction is a compare with the page's end; a branch
  within the page a subtraction and a mask; leaving the page looks up a
  small TLB for fetching.
- **Instructions counted on taken jumps** and at a page's end, as the
  distance from where the straight run began, not one by one.
- **A software TLB for loads and stores,** 512 entries of 16 bytes (and
  256 for fetching), reading
  and writing sharing one (the same page, so the same host address; a tag
  each), in three sets: user mode, supervisor, and supervisor with SUM
  (the kernel reaching user pages). Switching mode or SUM changes the set,
  not its entries; only a new page table or SFENCE.VMA empties them. A hit
  is a shift, a mask, a compare of the address with its low bits (so a
  misaligned access misses) and the access itself.
- **The rare ways out of the common one:** TLB misses, misaligned
  accesses (done byte by byte, not trapped), the devices, CSRs, SRET,
  ECALL, the atomics, all call out and come back through the fetch.
- **Hidden symbols:** the app's and the machine's functions and state are
  hidden in the `.so` (no GOT, no PLT between them); the loop and what it
  calls on its common ways are together in `.text.rv32_hot`.
- **Sleeping in WFI:** an idle Linux waits for an interrupt; the worker
  sleeps until the timer is due or a key comes. Linux runs at 100 Hz with
  the tick stopped when idle.
- **State in PSRAM,** as everything else: the hart and its TLBs are 14 KB,
  the few lines a loop uses stay in the cache.
- **The RAM in 1 MB pieces** (`RV_CHUNK`), each wherever PSRAM had room,
  with a table: on the board, once the app was open, the largest free
  block was 6.6 MB with 15 MB free in all, and 8 MB in one piece failed.
  A page is always within a piece, so the TLBs (a page's host address)
  pay nothing; the devices' buffers that cross two pieces are copied
  (`rv32_ram_read`/`_write`). It is taken first, before the network, and
  the app has `AOS_APP_FLAG_BIG` and lets the wallpaper's photo go.

The log says, every 5 s, the instructions a second (and those of the time
it was busy), the core's load and how far the boot is:

    [linux] 9.85 M instructions/s, cpu 100% (9.86 M/s busy), booting 12.0 s,
            user mode at 8.1 s; traps 1250, irqs 1250, tlb misses 10359,
            mmio 0, wfi 0

and once each: when user mode began, when the prompt came, how long a
snapshot took. Until the prompt, the kernel's own lines go to the log too
(`[linux] | ...`).

**On the Mac** and **on the board:** see "Measured" below.

## How it is made

```
core/rv32.h          the machine: its state, its API
core/rv32_cpu.c      the hart: the loop, the TLBs and the page walk, the
                     traps, the CSRs, the atomics
core/rv32_dev.c      the SBI, the timer, the PLIC, the UART, the RTC, the
                     registers' map
core/rv32_virtio.c   virtio over MMIO: the disk and the network
core/rv32_fdt.c      the device tree
main/linux.c         the app
main/lnx_ui.c        the screens
main/lnx_run.c       the machine in the worker; snapshots
main/lnx_net.c       the guest's network through the board's
main/lnx_pack.c      the Store's pack onto the card
main/lnx_files.c     the card and the settings
main/lnx_term.c, lnx_view.c, lnx_kbd.c   the SSH client's terminal
tools/rvhost.c       the machine on the Mac, to try and measure it
tools/mkimage.sh     the guest, built with buildroot in a Linux VM
tools/mkpak.py       the pack from the guest's folder
tools/buildroot/     the guest's buildroot tree (defconfig, the kernel's
                     config, the overlay)
```

**On the Mac:**

```
cc -O2 -o rvhost apps/linux/tools/rvhost.c apps/linux/core/rv32_*.c
rvhost -k Image -d rootfs.ext4 -m 12          # the console is this terminal; Ctrl-] quits
rvhost -k Image -d rootfs.ext4 -m 12 -w "# " -s 'uname -a\n'   # timed, scripted
```

**The guest:** `tools/mkimage.sh` (needs `limactl` and a VM named
`p4linux` with `~/p4os-linux` mounted; `setup` once), then
`tools/mkpak.py ~/p4os-linux/out/p4os apps/linux/build/linux_p4.pak`.

## The guest

Built by buildroot 2026.02.3 from `tools/buildroot/configs/p4os_rv32_defconfig`
(RV32IMA, ilp32, musl), with the kernel's config made from
`board/linux.fragment` by `allnoconfig` (`mkimage.sh config`) and kept as
`board/linux.config`. The console logs root in (`/sbin/autologin`), the
profile sets the size and a prompt in colour; `eth0` is 10.0.2.15,
set in `rcS` (the app's network gives that by DHCP too).

| | version | licence | source |
|---|---|---|---|
| Linux | 6.12.91 | GPL-2.0 | https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.12.91.tar.xz |
| BusyBox | buildroot 2026.02.3's | GPL-2.0 | https://busybox.net/downloads/ |
| musl | 1.2.6 | MIT | https://musl.libc.org/releases/ |
| ncurses, htop, sl, ascii-invaders | buildroot 2026.02.3's | MIT-like, GPL-2.0, ... | buildroot's `package/` |
| the rest | | | buildroot's `legal-info` (`mkimage.sh out` writes its manifest) |

The pack is GPL software and goes with these sources: buildroot downloads
each from its upstream, and `make legal-info` in the VM gathers them all
with their licences (`$O/legal-info/`).

## Measured

**On the Mac** (an M2, `tools/rvhost.c`, the guest built here, 9 MB of
RAM, the host's instructions counted by the processor with
`/usr/bin/time -l`, since the times vary with the Mac's load):

| | instructions | Mac's instructions an emulated one | time |
|---|---|---|---|
| the kernel, to user mode | 19 M | | |
| to the prompt (init scripts, DHCP, login, the profile) | 118 M, now 91 M | 26.7 | 0.33 s (355 M/s), now 0.25 s |
| a shell loop of 20,000 turns (`while [ $i -lt 20000 ]`) | 385 M | | 1.46 s (264 M/s) |

The first runs gave 3.2 M TLB misses to the prompt; nearly all were the
kernel's probe of misaligned accesses (a quarter of a million, each done
byte by byte). The kernel goes without it
(`CONFIG_RISCV_SLOW_UNALIGNED_ACCESS`) and a misaligned access within a
page is one translation: 0.65 M misses. A bigger TLB (1024 or 4096
entries) changed nothing; the misses that are left come from new address
spaces, which keep the kernel's global pages.

**On the board** (551bffdd, 2026-12-12, the RAM in pieces, 12 MB):

- the prompt 20.2 s after power on, user mode at 4.3 s (the kernel's
  4 MB read from the card and its 19 M instructions);
- idle at the prompt: 0.04-0.06 M instructions a second, 1% of the core,
  some 100 WFI a second;
- `sl` running: 7.5-7.9 M instructions a second while busy, **46-48 of
  the core's cycles an instruction** (the loop, its I/O included), 63-69%
  of the core (the rest asleep between the train's frames); 7-10 k TLB
  misses and 3-4.5 k device accesses a second, at a few hundred cycles
  each under 1% of the core either;
- during the boot, windows of 1.8 M a second at 199 cycles an
  instruction with few TLB misses: the disk (the card's reads happen
  inside the loop, when the guest notifies the disk).

**Then:** the boot does less (no syslogd, klogd, sysctl, crond, modules
nor random seed; root's shell without login): 118 -> 91 M instructions to
the prompt. The disk does not seek when a request follows the last one (a
seek backwards on FAT walks the file's chain of clusters from its start),
the kernel is read straight into the RAM's pieces 256 KB at a time, and
the 5 s line says the disk's time, requests, seeks and KB, and the
instructions a second without the disk's time.

**Then (the TLB):** the board's next run (0246a01b: the prompt at 18.9 s,
47-48 cycles an instruction, the disk light) left 205-223 thousand TLB
misses each 5 s as the largest thing. Counted on the Mac, two thirds of
the data misses to the prompt were **the atomics** (LR, SC, AMO: the
kernel's spinlocks and counters), which walked the page tables every
time, never looking at the TLB; now they go through it (the reservation
by the virtual address), and data misses to the prompt went from 481 k
to 91 k. The fetch TLB of 64 entries missed some 200 k times to the prompt
(and 265 k in 60 M instructions of a shell loop: its code is many pages);
with 256, about 30 k. The data TLB went to 512 entries (57 k). The three
sets are 30 KB of PSRAM. The log's TLB misses count the fetch's too now.

**Then (the boot itself):** the board's run of e955d6e7 (32-42 k TLB
misses each 5 s, the prompt at 18.5 s at 7.5 M a second) still had its
old disk, with buildroot's boot. On the Mac, an instruction count at
each of the console's lines showed where the 91 M went:

| | before | after |
|---|---|---|
| the kernel: BLAKE2s's self test at boot | 8 M | 0 (`CONFIG_CRYPTO_MANAGER_DISABLE_TESTS`) |
| the kernel, all of it | 19.5 M | 11.1 M |
| udhcpc's first `getrandom()`, the kernel making entropy from the timer's jitter | ~9 M | 0: random bytes from the host in `/chosen/rng-seed` (`aos_hal_random`), which Linux credits |
| udhcpc's script, deconfig and bound | ~18 M | 0: the address is the app's own network's, always 10.0.2.15, set in `rcS` |
| buildroot's inittab, a process each sysinit line | | one `rcS` |
| **to the prompt** | **91 M** | **34.6 M** |

At the board's 7.5 M a second, some 5 s after the kernel is read (0.5 s).
Run that slow on the Mac (`rvhost -l 7.5`, the clock against the
instructions): the prompt at 5.0 s, nothing of it waiting (no timer,
retry nor sleep on the way). `quiet` on the kernel's line would save 0.4 M
instructions (0.05 s): its lines stay on the screen.
The CPU's load in the log is the time in the loop: WFI's sleep is not in
it.

**In the simulator:** the whole app (the pack onto the card, booting,
the console, DHCP, ping and wget through the network, saving and coming
back with the screen as it was, lying down).

## Not yet

- Swap on a second disk, for bigger programs than 8-14 MB hold.
- A disk bigger than 32 MB (`resize2fs` in the guest, or a pack with more).

## Licences

The app is MIT, as the repository. The machine (`core/`) follows semu, MIT
(`core/LICENSE.semu`). The guest (the pack) is Linux and BusyBox (GPL-2.0)
and the rest of buildroot's packages, each under its own licence.
