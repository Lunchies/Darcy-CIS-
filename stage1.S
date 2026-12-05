# DarcyINT, stage 1: 512-byte boot sector.
# Loads stage 2 + kernel (SECTORS sectors, from LBA 1) to linear 0x8000, one sector at a time.
#   - INT 13h extensions (LBA) when the BIOS has them (anything from ~1995 on),
#   - classic CHS (INT 13h AH=02h) otherwise: 386/486-era BIOSes, floppies.
# Assemble with --defsym FORCE_CHS=1 to test the CHS path on a modern machine / VM.
.ifndef KERNEL_LBA
.set KERNEL_LBA, 1
.endif
.code16
.intel_syntax noprefix
.global _start
.ifndef FORCE_CHS
.set FORCE_CHS, 0
.endif

_start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [boot_drive], dl

    mov si, offset msg_boot
    call puts

.if FORCE_CHS == 0
    mov ah, 0x41                    # does the BIOS know the INT 13h extensions?
    mov bx, 0x55AA
    mov dl, [boot_drive]
    int 0x13
    jc no_lba
    cmp bx, 0xAA55
    jne no_lba
    test cl, 1                      # bit 0: extended read/write supported
    jz no_lba
    mov byte ptr [use_lba], 1
no_lba:
.endif

    mov si, offset msg_chs
    cmp byte ptr [use_lba], 0
    je 1f
    mov si, offset msg_lba
1:  call puts

    mov dl, [boot_drive]            # drive geometry (needed for CHS, or if an LBA read fails)
    mov ah, 8
    int 0x13
    jc geom_default
    and cl, 0x3F                    # CL bits 0-5 = sectors per track
    jz geom_default
    xor ch, ch
    mov [spt], cx
    mov al, dh                      # DH = highest head number
    xor ah, ah
    inc ax
    mov [heads], ax
    jmp geom_done
geom_default:
    mov word ptr [spt], 18          # 1.44 MB floppy
    mov word ptr [heads], 2
geom_done:
    xor ax, ax
    mov es, ax                      # AH=08h may trash ES:DI

    mov word ptr [lba], KERNEL_LBA  # 1 on every image but the ISO (there the ISO9660 volume descriptors sit at 32 KB, the kernel starts at 64 KB)
    mov word ptr [seg_cur], 0x0800  # 0800:0000 = 0x8000
    mov ax, word ptr [sectors_var]  # how many sectors to load: patched into the boot sector by mkimage (or the installer)
    mov word ptr [left], ax

next_sector:
    mov byte ptr [tries], 3
try:
    mov es, word ptr [seg_cur]
    xor bx, bx
    cmp byte ptr [use_lba], 0
    je read_chs

    mov ax, [lba]                   # --- LBA read of one sector ---
    mov [dap_lba], ax
    mov ax, [seg_cur]
    mov [dap_seg], ax
    mov si, offset dap
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    jnc sector_ok
    jmp read_failed

read_chs:                           # --- CHS read of one sector ---
    mov ax, [lba]
    xor dx, dx
    div word ptr [spt]              # ax = track, dx = sector - 1
    mov cl, dl
    inc cl                          # sectors count from 1
    xor dx, dx
    div word ptr [heads]            # ax = cylinder, dx = head
    mov ch, al                      # cylinder bits 0-7
    shl ah, 6
    or cl, ah                       # cylinder bits 8-9 -> CL bits 6-7
    mov dh, dl                      # head
    mov dl, [boot_drive]
    mov ax, 0x0201                  # read 1 sector to ES:BX
    int 0x13
    jnc sector_ok

read_failed:
    xor ax, ax                      # reset the disk system and try again
    mov dl, [boot_drive]
    int 0x13
    dec byte ptr [tries]
    jnz try
    cmp byte ptr [use_lba], 0       # LBA kept failing: switch to CHS and start this sector over
    je disk_error
    mov byte ptr [use_lba], 0
    jmp next_sector

sector_ok:
    inc word ptr [lba]
    add word ptr [seg_cur], 0x20    # next 512 bytes
    dec word ptr [left]
    jnz next_sector

    mov dl, [boot_drive]
    .byte 0xEA                      # jmp 0000:8000
    .word 0x8000, 0x0000

disk_error:
    mov si, offset msg_err
    call puts
1:  hlt
    jmp 1b

puts:
    lodsb
    or al, al
    jz 2f
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    jmp puts
2:  ret

msg_boot:   .asciz "DarcyINT "
msg_lba:    .asciz "LBA\r\n"
msg_chs:    .asciz "CHS\r\n"
msg_err:    .asciz "Disk error\r\n"

boot_drive: .byte 0
use_lba:    .byte 0
tries:      .byte 0
.balign 2
spt:        .word 0
heads:      .word 0
lba:        .word 0
seg_cur:    .word 0
left:       .word 0

.balign 4
dap:        .byte 0x10, 0
            .word 1                 # one sector per call
            .word 0                 # offset
dap_seg:    .word 0
dap_lba:    .long 0
            .long 0

# MBR tail: disk signature (440) and partition table (446). The kernel uses the signature to be sure that the
# disk it finds is the one it booted from, and the table to find the FAT16 partition.
.ifndef DISK_SIG
.set DISK_SIG, 0
.endif
.ifndef PART_LBA
.set PART_LBA, 0
.endif
.ifndef PART_SECTORS
.set PART_SECTORS, 0
.endif
.ifndef PART_TYPE
.set PART_TYPE, 0x06                # FAT16 (the demo images use 0xDA: "non-file-system data", nothing mounts it)
.endif
.org 436
sectors_var: .word SECTORS          # FIXED place (436): the installer patches the sector count here (kernel/install.c, MBR_SECTORS_OFF)
.org 440
.long DISK_SIG
.if PART_SECTORS != 0
.org 446
.byte 0x80, 0xFE, 0xFF, 0xFF        # active, CHS start unused (LBA)
.byte PART_TYPE                     # partition type
.byte 0xFE, 0xFF, 0xFF              # CHS end unused
.long PART_LBA, PART_SECTORS
.endif

.org 510
.word 0xAA55
