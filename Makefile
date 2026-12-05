CC      = gcc
CFLAGS  = -m32 -march=i386 -mtune=i386 -Wa,-march=i386 -O2 -Wall -Wextra -ffreestanding -fno-pic -fno-pie \
          -fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-mmx -nostdlib
KOBJS   = build/isr.o build/kmain.o build/gfx.o build/desktop.o build/font.o build/fontdata.o build/mascot.o build/truewall.o build/settings.o \
          build/rtc.o build/kbd.o build/power.o build/acpi.o build/memmap.o build/heap.o build/ps2.o build/mouse.o build/cursor.o \
          build/idt.o build/pic.o build/timer.o build/panic.o build/tiles.o build/statusbar.o build/speaker.o build/sb16.o build/textgrid.o build/cpuload.o build/memuse.o build/recovery.o build/fat16.o build/ramdisk.o build/ata.o build/pci.o build/ahci.o build/usb.o build/usb_uhci.o build/usb_ohci.o build/usb_os.o build/partition.o build/gpt.o build/fs.o build/files.o build/programs.o build/dcysh.o build/demo.o build/sysinfo.o build/walldata.o build/wallpaper.o build/wallstore.o build/image.o build/inflate.o build/png.o build/jpeg.o build/imgconv.o build/pictures.o build/guard.o build/wallz.o build/config.o build/darsset.o build/bootcfg.o build/bootlog.o build/logo.o build/setup.o build/oobe.o build/fancy.o build/clockface.o build/notes.o build/calcnum.o build/basic.o build/ide.o build/calc.o build/games.o build/sha256.o build/account.o build/acctform.o build/login.o build/reset.o build/install.o build/pack.o

# Size: the kernel image and its bss must end below 0x9B000 (tools/checkmem.sh), so the files that are only interface logic (first start,
# installer, Log In, the Darsset and Notes programs, forms, and in M27 also the number crunching, the image decoders and the disk code) are built
# for size (-Os); the drawing (gfx), the keyboard, the mouse and the rest stay at -O2.
SMALL_OBJS = build/wallz.o build/memmap.o build/heap.o build/games.o build/acpi.o build/oobe.o build/setup.o build/login.o build/acctform.o build/fancy.o build/darsset.o build/notes.o build/basic.o build/ide.o build/bootlog.o \
             build/font.o build/desktop.o build/dcysh.o build/clockface.o build/calc.o build/pictures.o build/files.o build/tiles.o build/statusbar.o \
             build/kmain.o build/config.o build/account.o build/bootcfg.o build/reset.o build/install.o build/wallstore.o build/fat16.o build/truewall.o build/wallpaper.o \
             build/imgconv.o build/png.o build/jpeg.o build/inflate.o build/fs.o build/sysinfo.o build/sha256.o build/ata.o build/ahci.o build/pci.o build/usb.o build/usb_uhci.o build/usb_ohci.o build/usb_os.o

# "make" / "make iso" -> darcy.iso: THE image. Boots from a CD/DVD, in any VM, and (dd / Rufus "DD image") from a USB stick; it holds the
#                        installer and "Try without installing" in one. "make run-iso" starts it in QEMU.
# "make extras"       -> the old single-purpose images (darcy.img and the rest), only for development and old hardware (see BUILD.md)
all: iso
iso: darcy.iso
legacy: darcy.img
extras: darcy.img darcy-chs.img darcy-vga16.img darcy-floppy.img darcy-disk.img darcy-demo.img darcy-demo-floppy.img darcy-demo-vga16.img darcy-install.img

# the demo kernel is the normal one with kmain.c built with -DDARCY_DEMO (RAM disk only, no disk probing, restart after a panic)
DEMO_KOBJS = $(subst build/kmain.o,build/kmain-demo.o,$(KOBJS))

build/stage2.o: boot/stage2.S
	as --32 -march=i386 --noexecstack -o $@ $<
build/stage2-vga16.o: boot/stage2.S
	as --32 -march=i386 --noexecstack --defsym FORCE_VGA16=1 -o $@ $<
build/isr.o: kernel/isr.S
	as --32 -march=i386 --noexecstack -o $@ $<
# the ASCII logo of the boot screen: assets/logo.txt -> build/logo.c (tools/txt2c.c) -> build/logo.o
build/txt2c: tools/txt2c.c
	gcc -O1 -Wall -o $@ $<
build/logo.c: assets/logo.txt build/txt2c
	./build/txt2c logo_lines $< $@

# the wallpaper (assets/wallpaper.ppm, 640x480 colour) is turned into indexed pixels + palettes by tools/mkwall.c (plain C, run on the
# build machine) and embedded in the kernel as the symbol wallpaper_data (see kernel/wallpaper.h). The default wallpaper has smooth gradients, so it is built dithered (-d); `make MKWALL_FLAGS=` turns that off (flat pictures like the plaid look best without).
MKWALL_FLAGS = -d
build/mkwall: tools/mkwall.c
	gcc -O2 -Wall -o $@ $< -lm
build/wallpaper.raw: assets/wallpaper.ppm build/mkwall
	./build/mkwall $(MKWALL_FLAGS) $< $@
# M28: the picture goes into the kernel COMPRESSED (tools/zpack.c: LZ77 + fixed Huffman, 308 KB -> 144 KB) as wallpaper_z / wallpaper_z_size; kmain inflates it
# into the kernel heap at start (kernel/wallz.c). The kernel image has 160 KB more room that way.
build/zpack: tools/zpack.c
	gcc -O2 -Wall -o $@ $<
build/wallpaper.raw.z: build/wallpaper.raw build/zpack
	./build/zpack $< $@
build/walldata.o: build/wallpaper.raw.z
	cd build && objcopy -I binary -O elf32-i386 -B i386 --rename-section .data=.rodata,alloc,load,readonly,data,contents \
	    --redefine-sym _binary_wallpaper_raw_z_start=wallpaper_z --redefine-sym _binary_wallpaper_raw_z_size=wallpaper_z_size wallpaper.raw.z walldata.o
build/%.o: kernel/%.c kernel/*.h
	$(CC) $(CFLAGS) -c -o $@ $<
$(SMALL_OBJS): build/%.o: kernel/%.c kernel/*.h
	$(CC) $(CFLAGS) -Os -c -o $@ $<

build/logo.o: build/logo.c
	$(CC) $(CFLAGS) -c -o $@ $<

build/kernel.elf: build/stage2.o $(KOBJS) kernel/link.ld
	ld -m elf_i386 -z noexecstack --no-warn-rwx-segments -T kernel/link.ld -o $@ build/stage2.o $(KOBJS)
build/kernel-vga16.elf: build/stage2-vga16.o $(KOBJS) kernel/link.ld
	ld -m elf_i386 -z noexecstack --no-warn-rwx-segments -T kernel/link.ld -o $@ build/stage2-vga16.o $(KOBJS)
build/kmain-demo.o: kernel/kmain.c kernel/*.h
	$(CC) $(CFLAGS) -Os -DDARCY_DEMO -c -o $@ $<
build/kernel-demo.elf: build/stage2.o $(DEMO_KOBJS) kernel/link.ld
	ld -m elf_i386 -z noexecstack --no-warn-rwx-segments -T kernel/link.ld -o $@ build/stage2.o $(DEMO_KOBJS)
build/kernel-demo-vga16.elf: build/stage2-vga16.o $(DEMO_KOBJS) kernel/link.ld
	ld -m elf_i386 -z noexecstack --no-warn-rwx-segments -T kernel/link.ld -o $@ build/stage2-vga16.o $(DEMO_KOBJS)
build/%.bin: build/%.elf tools/checkmem.sh
	sh tools/checkmem.sh $<
	objcopy -O binary $< $@

IMG_DEPS = boot/stage1.S tools/mkimage.sh
darcy.img: build/kernel.bin $(IMG_DEPS)
	sh tools/mkimage.sh build/kernel.bin $@ 0
darcy-chs.img: build/kernel.bin $(IMG_DEPS)
	sh tools/mkimage.sh build/kernel.bin $@ 1
darcy-vga16.img: build/kernel-vga16.bin $(IMG_DEPS)
	sh tools/mkimage.sh build/kernel-vga16.bin $@ 0
darcy-floppy.img: build/kernel.bin $(IMG_DEPS)
	sh tools/mkimage.sh build/kernel.bin $@ 0 1474560
# Demo images (boot from a USB stick). -hdd style: MBR with one active dummy partition (type 0xDA, never mounted), 4 MB;
# floppy style: 1.44 MB without a partition table, for BIOSes that present the stick as a floppy.
darcy-demo.img: build/kernel-demo.bin $(IMG_DEPS)
	PART_TYPE=218 sh tools/mkimage.sh build/kernel-demo.bin $@ 0 4194304 -
darcy-demo-vga16.img: build/kernel-demo-vga16.bin $(IMG_DEPS)
	PART_TYPE=218 sh tools/mkimage.sh build/kernel-demo-vga16.bin $@ 0 4194304 -
darcy-demo-floppy.img: build/kernel-demo.bin $(IMG_DEPS)
	sh tools/mkimage.sh build/kernel-demo.bin $@ 0 1474560
DISK_FILES = $(shell find disk -type f 2>/dev/null)
# more wallpapers for Darsset: every assets/wallpapers/NAME.ppm becomes /WALL/NAME.WAL on the disk image (flat pictures: no dithering;
# `make WAL_FLAGS=-d` dithers these too). The disk image is built from build/diskroot: the "disk" folder plus WALL.
WAL_FLAGS =
WAL_SRC = $(wildcard assets/wallpapers/*.ppm)
WAL_OUT = $(patsubst assets/wallpapers/%.ppm,build/wal/%.WAL,$(WAL_SRC))
build/wal/%.WAL: assets/wallpapers/%.ppm build/mkwall
	mkdir -p build/wal
	./build/mkwall -w $(WAL_FLAGS) $< $@
# M30: the UEFI loaders (uefi/loader.c + uefi/tramp.S). With clang and lld-link they are built; without, the committed uefi/prebuilt/ copies
# are used (`make uefi-prebuilt` refreshes them). They go into the disk as /EFI/BOOT/BOOTX64.EFI and BOOTIA32.EFI: the "removable media" path.
UEFI_SRC = uefi/loader.c uefi/tramp.S uefi/efi.h uefi/handoff.h uefi/build.sh
HAVE_UEFI_CC := $(shell command -v clang >/dev/null 2>&1 && command -v lld-link >/dev/null 2>&1 && echo yes)
build/BOOTX64.EFI: $(UEFI_SRC)
ifeq ($(HAVE_UEFI_CC),yes)
	sh uefi/build.sh x64 $@
else
	cp uefi/prebuilt/BOOTX64.EFI $@
endif
build/BOOTIA32.EFI: $(UEFI_SRC)
ifeq ($(HAVE_UEFI_CC),yes)
	sh uefi/build.sh ia32 $@
else
	cp uefi/prebuilt/BOOTIA32.EFI $@
endif
uefi-prebuilt: build/BOOTX64.EFI build/BOOTIA32.EFI
	cp build/BOOTX64.EFI build/BOOTIA32.EFI uefi/prebuilt/
	sh tools/checkuefi.sh build/BOOTX64.EFI build/BOOTIA32.EFI

build/diskroot.stamp: $(DISK_FILES) $(WAL_OUT) assets/sky24.rgb build/BOOTX64.EFI build/BOOTIA32.EFI
	rm -rf build/diskroot
	cp -r disk build/diskroot
	mkdir -p build/diskroot/EFI/BOOT
	cp build/BOOTX64.EFI build/BOOTIA32.EFI build/diskroot/EFI/BOOT/
	mkdir -p build/diskroot/WALL
	for f in $(WAL_OUT); do cp $$f build/diskroot/WALL/; done
	cp assets/sky24.rgb build/diskroot/WALL/SKY24.RGB
	touch $@
build/mkdisk: tools/mkdisk.c kernel/fat16.c kernel/fat16.h
	gcc -O1 -std=gnu99 -Wall -I kernel -o $@ tools/mkdisk.c kernel/fat16.c
# the disk image: MBR + FAT16 partition filled from the "disk" folder (put your own files there)
darcy-disk.img: build/kernel.bin build/mkdisk build/diskroot.stamp $(IMG_DEPS)
	sh tools/mkimage.sh build/kernel.bin $@ 0 10485760 build/diskroot

# The installer image (for a USB stick or a virtual disk): the normal boot sector and kernel, then at sector 2048 the install pack
# (kernel/pack.h: the kernel, a boot sector template and everything of build/diskroot). Stage 2 loads the pack above 8 MB.
build/mkpack: tools/mkpack.c kernel/pack.c kernel/pack.h
	gcc -O1 -std=gnu99 -Wall -I kernel -o $@ tools/mkpack.c kernel/pack.c
build/stage1-tpl.bin: boot/stage1.S
	as --32 -march=i386 --defsym SECTORS=1 --defsym FORCE_CHS=0 --defsym DISK_SIG=0 --defsym PART_LBA=2048 --defsym PART_SECTORS=1 --defsym PART_TYPE=6 -o build/stage1-tpl.o $<
	ld -m elf_i386 -Ttext 0x7C00 --oformat binary -o $@ build/stage1-tpl.o
build/darcy.pak: build/kernel.bin build/stage1-tpl.bin build/mkpack build/diskroot.stamp
	./build/mkpack $@ build/kernel.bin build/stage1-tpl.bin build/diskroot
darcy-install.img: build/kernel.bin build/darcy.pak $(IMG_DEPS)
	sh tools/mkimage.sh build/kernel.bin build/install-head.img 0 1048576
	cat build/install-head.img build/darcy.pak > $@
	@echo "$@: $$(stat -c%s $@) bytes (the pack starts at sector 2048)"

# darcy.iso (tools/mkiso.c): El Torito "hard disk emulation" + our own boot sector at byte 0 (kernel at 64 KB, pack at 1 MB; see the file's header)
build/mkiso: tools/mkiso.c
	gcc -O1 -Wall -o $@ $<
build/stage1-iso.bin: boot/stage1.S build/kernel.bin
	as --32 -march=i386 --defsym SECTORS=$$(( ($$(stat -c%s build/kernel.bin) + 511) / 512 )) --defsym FORCE_CHS=0 --defsym KERNEL_LBA=128 -o build/stage1-iso.o $<
	ld -m elf_i386 -Ttext 0x7C00 --oformat binary -o $@ build/stage1-iso.o
# the ESP of the ISO and of the UEFI USB stick: a bare FAT16 volume with the loaders, the kernel and the install pack (build/espdir)
build/esp.img: build/kernel.bin build/darcy.pak build/BOOTX64.EFI build/BOOTIA32.EFI build/mkdisk
	rm -rf build/espdir; mkdir -p build/espdir/EFI/BOOT build/espdir/DARCY
	cp build/BOOTX64.EFI build/BOOTIA32.EFI build/espdir/EFI/BOOT/
	cp build/kernel.bin build/espdir/DARCY/KERNEL.BIN
	cp build/darcy.pak build/espdir/DARCY/INSTALL.PAK
	SZ=$$(( ( ($$(stat -c%s build/kernel.bin) + $$(stat -c%s build/darcy.pak) + 65536) / 1048576 + 3 ) * 1048576 )); \
	dd if=/dev/zero of=$@ bs=1048576 count=0 seek=$$(( SZ / 1048576 )) 2>/dev/null; \
	./build/mkdisk $@ 0 $$(( SZ / 512 )) build/espdir
darcy.iso: build/kernel.bin build/stage1-iso.bin build/darcy.pak build/mkiso assets/iso-readme.txt build/esp.img
	./build/mkiso $@ build/stage1-iso.bin build/kernel.bin build/darcy.pak assets/iso-readme.txt build/esp.img
run-iso: darcy.iso                     # as from a CD: the installer (Install / Try) starts
	qemu-system-i386 -m 64 -cdrom darcy.iso -boot d

test:                                  # runs all host tests (needs only gcc)
	sh tools/run-tests.sh

run: darcy-disk.img                     # the disk image keeps your files between runs
	qemu-system-i386 -m 16 -drive format=raw,file=darcy-disk.img
run-sound: darcy-disk.img            # Linux: the PC speaker needs an audio back end in QEMU
	qemu-system-i386 -m 16 -audiodev pa,id=snd0 -machine pcspk-audiodev=snd0 -drive format=raw,file=darcy-disk.img
run-vga16: darcy-vga16.img
	qemu-system-i386 -drive format=raw,file=darcy-vga16.img

clean:
	rm -rf build/* darcy*.img darcy*.iso
