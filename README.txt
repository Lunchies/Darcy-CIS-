NEW in M21: the glass style (Longhorn-like): blue gradient frames with rounded corners (7 px), light menus with a blue selection, glossy buttons; palette entries 8..15,
  VBE only (VGA 16 colours keeps the grey look); /DARCY.CFG style=classic switches it off. See BUILD.md (M21), tools/preview14.c, tests/glass_test.c.

darcy! — milestone 18 (the installer and the first-start questions) on top of milestone 17, step 3 (choosing the screen size) on top of step 2 (wallpaper scaling), M17 step 1 (resolution independence) and M16 (Darsset)
  DarcyINT (stage1 + stage2) -> DarCycle kernel. Tile desktop (coloured wallpaper, gray interface), movable/resizable tiles (free pixel positions, never overlapping),
  8x8 scalable font, PS/2 keyboard + mouse, interrupts, panic screen. Runs on i386-class hardware.

NEW in M19: the kernel is now called DarCycle (it was DCYC), plus wider hardware and a few speedups
  - SATA disks in AHCI mode are found and used (kernel/pci.c, kernel/ahci.c): the installer and the file system work with them like with IDE disks.
    Polled, one sector per command, up to 4 ports; IDE / Compatibility mode keeps working as before. Not supported: RAID mode (Intel RST), NVMe, USB disks.
  - Stage 2 asks the BIOS for memory with INT 15h AX=E801h (more than 64 MB), the old call stays as the fallback.
  - New default wallpaper: the pixel-art cat watching the sunrise over the planet (assets/wallpapers/cat-in-orbit.png). The old default is still
    there as /WALL/DARCYOS.WAL (Darsset).
  - Boot screen: the start of the OS now shows what the kernel really does (video mode, memory, CPU, keyboard, mouse, timer, disk, file system,
    wallpaper...) as lines running up the left side, and the ASCII logo (assets/logo.txt, made from your drawing) draws itself at the right edge.
    It stays about 1.5 seconds (any key skips it). Darsset has a "Boot log: On / Off" row (key B); the setting is bootlog=on/off in /DARCY.CFG.
    The lines gathered before the disk is read are replayed once the setting is known, so "Off" shows nothing at all.
  - Faster drawing: rectangles and picture rows are filled / copied with REP STOSD / MOVSD.
  - Disk sizes above 2 TB are cut at 2 TB; IDE disks above 128 GB use their first 128 GB.
  - Written without real AHCI hardware to try: the code compiles and the old tests pass, but the AHCI driver has not run against a controller.

NEW in M18: install darcy! on a real disk (darcy-install.img) and a playful first start
  - darcy-install.img boots to "Install darcy!" / "Try darcy!" (Try writes nothing). Install: pick the disk, type DARCY to confirm, watch the progress
    (the whole disk is used; the boot sector is written last, everything is read back first).
  - The first start of the installed system asks your name, the computer's name and the wallpaper (live), then drops you on the desktop.
    dcysh: "who am i". The answers live in /DARCY.CFG (user=, computer=, oobe=done).
  - Needs the disk in IDE / Compatibility mode (not AHCI) and at least 16 MB of RAM. See BUILD.md ("Установщик на настоящий диск и OOBE").
  - New tests: pack, install (cut-off disk, verify, size limits), installer screens, OOBE, config file, and stage 2's pack loader on the simulator.

NEW in M17 (step 3): the screen size is chosen in Darsset (640x480, 800x600, 1024x768; VBE 8 bit)
  - Darsset has a "Screen:" row under "Scaling:". Click it (or press S) to pick the size for the NEXT start; it shows "800x600 > 1024x768"
    (now > next). The bottom line then says "Click here to restart now" (or press R). Only sizes that fit the RAM are offered (the back buffer
    must fit above the RAM disk); 640x480 is always there. It works only on a real IDE disk (darcy-disk.img / a disk install) and in VBE mode:
    in the demo, on a RAM disk and in plain VGA 16-colour mode the row says "(fixed)".
  - How it works: stage 2 runs before the kernel and cannot read FAT, so the choice lives in ONE raw sector of the boot disk (LBA 2040, in the
    free gap before the partition at 2048; format and states in kernel/bootcfg.h). Stage 2 reads it through INT 13h extensions, looks the size up
    in the video card's own VBE mode list (8 bpp, linear, packed pixel) and sets that mode. No sector, no INT 13h extensions, a floppy, an
    unknown size, a card without that mode: plain 640x480 exactly like before (that path is untouched).
  - Safety: a new size is a TRIAL. Stage 2 first writes the sector as "tried", then switches. At that boot the kernel shows "Keep this screen
    size?" with a 15 second countdown (Keep = Enter/Y/click, Revert = Esc/N/click or the timeout: the sector goes back to 640x480 and the
    machine restarts). If the screen stays black or the machine hangs, power-cycle it: stage 2 sees the unconfirmed trial, boots 640x480 and the
    kernel says so. If the card has no such mode the kernel says that, and stays at 640x480.
  - Tests: bootcfg_test (sector format, policy, boot events), darsset_test (Screen row), resolution_test (message box), and "stage2": the REAL stage 2
    code from build/kernel.elf runs on a small interpreter with a fake BIOS (tests/stage2sim.py): 13 scenarios (no sector, garbage, confirmed
    800x600/1024x768, trial written BEFORE the switch, unsupported mode, switch fails, earlier unconfirmed trial, write fails, no INT 13h
    extensions, floppy, bad check word, a mode list with no end mark). imgcheck also checks that LBA 2040 is free in darcy-disk.img.
  - NOT tested: real hardware / QEMU (none here). Please try it in QEMU first (-hda darcy-disk.img; -vga std has 800x600 and 1024x768).
    A BIOS that does not set up INT 13h extensions for the boot disk just keeps 640x480.

NEW in M17 (step 2): wallpaper scaling
  - A wallpaper may be any size now. It is scaled to the screen ONCE, when it is chosen (or when the mode changes), into a screen-sized
    buffer (nearest neighbour on the palette indices, so the 240 colours stay exact); drawing is then a plain copy. The built-in Default
    (640x480) is scaled the same way on a bigger screen.
  - Three modes: Fill (default: cover the screen, crop the middle), Fit (the whole picture, plain desktop colour bars), Stretch (distort).
    In Darsset the "Scaling:" row (click it, or Tab) cycles them; the choice is saved in /DARCY.CFG as "wallmode=Fill|Fit|Stretch".
  - New .WAL format: an 8-byte header "DWAL" + width + height (16 bits each, little endian), then the same blob as before for that size.
    `mkwall -w [-d] picture.ppm out.WAL` makes one from any PPM from 64x64 to 2048x2048 (without -w it stays 640x480 for the kernel's own
    wallpaper). Old 640x480 .WAL files (no header, 308200 bytes) are still read. wallstore lists only files whose header and size agree.
  - Buffer at wb (after the back buffer, at least 0x500000): first the scaled picture (screen size), then the file as read. If there is
    no RAM for it, only the built-in pictures exist and they are centred (cropped if bigger), not scaled.
  - A file stays in the buffer: choosing Default and then the same picture again does not read the disk again.
  - tests: wallpaper_test (scaling maths for Fill/Fit/Stretch, formats, config), darsset_test (Scaling row), "walfiles" (mkwall -w at
    several sizes). About says M17.

NEW in M17 (step 1): the OS no longer assumes 640x480
  - The desktop size comes from the video mode: tiles_set_desk(gfx_width(), gfx_height()) in kmain (tiles.c keeps 640x480 until told),
    the pointer starts in the middle (mouse_center) and is clamped to the screen, the "safe to turn off" screen and the panic screen
    use the real size, the wallpaper buffer sits behind the back buffer wherever that ends (never below 0x500000).
  - tests/resolution_test.c runs the desktop (tiles, drag, both menus, final screen, buffer guards) at 640x480, 800x600, 1024x768,
    1280x720 and 1280x1024.
  - Nothing changes on screen yet: stage2 still asks for 640x480. A wallpaper is still 640x480 (on a bigger screen it would sit in the
    top-left corner): scaling is step 2, choosing the mode (Darsset + stage2) is step 3. VGA 16-colour mode stays 640x480.

NEW in M16: Darsset (settings) and wallpaper switching
  - Right click on an empty spot: below the programs there is now "Darsset" (then Turn Off, Reboot). It opens Darsset, a normal tile
    (hidden from the program list; Close Program / Move / Change Size work as for any program). Darsset now has one section: Wallpaper.
  - The list: Default (the built-in picture), five plain colours (Night, Graphite, Wine, Forest, Sea) and every *.WAL file in /WALL on the disk.
    Click a name, or Up/Down/Home/End + Enter: it is applied at once, "*" marks the one in use, the bottom line says what happened.
  - .WAL = a ready wallpaper (indices + 240-colour palette + VGA lookup + 8 VGA colours, 308200 bytes). `make` builds one for every
    assets/wallpapers/*.ppm into the disk image (/WALL/PLAID.WAL ...). Wrong size or bad content = not listed / "Not a valid wallpaper".
  - A disk picture is read into RAM at 0x500000, so it needs about 5.4 MB of RAM; with less, only the built-ins are offered ("Disk pictures need more RAM").
  - The choice is remembered in /DARCY.CFG ("wallpaper=<id>") and restored at boot, but only on a real IDE disk (demo / RAM disk: not saved).
    A missing or broken choice falls back to Default.
  - New files: kernel/wallpaper.c/.h (list, palette, drawing), kernel/wallstore.c/.h (disk), kernel/darsset.c/.h (the program);
    tests wallpaper_test.c, darsset_test.c.
  - Not yet (planned): screen resolution in Darsset (OS must become resolution-independent first; applied at the next boot with a safe
    mode / revert), truecolor.

NEW in M15 (colour): real colours, still one byte per pixel (8-bit palette). The palette is split: 0..7 interface colours (black, dark,
    shadow, face, light, wine, dusty wine, plain desktop; kernel/gfx.c gfx_ui_rgb), 16..255 the 240 wallpaper colours (median cut of the
    picture). VGA 16-colour mode: 0..7 interface + 8..15 the wallpaper's 8 colours (through a lookup in the blob; dark ink keeps colour 0).
    Interface code uses colours 0..7 only (tests check it). Replace assets/wallpaper.ppm to change the wallpaper (GIMP: Export As .ppm, raw).
    Not done (truecolor, a bigger change): 16/32-bit video modes.

NEW in M15 (step 1): no title bars
  - Programs have no title bar and no X. A thin border (4 px) carries the focus colour (wine red = focused, dusty wine = others)
    and moves the tile when dragged; the bottom-right corner grip resizes. Tiles still never overlap.
  - Right click on a program opens ITS menu: the program name on top, then Move, Change Size, Reset Size, separator, Close Program.
    Move / Change Size show the usual ghost that follows the mouse (or arrows, 8 px, Shift = 1 px); click or Enter drops it,
    Esc or right click cancels; a hatched (locked) target buzzes and stays in the mode. Reset Size restores the default size
    from kernel/programs.c (same place if it fits, else the nearest free place, else a buzz). Right click on an empty spot: the OS list as before.
  - Keyboard: F9 = menu of the focused program, Ctrl+W = close it, F10 = OS list.
  - dcysh (step 2): `where am i` (like pwd), `folder open <name> | back | home | list` (readable navigation, no cd; `file view <name>`
    looks in the current folder first), `about darcy!` (version, build, kernel DarCycle, loader DarcyINT, normal/demo, CPU via CPUID
    (checked safely, 386/486 without CPUID are reported), screen, double buffering, memory, disk). New file: kernel/sysinfo.c.

Earlier in M14 / M15 start
  - Desktop rework: no grid, no sidebar, no taskbar, no Menu/Start button. The whole 640x480 screen is the desktop.
    Tiles sit at any pixel position and size (min 96x96) but still never overlap ("locked" = hatched frame, low buzz);
    while dragging, edges within 8 px stick to the screen edge and to neighbouring tiles so tiles can be put flush.
    The right-click list (empty spot) is now: programs, separator, Turn Off, Reboot. F10 opens the same list from the keyboard.
    Wallpaper: assets/wallpaper.ppm (640x480 colour, binary PPM) is turned into indexed pixels + a palette by tools/mkwall.c
    (plain C, built by the Makefile; dithered by default, `make MKWALL_FLAGS=` turns it off). Default picture: the "darcy operating system" artwork; the orange plaid is kept in assets/wallpapers/plaid.ppm and embedded in the kernel (build/wallpaper.o). The kernel is ~360 KB
    (the boot loader limit was raised from 600 to 1000 sectors; it loads into low memory 0x8000..).
    DEMO mode (milestone 15 start): `make extras` also builds darcy-demo.img (USB stick as USB-HDD, MBR + dummy 0xDA partition),
    darcy-demo-floppy.img and darcy-demo-vga16.img. The demo kernel (kmain.c built with -DDARCY_DEMO) never probes or touches a
    disk (RAM disk only) and restarts the machine 10 s after a CPU exception (any key restarts at once). See BUILD.md.
    Double buffering: a frame is drawn into a back buffer (300 KB in extended memory right behind the RAM disk) and copied to the
    screen at once, cursor included, so nothing half-drawn is ever visible (no flicker while dragging tiles). Needs ~3.8 MB of RAM;
    with less, drawing goes straight to the screen as before. The panic screen always draws on the real screen (gfx_frame_abort).
    Date and time are the "Clock" program (right-click list or "program open clock"); nothing else on screen shows the time.
  - Video fallback: VBE 640x480x256 (linear) when the card has it, otherwise plain VGA mode 12h
    (640x480, 16 colours, planar). The same drawing code works on both; colours are palette
    indices (VBE: 256 colours, VGA: 16; see "M15 (colour)" above).
  - Build tooling: tools/mkimage.sh; "make" -> darcy.img, "make extras" -> darcy-chs.img, darcy-vga16.img,
    darcy-floppy.img (1.44 MB), darcy-disk.img (10 MB, for VirtualBox/VMware). See BUILD.md (step by step, Russian).

  - Sound: PC speaker driver (PIT channel 2 + port 0x61), background note sequencer driven by the timer IRQ.
    Startup tune, warning tune, low buzz when a tile is dropped on a locked place, goodbye tune on Turn Off.
    F12 mutes / unmutes. (QEMU needs "make run-sound"; see BUILD.md.)

  - FAT16 file system (kernel/fat16.c): mount/format, folders, create/replace/delete files, read at any offset,
    8.3 names (long-name entries are skipped), crash-safe write order, clean/dirty flag, FAT-copy resync and
    reclaim of leaked clusters on a dirty mount (it refuses to free anything if it finds cross-links).
    Runs on a 2.5 MB RAM disk above 1 MB (memory size from INT 15h/88h). Files tile lists folders and opens
    files into Notes; Ctrl+S saves Notes as /NOTES.TXT. Real disks (ATA) come next.
  - tools/run-tests.sh / "make test": every host test, one command.

  - Interactive desktop: focus (click a tile; the focused border is darker wine), program menu on right-click (see M15),
    right-click on an empty spot = list of programs + Turn Off + Reboot (a new tile opens with its corner at the click; "*" = already open), kernel/programs.c is the
    one table of programs used by the right-click list and dcysh.
  - dcysh (Darcy Shell, kernel/dcysh.c): file view system | file view <name> | program open <name> |
    program close <name> | program list | where am i | folder ... | about darcy! | help | clear; history, scrollback, wraps long lines.

  - ATA/IDE hard disk driver (kernel/ata.c): PIO, polled, LBA28 with a CHS fallback for old drives, flush after every write;
    MBR partition support (kernel/partition.c): the system mounts the FAT16 partition of the disk it booted from
    (matched by the MBR disk signature), never touches other disks, and cannot reach outside its partition.
    Falls back to the RAM disk when there is no such disk.
  - darcy-disk.img = boot sector with partition table + kernel + FAT16 partition filled from the disk/ folder
    (tools/mkdisk.c, uses the same fat16.c). Files now survive power off.
  - Files tile shows HD or RAM; "file view system" names the disk. tests: ata, fs (whole disk path), imgcheck.

Earlier: LBA/CHS loading, 386 check, A20 fallbacks, kernel built with -march=i386 (no CMOV/CPUID/MSR).

Keys:  F10 OS list, F9 program menu, Ctrl+W close, F12 sound on/off; the rest goes to the focused tile (Notes: Ctrl+S saves; dcysh: commands); the rest types into Notes.   Mouse: drag border = move, grip = resize, right click on a program = its menu.
Host tests: "make test" (see tools/run-tests.sh for the individual commands).

M19 clock faces: click the Clock (or press Space / C while it is focused) to change its face: digital, analog, text, balls (binary-coded decimal).
Darsset has a Clock row too. The choice is saved as clock=... in /DARCY.CFG. The face moves for half a second when the minute changes; no sound.

M20 Notes: up to 8192 characters, a caret with arrows/Home/End/PgUp/PgDn/Del and mouse; menu items Save as text..., Clean all (Ctrl+Z undoes), Start New (asks when unsaved); Ctrl+S, Ctrl+Shift+S, Ctrl+N.

Log In (M20)
------------
One account at most. The first-start questions (OOBE) ask for one ("Create account" / "No thanks"): a password typed twice, and
an optional hint (up to 30 characters). An empty password makes an account that only needs OK. With an account, darcy! shows a
classic grey Log In dialog after every start (hard-disk installs only); the user name is filled in, and the hint appears after
the first wrong try; each wrong try then waits one second.
"Forgot password..." leads to a factory reset: type DARCY, and every file and setting is erased (the system wallpapers in /WALL
stay), then darcy! restarts into the first-start questions. Darsset has an "Account" row (key A) to create, change or remove the
account later (changing or removing asks for the current password).
Honest note: this is a door lock, not a safe. The password is stored only as a salted, iterated SHA-256 hash in /DARCY.CFG
(account=, pwsalt=, pwhash=, hint=), but the files on the disk are NOT encrypted: anyone who takes the disk can read them.
The reset does not use the installer (the installation pack lives on the USB stick only); for a full reinstall boot the stick.

Calc (M20)
----------
Calc replaces the old "darcy!" placeholder tile. Two modes (the "Sci" / "Std" button, or the M key; remembered as calc=simple|sci
in /DARCY.CFG): Simple has digits, + - * /, sqrt, brackets, +/-, Ans; Scientific adds sin cos tan asin acos atan, ln log exp,
x^2 x^y, n!, mod, pi, e, 1/x and a Deg/Rad switch (angle=deg|rad, key D, remembered as calcangle=). You type a whole expression
with the usual precedence (2+3*4 = 14); a grey preview shows while typing, Enter or = gives the result, an operator after a
result continues from it (Ans). Keyboard: digits . + - * / ^ ( ) ! %(mod); Backspace, Esc/Del clear; in Scientific s c t l g r p e
type sin( cos( tan( ln( log( sqrt( pi e.
Numbers: decimal floating point made of integers (15 digits, about 1e-100..1e100), no FPU needed. Results show up to 12 digits.
Limits: n! up to 69, expression up to 60 characters, "Number too big", "Not defined" and "Cannot divide by 0" are shown as errors.
