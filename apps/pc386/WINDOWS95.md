# Installing Windows 95 on PC 386

*[En castellano](WINDOWS95.es.md)*

From your own Windows 95 CD to Windows running on the board, step by step,
for somebody who never installed it. Nothing of Windows comes with P4OS, and
nobody can give it to you here: you need **your own CD and its product key**.

> **How far this has been tried** (2026-12-25). One edition: Windows 95
> OSR 2.5, in English, from a CD that boots. With other editions and
> languages it may work or not. With this guide it was installed **once on the
> board**, from the empty disk to the desktop with sound, with no cuts and no
> errors, and once more in P4OS's simulator. The long times (the copy, the
> first start, the total) are those of that one installation on the board:
> yours may differ. Those of each step up to the copy are worked out.

## What you need

- The **CD of Windows 95** and its **product key** (on its case or on the
  certificate that came with it). The installer asks for it.
- A computer with a CD drive, to make an image of the CD.
- The board, with a **microSD card** that has **1.2 GB free**: some 600 MB of
  the CD and 500 of the PC's disk.
- The board **plugged in to a power supply**. Not on its battery alone: this
  takes some two hours, and a power cut in the middle is a PC switched off in
  the middle. A 10,000 mAh power bank, half charged and with the brightness at
  20 to 30 %, was enough.
- A USB or Bluetooth keyboard and mouse help, but the screen's are enough.

**What the app brings**: the PC, its BIOS, the empty disk already formatted,
and the floppy for a CD that doesn't boot. **What it doesn't**: Windows, its
key, or a Microsoft boot floppy.

## Before you start: leaving it alone

- While the PC is on, the app keeps the screen on and the board doesn't lock
  itself.
- **A notification or a phone call pauses the PC**, and so does the app's
  menu. When it goes away the PC goes on from where it was; a call's screen
  waits until you answer it, reject it, or the phone gives up.
- **Quit**, in the menu, switches the PC off, like pulling the plug. So does
  cutting the board's power. The board's BOOT button only opens the menu.
- So that nothing cuts in meanwhile, silence the notifications: slide
  down from the top to open the panel, and touch the moon button. Calls may
  ring all the same.
- If you opened the app's menu, **Continue** goes back to the PC.
- Don't open other apps until you are done.

## The keyboard and the mouse on the screen

A real keyboard and mouse are the PC's own. With a finger:

- **Moving the pointer**: slide the finger on the PC's screen, as on a
  laptop's touchpad. Slowly, to aim; fast, it goes further. What points is the
  tip of the arrow. If you can't see it, it is at an edge.
- **Don't rest the finger before sliding**: still for a moment, it is the left
  button held down, to drag things.
- **Clicking**: with the pointer where you want it, a short tap anywhere on the
  PC's screen. The click falls where the pointer is, not where you tap.
- The **Mouse** button changes the keyboard for a larger pad that does the
  same, with buttons **Left** and **Right**.
- **Alt and a letter**: in **Keyboard**, tap **Alt**, let it go (it stays lit)
  and tap the letter. For a capital, the same with **Shift**.
- **PgUp** and **PgDn**, at the bottom right, go a page up and down.

## 1. The image of your CD

An image is one file with everything the CD has. Its name must end in
`.iso`: call it `win95.iso`.

**On a Mac.** (Tried with the same CD: the image comes out byte by byte.)

1. Put the CD in. Its icon shows up on the desktop.
2. Open **Disk Utility** (in Applications, Utilities) and click on the CD, in
   the list on the left.
3. In the menu bar, **File, New Image, Image from "..."**.
4. In **Format**, choose **CD/DVD master**. Save it.
5. The file ends in `.cdr`. Change its name to `win95.iso`, and accept the
   change of extension.

**On Linux.** (Not tried by us.)

1. Put the CD in.
2. In a terminal: `dd if=/dev/sr0 of=win95.iso bs=2048 status=progress`

**On Windows.** (Not tried by us.) Windows can open an image but not make
one: it takes a free program, such as InfraRecorder or ImgBurn.

1. Put the CD in.
2. In ImgBurn, choose **Create image file from disc**. In InfraRecorder,
   **Read Disc**.
3. Choose a folder, name it `win95.iso`, and start.

**Check it**: the file is hundreds of MB, and double-clicking on it opens a
CD with a folder called **WIN95**. If that folder isn't there, this isn't the
CD of Windows 95.

## 2. The image to the card

1. Open **PC 386** once on the board, and leave it: it makes its folder on the
   card. Then switch the board off and put the card in the computer.
2. Copy `win95.iso` into the folder **pc386** of the card.
3. Eject the card, put it back in the board and switch it on.

It can be done over Wi-Fi from the portal, but it is slow: 600 MB take about
half an hour, against a few minutes in a card reader.

## 3. The disk and the CD

1. Open **PC 386**. It says there is no disk in.
2. Touch **Disks**, under the PC's screen.
3. Go down to **Create an empty disk** and touch **500 MB**, only once. It
   takes some seconds and the menu goes back to the top: in **Drive**, **Disk
   1**, it says `disco1.img` in big letters. It is in.

   <img src="../../docs/img/pc386-guide-1.png" width="300" alt="The Disks tab, further down: Boot first from, with Disk chosen; Create an empty disk, from 1.44 MB to 1 GB; and Install Windows 95">

   250 MB is enough if the card is short of room and your CD boots by itself;
   if it doesn't, it takes the 500. 50 MB is not enough.
4. At the very top, in **Drive**, touch **CD**. (There is another **CD** further
   down, in **Boot first from**: not that one.)
5. Touch **win95.iso**. Its name stays in big letters.

   <img src="../../docs/img/pc386-guide-2.png" width="300" alt="The Disks tab: in Drive, CD is chosen, and win95.iso among the CDs">
6. Under it, **Boot first from** must be on **Disk**. It is, unless you
   changed it. Leave it so, now and after installing, and leave the CD in too.
7. Touch the tab **PC**, and there **Power cycle**.

   <img src="../../docs/img/pc386-guide-3.png" width="300" alt="The PC tab: Continue, Restart, Power cycle, highlighted, and Quit">

## 4. The installer, up to the licence

The PC shows some white letters (`SeaBIOS`, `Press ESC for boot menu`): there is
nothing to press. It finds nothing on its disk and goes on to the CD:
`Starting Windows 95...`

1. Some lines about the CD go by. In under a minute there is a blue screen,
   **Microsoft Windows 95 Setup, Welcome to Setup**. Press **Enter**.

   If it says `No bootable device` instead, your CD doesn't boot by itself: go
   to [the CD that doesn't boot](#the-cd-that-doesnt-boot).
2. Some lines, the last of them "To continue, press ENTER": it is going to
   check the PC. Press **Enter**. The check goes by, then "Copying files needed
   for Windows Setup...": a minute and a half in all.
3. A dark blue picture with a small window, **Welcome to Windows 95 Setup!**
   Press **Enter**, which is its **Continue** button. (The "30 to 60 minutes"
   it speaks of are for a PC of the time. Here it takes nearly two
   hours.)
4. "Setup is now preparing the Windows 95 Setup Wizard", with a bar. It takes
   some **7 minutes** and stays still at times: at 21 % it has been over 3
   minutes. Leave it. Now and then the app's **Disks** button turns orange and
   says **Saving**: it is the PC writing to the card, and it will go on so.
5. **Software License Agreement**, the **licence**. Read it: **PgDn** goes down.
   Don't use Enter here. **Yes** (a click, or Alt and Y) accepts it, and the
   installation goes on; with **No** it ends there.

From switching it on to the licence there are some **9 minutes**. Up to the
start of the copy, on the board, it was **18**, counting the time to read,
answer and type the key.

## 5. The questions

1. **Windows 95 Setup Wizard**, with the three parts of the installation.
   Press **Enter**, which is **Next** here and in all the pages that follow.
2. **Choose Directory**: `C:\WINDOWS` is marked. **Enter**.
3. **Preparing Directory**. It works by itself for some **3 minutes**. While
   **Next** is gray there is nothing to press: Enter would be **Cancel**. If
   it asks whether to leave, say no.
4. **Setup Options**: **Typical** is marked. **Enter**.
5. **Certificate of Authenticity**: your **product key**. Type the numbers one
   after another, without the dashes: it goes from one box to the next by
   itself. Then **Enter**. If it stays on the page, some number is wrong: click
   on its box, clear it with the backspace key and type it again. (Only a key
   of this form has been tried: `12345-OEM-1234567-12345`.)
6. **User Information**: type a name, whichever, and **Enter**. The company
   can stay empty.
7. **Analyzing Your Computer**, with a list of two boxes. **Mark "Sound, MIDI,
   or Video Capture Card"**, with a click on its little square, and see that it
   stays ticked: that is what makes Windows have sound. Leave **Network
   Adapter** without a mark: this PC has none. **Enter**. It looks for some **2
   minutes**, with a bar. Press nothing meanwhile: Enter would be **Cancel**.
   The page says to switch the PC off if the disk is still for a long time: wait
   20 minutes before that.
8. **Windows Components**: "Install the most common components" is marked.
   **Enter**.
9. **Startup Disk**: this one has to be changed. Click on **No, I do not want
   a startup disk** (or Alt and N) and then **Enter**.
10. **Start Copying Files**. **Enter**, and there are no more questions for a
    long time. First it stays about **a minute and a half** at "preparing to
    copy files", with no bar and without touching the disk: it hasn't hung.

## 6. The copy

A bar at the bottom goes from 0 to 100 %, with pictures that tell what
Windows does. On the board it took **72 minutes**: this is the moment to leave
it alone, plugged in. **Press no key while it copies**: Enter would be **Exit**.

**The bar doesn't go evenly, and that doesn't mean it hung.** It starts fast, at
15 % it seems to slow down, and from 80 % on it goes slowly again. This is how it
went on the board:

| Minute | 1 | 2 | 5 | 18 | 32 | 46 | 69 | 72 |
|---|---|---|---|---|---|---|---|---|
| Bar | 5 % | 15 % | 17 % | 33 % | 60 % | 80 % | 98 % | end |

At the end there is **Finishing Setup**. It says to remove the disks: there is
no need, leave the CD in. Press **Enter**, on **Finish**. It
may say "Setup detected a disk in your floppy disk drive": there is no need
to do anything, **Enter** again. The PC restarts by itself.

## 7. The first start

1. It says `Starting Windows 95...` and then shows the clouds. It takes some
   **15 minutes** in all, without asking anything:
   - The first **11** or so are a blue and black background with the hourglass
     and **the picture still**. It is working with the disk: leave it.
   - Only then comes a list that goes on by itself: the Control Panel, the
     Start menu, the help.
2. **Date/Time Properties**, with a map: the little arrow of the list above it
   opens the list, and those at its side go up and down. Choose your time zone
   and press **Close**; there is no need of **Apply**.
3. **Add Printer Wizard**: click on **Cancel**. Don't use Enter here: it is
   **Next**.
4. "Setup has finished configuring your system. You must restart your
   computer": **OK**. It restarts once more. From the map to the desktop there
   are less than 5 minutes.
5. The desktop, with **Start** below and a small **loudspeaker** beside the
   clock. Windows 95 is installed.

Now shut it down once, as said in [every day](#every-day), and make a
[copy of the disk](#every-day): with it you never have to go through this
again.

In all, from switching it on to the desktop, on the board it was **1 hour and 50
minutes**. That is one installation: count on some two hours, and don't worry if
yours takes longer.

## The CD that doesn't boot

Many Windows 95 CDs came with a floppy, because the CD alone didn't start.
You don't need that floppy: the app brings one of its own, with FreeDOS and a
program that copies the CD's **WIN95** folder to the hard disk and starts the
installer from there.

1. Do all of [the disk and the CD](#3-the-disk-and-the-cd), if you haven't
   yet. With this way the disk must be of **500 MB**: the copy stays in it.
2. In **Disks**, **Drive**, touch **Floppy**, and then **p4os/cdsetup.img**.
3. In the tab **PC**, touch **Power cycle**.
4. The PC tries the disk, then the CD, and then starts from the floppy. It
   asks `Start now[Y,N]?` Press **Y**.
5. It counts the files as they go: `57 of 216`. It should take some 6
   minutes with 130 MB. If it is cut, do steps 3 and 4 again: it goes on from
   the file it was at.
6. The installer starts by itself, on a black screen: go on from step 2 of
   [the installer](#4-the-installer-up-to-the-licence).

This has been tried up to the licence, with an OSR 2.5 CD made not to boot.
If the program says `The CD has no folder WIN95`, it isn't a Windows 95 CD.

## Every day

**Switching it off.** Always from Windows: **Start**, **Shut Down** (not
**Suspend**, right above it), and **Yes**: "Shut down the computer" is already
marked. In some seconds the PC switches itself off and the app says
"The PC switched itself off". Only then leave the app.

**Switching it on.** It switches on when PC 386 is opened. If the app is open
and the PC off: **Menu**, **PC**, **Power cycle**.

**If it was cut** (the battery, the power, Quit by mistake): switch it on
again. Windows runs **ScanDisk** by itself, some 2 minutes, and goes on.

**A copy of it all.** With Windows shut down and the board off, put the card
in the computer and copy `pc386/disco1.img` somewhere else. That file is the
whole PC. To go back, copy it over the other. It has your product key inside:
don't give it to anybody.

**Floppies.** Windows sees the drive only if there was a floppy in it when
the PC was switched on. An empty one will do: in **Create an empty disk**,
**1.44 MB**.

## If it was cut in the middle of the installation

Nothing is lost but time. Switch the PC on again, with **Boot first from** on
**Disk**, as always.

- **Before the copy ended**, it starts from the CD again, at the blue
  **Welcome to Setup**:
  1. Press **Enter** as the first time. ScanDisk finds the traces of the cut:
     choose **Save** (Enter), and when it offers an undo disk, **Skip Undo**
     (the letter S).
  2. **Welcome** and the licence come once more.
  3. **Safe Recovery**: "Use Safe Recovery" is marked. Leave it and press
     **Enter**.
  4. The same questions, but fewer: it doesn't ask for the directory nor look
     for the sound card again. It does ask for the **product key**, your name
     and the **startup disk** (choose No, as before).
  5. The copy. It goes over the files from the beginning, so count on nearly
     the whole time again. From there on, all is
     [as in the first start](#7-the-first-start).
- **After the copy**, during the first start, the disk is the one that starts,
  and Windows should go on by itself.

The first case has been tried with two cuts, at some 40 % and 80 % of the copy:
both ended in the desktop, with sound. The second has not been tried. If
something goes wrong with either, the way out is a new disk of 500 MB, from
[the disk and the CD](#3-the-disk-and-the-cd). The old one can be deleted from
the card.

## If Windows has no sound

If the sound card's box was left without a mark there is no loudspeaker by the
clock. With `win95.iso` in its drive:

1. **Start, Settings, Control Panel**, and there **Add New Hardware**.
2. **Next**, and **Next** again with **Yes** marked, and **Next** once more. It
   looks for some 3 minutes.
3. **Finish**. If it asks for the disk "Windows 95 Disk11", press **OK**: the
   disk is your CD.
4. In **Copy files from** it says `X:\WIN95`. Write `D:\WIN95` in its place
   and press **OK**. The bar stays at 0 % for some minutes. Don't press Enter
   meanwhile: it would be **Cancel**.
5. When the window goes away, restart: **Start, Shut Down, Restart the
   computer, Yes**. The loudspeaker is there now.

## When something goes wrong

| What you see | What to do |
|---|---|
| `No bootable device. Retrying in 60 seconds.` | The CD isn't in its drive, isn't `win95.iso`, or doesn't boot. Look at **Disks, Drive, CD**; if it is there, [use the floppy](#the-cd-that-doesnt-boot). |
| `win95.iso` isn't in the list | It must be in the card's `pc386` folder and end in `.iso`. Some computers hide the ending, and it may be `win95.iso.cdr`. |
| The installer asks whether to set up the disk, or to enable large disk support | The disk wasn't made in the app's menu. It works all the same: press Enter each time, and it restarts once more. |
| "Low Disk Space" | The disk is too small. Create one of 500 MB, choose it in **Disk 1**, and start again from [the disk and the CD](#3-the-disk-and-the-cd). |
| It can't find a file, at 38 % or another point | Seen when only part of the CD's `WIN95` folder was on the disk. Use the whole CD, or the app's floppy, which copies it all. Don't skip files. |
| The picture hasn't moved for a long time | It may be working. If nothing changes in 20 minutes, open the menu, **PC**, **Restart**, and see [if it was cut](#if-it-was-cut-in-the-middle-of-the-installation). |
| "Label a disk Windows 95 Startup Disk and insert it into drive A:" | In **Startup Disk** the Yes was left marked. Press **Cancel**, and then **OK**: it goes on with the copy. |
| `Invalid system disk` | The disk wasn't made in the app's menu, and the installation was cut. In **Disks**, set **Boot first from** to **CD**, and back to **Disk** when the copy has ended. |
| ScanDisk starts by itself | The PC was switched off without shutting Windows down. Let it finish. |
