#include "fs.h"
#include "ata.h"
#include "partition.h"
#include "gpt.h"
#include "ramdisk.h"
#include "rtc.h"
#include "timer.h"
#include "demo.h"
#include "bootcfg.h"

static struct blockdev dev;
static struct part_dev pdev;
static struct fat_vol vol;
static struct fs_info info;
static int ready;
static struct ata_drive *boot_drive;      /* the boot disk, when the settings sector lies in front of its FAT16 partition */

static void clock_hook(u16 *date, u16 *time)
{
    struct rtc_time t;
    rtc_read(&t);
    int y = t.year < 1980 ? 0 : t.year - 1980;
    *date = (u16)((y << 9) | (t.month << 5) | t.day);
    *time = (u16)((t.hour << 11) | (t.min << 5) | (t.sec / 2));
}

static void put(const char *path, const char *text)
{
    u32 n = 0;
    while (text[n]) n++;
    fat_write_file(&vol, path, text, n);
}

static void keep_mount_result(void)
{
    info.was_dirty = vol.was_dirty;
    info.reclaimed = vol.reclaimed;
    info.damaged = vol.damaged;
    vol.now = clock_hook;
    ready = 1;
}

static int uefi_boot;
void fs_set_uefi(int on) { uefi_boot = on != 0; }

/* UEFI start: no boot sector is left in memory, so the disk is recognised by what is on it: a GPT whose EFI System
 * Partition mounts as FAT16 and holds /DARCY/KERNEL.BIN (what the installer writes). Only that partition is reachable. */
static int try_uefi(void)
{
    int n = ata_init();
    info.ide_disks = n;
    info.ide_why = n ? FW_OTHER_DISK : FW_NO_DISK;
    for (int i = 0; i < n; i++) {
        struct ata_drive *d = ata_drive(i);
        u8 s0[512], s1[512], s2[512];
        u32 el;
        struct part_info pi;
        if (ata_read(d, 0, s0) || ata_read(d, 1, s1)) continue;
        if (!gpt_is_protective(s0) || !gpt_header_ok(s1, d->sectors, &el)) continue;
        if (ata_read(d, el, s2) || !gpt_find_esp(s2, d->sectors, &pi)) { info.ide_why = FW_NO_PART; continue; }
        part_blockdev(&dev, &pdev, d, pi.start, pi.sectors);
        int mr = fat_mount(&vol, &dev);
        if (mr != FAT_OK) { info.ide_why = FW_BAD_FS; info.mount_err = mr; continue; }
        struct fat_info st;
        if (fat_stat(&vol, "/DARCY/KERNEL.BIN", &st) != FAT_OK) { fat_unmount(&vol); info.ide_why = FW_OTHER_DISK; continue; }
        info.kind = FS_IDE;
        info.ide_why = FW_NONE;
        boot_drive = 0;                                   /* no raw settings sector: bootcfg is off under UEFI */
        info.kb = pi.sectors / 2;
        int k = 0;
        for (; d->model[k] && k < 40; k++) info.model[k] = d->model[k];
        info.model[k] = 0;
        keep_mount_result();
        return 1;
    }
    return 0;
}

/* the FAT16 partition of the disk we booted from */
static int try_ide(const u8 *boot_sector)
{
    u32 want = part_disk_signature(boot_sector);
    if (want == 0) { info.ide_why = FW_NO_SIG; return 0; }   /* the boot image has no partition table */
    int n = ata_init();
    info.ide_disks = n;
    info.ide_why = n ? FW_OTHER_DISK : FW_NO_DISK;
    for (int i = 0; i < n; i++) {
        struct ata_drive *d = ata_drive(i);
        u8 s0[512];
        if (ata_read(d, 0, s0)) continue;
        if (part_disk_signature(s0) != want) continue;     /* some other disk: never touch it */
        struct part_info pi;
        if (!part_find_fat16(s0, d->sectors, &pi)) { info.ide_why = FW_NO_PART; continue; }
        part_blockdev(&dev, &pdev, d, pi.start, pi.sectors);   /* only this partition is reachable */
        int mr = fat_mount(&vol, &dev);
        if (mr != FAT_OK) { info.ide_why = FW_BAD_FS; info.mount_err = mr; continue; }
        info.kind = FS_IDE;
        info.ide_why = FW_NONE;
        boot_drive = pi.start > BOOTCFG_LBA ? d : 0;
        info.kb = pi.sectors / 2;
        int k = 0;
        for (; d->model[k] && k < 40; k++) info.model[k] = d->model[k];
        info.model[k] = 0;
        keep_mount_result();
        return 1;
    }
    return 0;
}

int fs_bootcfg_read(u8 *sector)  { return (info.kind == FS_IDE && boot_drive) ? ata_read(boot_drive, BOOTCFG_LBA, sector) : -1; }
int fs_bootcfg_write(const u8 *sector) { return (info.kind == FS_IDE && boot_drive) ? ata_write(boot_drive, BOOTCFG_LBA, sector) : -1; }

int fs_init(u32 ext_kb, const u8 *boot_sector, void *ram_base)
{
    ready = 0; boot_drive = 0;
    for (unsigned i = 0; i < sizeof info; i++) ((u8 *)&info)[i] = 0;

    if (uefi_boot && !demo_mode() && try_uefi()) return 0;
    if (!uefi_boot && boot_sector && !demo_mode() && try_ide(boot_sector)) return 0;      /* the demo never looks at any disk */

    if (!ram_base || ext_kb < RAMDISK_KB) return -1;       /* no disk, and no memory for a RAM disk */
    ramdisk_init(&dev, ram_base, RAMDISK_SECTORS);
    if (fat_format(&dev, "DARCY", 0xDA2C0000u ^ timer_ticks())) return -2;
    if (fat_mount(&vol, &dev)) return -3;
    info.kind = FS_RAM;
    info.kb = RAMDISK_KB;
    keep_mount_result();

    if (demo_mode())
        put("/README.TXT",
            "darcy! is an operating system written in C.\n"
            "Idea: tiles that never overlap. You can't use a WINdow, if the Window is locked.\n"
            "This is the DEMO: it runs from the USB stick and keeps everything in memory.\n"
            "Nothing is saved: when you turn the computer off, your files are gone.");
    else
        put("/README.TXT",
            "darcy! is an operating system written in C.\n"
            "Idea: tiles that never overlap. You can't use a WINdow, if the Window is locked.\n"
            "No IDE disk was found, so this is a RAM disk: nothing here is saved.");
    put("/HELLO.TXT", "Hello from FAT16!\n");
    fat_mkdir(&vol, "/DOCS");
    put("/DOCS/KEYS.TXT",
        "F10 open the right-click list (programs, Turn Off, Reboot)\n"
        "F11 full screen for the focused program (F11 again to leave)\n"
        "F12 sound on or off\n"
        "Ctrl+S save Notes\n"
        "F9 menu of the focused program, Ctrl+W close it\n"
        "Right click on an empty spot: programs, Darsset (settings: wallpaper, screen size), Turn Off, Reboot.\n"
        "Right click on a program: its menu (Move, Change Size, Reset Size, Full Screen, Close Program).\n"
        "Drag the thin border to move a tile, the corner to resize it. Tiles never overlap.\n"
        "In Move / Change Size: mouse or arrows (Shift = 1 px), click or Enter drops, Esc cancels.\n"
        "The time and date are in the Clock program.");
    return 0;
}

struct fat_vol *fs_vol(void) { return ready ? &vol : 0; }
const struct fs_info *fs_get_info(void) { return &info; }
int fs_kind(void) { return ready ? info.kind : FS_NONE; }

void fs_shutdown(void)
{
    if (ready) fat_unmount(&vol);
}
