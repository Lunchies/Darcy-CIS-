#ifndef DCYC_GPT_H
#define DCYC_GPT_H
#include "types.h"
#include "partition.h"

/* GPT (UEFI disks): one EFI System Partition (FAT16) at part_lba, a protective MBR, primary and backup tables.
 * Only 32-bit LBAs are used (disks up to 2 TB); the entry array is the usual 128 entries of 128 bytes, and only
 * entry 0 is ever filled, so the whole array is "this sector + 31 zero sectors". */
#define GPT_ENTRY_SECTORS 32
#define GPT_FIRST_USABLE  34

struct gpt_layout { u32 disk_sectors, part_lba, part_sectors, serial; };

u32  gpt_crc32(const u8 *p, u32 n);
/* fills the four 512-byte sectors: protective MBR (LBA 0), primary header (LBA 1), backup header (last LBA) and the
 * first sector of the entry array (LBA 2 and disk-33; the other 31 sectors of both arrays are zero). 0 = ok */
int  gpt_build(const struct gpt_layout *l, u8 *pmbr, u8 *primary, u8 *backup, u8 *entries0);
/* reading: 1 if sector 0 is a protective MBR (an 0xEE entry) */
int  gpt_is_protective(const u8 *sector0);
/* sector 1 is a sane primary header of a disk with disk_sectors sectors (signature, size, CRC, positions): gives the
 * LBA of the entry array */
int  gpt_header_ok(const u8 *hdr, u32 disk_sectors, u32 *entries_lba);
/* the first sector of the entry array holds an EFI System Partition that fits on the disk (the first one wins) */
int  gpt_find_esp(const u8 *entries0, u32 disk_sectors, struct part_info *out);
#endif
