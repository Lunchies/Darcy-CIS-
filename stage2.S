# DarcyINT, stage 2: VBE true colour (32 bits per pixel, linear) when the card and the memory allow it, else VBE 8 bits per pixel (linear;
# 640x480, or the size chosen in Darsset), else VGA 16 colours; A20, protected mode, jump to DarCycle.
# Boot info for the kernel is placed at 0x500: fb(4) pitch(4) width(4) height(4) mode(4) extkb(4) flags(4) packbytes(4) vfmt(4).
# mode: 0 = VBE 8 bits, 1 = VGA 16 colours, 2 = VBE 32 bits (true colour). vfmt (mode 2): bits per pixel | red position << 8 | green << 16 | blue << 24.
# The size comes from the boot settings sector (raw sector 2040 of the boot disk, see kernel/bootcfg.h). Anything unusual (no such sector,
# an old BIOS without INT 13h extensions, a mode the card does not have) means plain 640x480, the way it always was.
.ifndef FORCE_VGA16
.set FORCE_VGA16, 0
.endif
.section .text.start,"ax"
.code16
.intel_syntax noprefix
.global stage2_start
stage2_start:
    jmp stage2_main
    # The UEFI loader (uefi/loader.c) does not run any of the real-mode code below. It looks at this table, at the very start of kernel.bin
    # (loaded at 0x8000), then does what stage 2 does at the end: boot info at 0x500, memory map at 0x5000, the pack at PACK_ADDR, and enters
    # 32-bit protected mode (flat, paging off, interrupts off) at pm_entry after loading the GDT at gdt_desc. Never move this table.
    .ascii "DUEF"               # +2   signature
    .long pm_entry              # +6   where to enter
    .long gdt_desc              # +10  the GDT descriptor (6 bytes) the kernel keeps using
stage2_main:
    cli
    xor ax, ax
    mov ds, ax
    mov byte ptr [boot_drv], dl     # stage 1 left the BIOS drive number in DL
    mov es, ax
    mov ss, ax
    mov sp, 0x7000
    sti

    call cpu_check              # needs a 386 (32-bit registers, protected mode)

    mov dword ptr [0x510], 0    # video mode 0 = VBE linear, 8 bits per pixel
    mov dword ptr [0x520], 0    # no pixel format (only true colour has one)

    mov dword ptr [0x518], 0    # flags for the kernel (BF_* in kernel/bootcfg.h)

.if FORCE_VGA16 == 0
    call bootcfg_load           # which size does the user want? (default 640x480) and which depth (default: automatic)

    # ---- true colour first: unless 256 colours were chosen (depth 2: also what a failed trial leaves behind), and on a machine with enough
    # memory (a slow old one keeps 256 colours: four times the pixels to copy every frame). Any failure here just means "the 8-bit way below".
    cmp byte ptr [want_depth], 2
    je no_true
    cmp byte ptr [want_depth], 1        # 1 = true colour asked for, whatever the memory
    je try_true
    call ram_big
    jc no_true
try_true:
    mov byte ptr [want_bpp], 32
    call find_vbe_mode          # a linear 32-bit direct-colour mode of [want_w] x [want_h]
    jc no_true
    call fill_fb
    mov ax, 0x4F02
    mov bx, word ptr [fm_mode]
    or bh, 0x40                 # linear frame buffer
    int 0x10
    cmp ax, 0x004F
    jne no_true
    call fill_vfmt
    mov dword ptr [0x510], 2    # video mode 2 = VBE linear, 32 bits per pixel
    jmp video_done
no_true:
    mov byte ptr [want_bpp], 8

    cmp word ptr [want_w], 640
    jne try_want
    cmp word ptr [want_h], 480
    je baseline
try_want:
    call find_vbe_mode          # look it up in the card's own mode list
    jc want_failed
    call fill_fb                # the frame buffer address, pitch, width and height of the mode just found (buffer 0x6000)
    mov ax, 0x4F02
    mov bx, word ptr [fm_mode]
    or bh, 0x40                 # linear frame buffer
    int 0x10
    cmp ax, 0x004F
    je video_done
want_failed:
    or dword ptr [cfg_flags], 4 # BF_UNSUPPORTED: 640x480 after all
    and dword ptr [cfg_flags], 0xFFFFFFFE   # (and it is not a trial any more)
baseline:
    mov di, 0x6000              # VBE mode info buffer
    mov ax, 0x4F01
    mov cx, 0x101               # 640x480x256
    int 0x10
    cmp ax, 0x004F
    jne use_vga16
    test word ptr [0x6000], 0x0080   # attribute bit 7: a linear framebuffer exists
    jz use_vga16

    call fill_fb

    mov ax, 0x4F02
    mov bx, 0x4101              # mode 0x101 + linear framebuffer
    int 0x10
    cmp ax, 0x004F
    je video_done
.endif

use_vga16:                      # any VGA card: 640x480, 16 colours, 4 planes at A000:0000
    mov ax, 0x0012
    int 0x10
    mov dword ptr [0x500], 0xA0000
    mov dword ptr [0x504], 80
    mov dword ptr [0x508], 640
    mov dword ptr [0x50C], 480
    mov dword ptr [0x510], 1
video_done:
    mov eax, dword ptr [cfg_flags]
    mov dword ptr [0x518], eax

    mov ax, 0xE801              # memory above 1 MB, the newer call: AX = KB from 1 to 16 MB, BX = 64 KB blocks above 16 MB
    int 0x15
    jc old_88
    cmp ah, 0x86
    je old_88
    cmp ah, 0x80
    je old_88
    test ax, ax
    jnz e801_ok
    mov ax, cx                  # some BIOSes answer in CX / DX
    mov bx, dx
e801_ok:
    movzx eax, ax
    movzx ebx, bx
    shl ebx, 6
    add eax, ebx
    cmp eax, 0x100000           # no more than 1 GB is ever used
    jb extmem_done
    mov eax, 0x100000
    jmp extmem_done
old_88:
    mov ah, 0x88                # extended memory (KB above 1 MB), up to 64 MB: for the RAM disk
    int 0x15
    jc no_extmem
    movzx eax, ax
    jmp extmem_done
no_extmem:
    xor eax, eax
extmem_done:
    mov dword ptr [0x514], eax

    call e820_scan              # the BIOS memory map for the kernel (kernel/memmap.h), at 0x5000

    call pack_load              # the installer image carries the install pack (kernel/pack.h): bring it above 8 MB

    call enable_a20

    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    .byte 0x66, 0xEA            # jmp 0008:pm_entry (32-bit offset)
    .long pm_entry
    .word 0x0008

fill_fb:                        # boot info from the VBE mode info buffer at 0x6000
    mov eax, dword ptr [0x6028] # PhysBasePtr
    mov dword ptr [0x500], eax
    movzx eax, word ptr [0x6010]
    mov dword ptr [0x504], eax
    movzx eax, word ptr [0x6012]
    mov dword ptr [0x508], eax
    movzx eax, word ptr [0x6014]
    mov dword ptr [0x50C], eax
    ret

.if FORCE_VGA16 == 0
# ---- find_vbe_mode: walk the card's mode list for a linear [want_bpp] (8 packed-pixel, or 32 direct-colour) mode of [want_w] x [want_h].
# CF=0: found, [fm_mode] = its number and the mode info is at 0x6000. CF=1: not there (or the BIOS is odd). The list pointer is kept in
# memory (not in registers) because a BIOS call may clobber more than the specification allows.
find_vbe_mode:
    mov di, 0x6200
    mov ax, 0x4F00              # VBE controller info (256 bytes at 0x6200)
    int 0x10
    cmp ax, 0x004F
    jne fm_fail
    cmp dword ptr [0x6200], 0x41534556      # "VESA"
    jne fm_fail
    mov ax, word ptr [0x620E]   # VideoModePtr: offset, segment
    mov word ptr [mp_off], ax
    mov ax, word ptr [0x6210]
    mov word ptr [mp_seg], ax
    mov word ptr [fm_left], 256 # never walk further than this (a list without the 0xFFFF end mark)
fm_next:
    dec word ptr [fm_left]
    jz fm_fail
    mov ax, word ptr [mp_seg]
    mov fs, ax
    mov si, word ptr [mp_off]
    mov cx, word ptr fs:[si]
    add word ptr [mp_off], 2
    cmp cx, 0xFFFF
    je fm_fail
    mov word ptr [fm_mode], cx
    mov di, 0x6000
    mov ax, 0x4F01              # mode info for CX
    int 0x10
    cmp ax, 0x004F
    jne fm_next
    mov ax, word ptr [0x6000]
    and ax, 0x0081              # bit 0: supported here, bit 7: a linear frame buffer
    cmp ax, 0x0081
    jne fm_next
    mov al, byte ptr [want_bpp]
    cmp byte ptr [0x6019], al   # bits per pixel: 8, or 32 for true colour
    jne fm_next
    mov al, 4                   # memory model: 4 = packed pixel (8 bits), 6 = direct colour (32 bits)
    cmp byte ptr [want_bpp], 8
    je fm_model
    mov al, 6
fm_model:
    cmp byte ptr [0x601B], al
    jne fm_next
    mov ax, word ptr [0x6012]
    cmp ax, word ptr [want_w]
    jne fm_next
    mov ax, word ptr [0x6014]
    cmp ax, word ptr [want_h]
    jne fm_next
    clc
    ret
fm_fail:
    stc
    ret

# ---- e820_scan: the BIOS memory map (int 0x15, EAX = 0xE820), kept for the kernel at 0x5000:
#      [0x5000] = number of entries (0 = this BIOS has no E820), then 20 bytes each from 0x5004: base (8), length (8), type (4). At most 32 entries.
# The BIOS is asked for 24 bytes (the ACPI 3 "extended attributes" dword): it lands on the first 4 bytes of the next slot, which the next call overwrites.
# Nothing here changes any other state; a BIOS that answers oddly just gives a shorter list (or none) and the kernel falls back to the old size.
e820_scan:
    xor ax, ax
    mov es, ax
    mov dword ptr [0x5000], 0
    xor ebx, ebx                # the continuation value: 0 for the first call, then what the BIOS gave us (not touched below)
e820_loop:
    mov ax, word ptr [0x5000]   # DI = 0x5004 + 20 * entries so far (recomputed: some BIOSes trash DI)
    mov cx, 20
    mul cx
    add ax, 0x5004
    mov di, ax
    mov eax, 0xE820
    mov edx, 0x534D4150         # "SMAP"
    mov ecx, 24
    int 0x15
    jc e820_done                # carry: no E820 at all (first call) or the end of the list
    cmp eax, 0x534D4150         # the BIOS must answer "SMAP"
    jne e820_done
    cmp ecx, 20                 # at least the 20 bytes we use
    jb e820_next
    inc dword ptr [0x5000]
    cmp dword ptr [0x5000], 32
    jae e820_done
e820_next:
    test ebx, ebx               # 0 = that was the last entry
    jnz e820_loop
e820_done:
    xor ax, ax
    mov es, ax
    ret

# ---- ram_big: CF = 0 if the machine has about 12 MB or more above 1 MB (a Pentium class machine, fast enough for 32-bit colour), else CF = 1.
ram_big:
    mov ax, 0xE801              # AX = KB from 1 to 16 MB, BX = 64 KB blocks above 16 MB
    int 0x15
    jc rb_small
    cmp ah, 0x86
    je rb_small
    cmp ah, 0x80
    je rb_small
    test ax, ax
    jnz rb_have
    mov ax, cx                  # some BIOSes answer in CX / DX
    mov bx, dx
rb_have:
    test bx, bx
    jnz rb_big                  # something above 16 MB
    cmp ax, 0x3000              # 12 MB
    jb rb_small
rb_big:
    clc
    ret
rb_small:
    stc
    ret

# ---- fill_vfmt: [0x520] = the pixel format of the 32-bit mode just set (mode info at 0x6000): bits per pixel | red position << 8 | green << 16
# | blue << 24. A card that does not describe 8+8+8 bits gets the usual 16, 8, 0 (red in the high byte of the three).
fill_vfmt:
    cmp byte ptr [0x601F], 8    # red mask size
    jne vf_default
    cmp byte ptr [0x6021], 8    # green
    jne vf_default
    cmp byte ptr [0x6023], 8    # blue
    jne vf_default
    movzx eax, byte ptr [0x6024]    # blue position
    shl eax, 8
    mov al, byte ptr [0x6022]       # green position
    shl eax, 8
    mov al, byte ptr [0x6020]       # red position
    shl eax, 8
    mov al, 32
    jmp vf_store
vf_default:
    mov eax, 0x00081020         # 32 bits, red 16, green 8, blue 0
vf_store:
    mov dword ptr [0x520], eax
    ret

# ---- bootcfg_load: read the boot settings sector. Sets [want_w], [want_h], [cfg_flags]. Never fails: every problem means 640x480.
.set BOOTCFG_LBA, 2040
bootcfg_load:
    mov word ptr [want_w], 640
    mov word ptr [want_h], 480
    mov byte ptr [want_depth], 0        # automatic: true colour where possible
    mov dword ptr [cfg_flags], 0
    cmp byte ptr [boot_drv], 0x80
    jb bc_done                  # a floppy: no settings
    mov ah, 0x41                # INT 13h extensions (LBA) needed
    mov bx, 0x55AA
    mov dl, byte ptr [boot_drv]
    int 0x13
    jc bc_done
    cmp bx, 0xAA55
    jne bc_done
    test cl, 1
    jz bc_done
    mov ah, 0x42                # read the sector to CFG_BUF
    call bc_io
    jc bc_done
    cmp dword ptr [CFG_BUF], 0x53455244     # "DRES"
    jne bc_done
    mov ax, word ptr [CFG_BUF + 4]          # width
    mov bx, word ptr [CFG_BUF + 6]          # height
    movzx cx, byte ptr [CFG_BUF + 8]        # state
    mov dx, ax
    add dx, bx
    add dx, cx
    add dx, 0xD5
    movzx di, byte ptr [CFG_BUF + 9]        # depth: 0 automatic, 1 true colour, 2 256 colours (an old sector has 0 here)
    add dx, di
    cmp dx, word ptr [CFG_BUF + 10]         # the check word
    jne bc_done
    mov dl, byte ptr [CFG_BUF + 9]
    mov byte ptr [want_depth], dl
    cmp cx, 2
    jae bc_reverted             # BC_TRIED: the last trial was never confirmed
    mov word ptr [want_w], ax
    mov word ptr [want_h], bx
    cmp cx, 1
    jne bc_done                 # BC_CONFIRMED: just use it
    mov byte ptr [CFG_BUF + 8], 2           # BC_TRIAL: write BC_TRIED FIRST, so that a hang in the mode switch cannot repeat
    add word ptr [CFG_BUF + 10], 1
    mov ah, 0x43
    call bc_io
    jc bc_nowrite               # cannot make it safe: do not try
    mov dword ptr [cfg_flags], 1            # BF_TRIAL
    ret
bc_nowrite:
    mov word ptr [want_w], 640
    mov word ptr [want_h], 480
    ret
bc_reverted:
    mov byte ptr [want_depth], 2            # the failed trial may have been true colour: 256 colours is the safe way
    mov dword ptr [cfg_flags], 2            # BF_REVERTED
bc_done:
    ret

bc_io:                          # AH = 42h (read) or 43h (write) of the settings sector; CF set on error
    mov si, offset cfg_dap
    mov dl, byte ptr [boot_drv]
    xor al, al
    int 0x13
    ret

.balign 4
cfg_dap:    .byte 0x10, 0
            .word 1             # one sector
            .word CFG_BUF       # offset
            .word 0             # segment
            .long BOOTCFG_LBA
            .long 0
.endif

# ---- pack_load: if the boot disk has an install pack at sector PK_LBA ("DPAK"), copy it to PK_DEST (above 1 MB, through the BIOS block move
# INT 15h/87h, 32 sectors at a time via a buffer below 640 KB). Sets [0x51C] = bytes loaded, or 0 (no pack, no memory, a read error).
# An installed disk has nothing at PK_LBA, so this costs one sector read there.
.set CFG_BUF, 0x6400               # scratch sector buffer (settings sector, pack header)
.set PK_LBA, 2048
.set PK_BUF, 0x8800                 # segment: the buffer is 0x88000..0x8FFFF, above the kernel image (<= 1000 sectors), below the stack
.set PK_DEST, 0x800000
.set PK_MAX, 0x400000
pack_load:
    mov dword ptr [0x51C], 0
    cmp byte ptr [boot_drv], 0x80
    jb pk_done                      # a floppy
    cmp dword ptr [0x514], 0x2C00   # PK_DEST + PK_MAX - 1 MB, in KB: without that much memory there is no room
    jb pk_done
    mov ah, 0x41                    # INT 13h extensions
    mov bx, 0x55AA
    mov dl, byte ptr [boot_drv]
    int 0x13
    jc pk_done
    cmp bx, 0xAA55
    jne pk_done
    test cl, 1
    jz pk_done
    mov dword ptr [pk_lba], PK_LBA  # the header sector first
    mov word ptr [pk_dap_n], 1
    mov word ptr [pk_dap_off], CFG_BUF
    mov word ptr [pk_dap_seg], 0
    call pk_read
    jc pk_done
    cmp dword ptr [CFG_BUF], 0x4B415044     # "DPAK"
    jne pk_done
    test dword ptr [CFG_BUF + 4], 511       # a whole number of sectors
    jnz pk_done
    cmp dword ptr [CFG_BUF + 4], 512
    jb pk_done
    cmp dword ptr [CFG_BUF + 4], PK_MAX
    ja pk_done
    mov eax, dword ptr [CFG_BUF + 4]
    mov dword ptr [pk_total], eax
    shr eax, 9
    mov dword ptr [pk_left], eax
    mov dword ptr [pk_dest], PK_DEST
pk_loop:
    mov eax, dword ptr [pk_left]
    cmp eax, 0
    je pk_ok
    cmp eax, 32
    jb pk_n
    mov eax, 32
pk_n:
    mov dword ptr [pk_n_now], eax
    mov word ptr [pk_dap_n], ax
    mov word ptr [pk_dap_off], 0
    mov word ptr [pk_dap_seg], PK_BUF
    call pk_read
    jc pk_fail
    mov eax, dword ptr [pk_n_now]
    shl eax, 8                      # sectors * 256 = words
    mov cx, ax
    mov eax, dword ptr [pk_dest]
    mov word ptr [pk_g_dst], ax
    shr eax, 16
    mov byte ptr [pk_g_dst + 2], al
    mov si, offset pk_gdt           # ES:SI = the block move table (ES is 0)
    mov ah, 0x87
    int 0x15
    jc pk_fail
    cmp ah, 0
    jne pk_fail
    mov eax, dword ptr [pk_n_now]
    sub dword ptr [pk_left], eax
    add dword ptr [pk_lba], eax
    shl eax, 9
    add dword ptr [pk_dest], eax
    jmp pk_loop
pk_ok:
    mov eax, dword ptr [pk_total]
    mov dword ptr [0x51C], eax
    ret
pk_fail:
    mov dword ptr [0x51C], 0
pk_done:
    ret

pk_read:                            # read [pk_dap_n] sectors at [pk_lba] as the DAP says; three tries; CF set on failure
    mov byte ptr [pk_try], 3
pk_again:
    mov eax, dword ptr [pk_lba]
    mov dword ptr [pk_dap_lba], eax
    mov si, offset pk_dap
    mov dl, byte ptr [boot_drv]
    mov ah, 0x42
    int 0x13
    jnc pk_read_ok
    dec byte ptr [pk_try]
    jz pk_read_bad
    xor ax, ax                      # reset the controller, try again
    mov dl, byte ptr [boot_drv]
    int 0x13
    jmp pk_again
pk_read_ok:
    clc
    ret
pk_read_bad:
    stc
    ret

.balign 4
pk_dap:     .byte 0x10, 0
pk_dap_n:   .word 0
pk_dap_off: .word 0
pk_dap_seg: .word 0
pk_dap_lba: .long 0
            .long 0
pk_lba:     .long 0
pk_total:   .long 0
pk_left:    .long 0
pk_dest:    .long 0
pk_n_now:   .long 0
pk_try:     .byte 0
.balign 4
pk_gdt:     .space 16               # (dummy, and the table itself: the BIOS fills them)
            .word 0xFFFF, 0x8000    # source: limit, base 0x88000 (low 16 bits)
            .byte 0x08, 0x93, 0, 0  # base bits 16-23, access (data, present), limit 16-19 and flags, base 24-31
            .word 0xFFFF            # destination: limit
pk_g_dst:   .word 0                 # base 0-15, set per block
            .byte 0, 0x93, 0, 0     # base 16-23 (per block), access
            .space 16               # (the BIOS's own code and stack segments)

boot_drv:   .byte 0
.balign 2
want_w:     .word 640
want_h:     .word 480
want_bpp:   .byte 8         # bits per pixel find_vbe_mode looks for
want_depth: .byte 0         # from the settings sector: 0 automatic, 1 true colour, 2 256 colours
fm_mode:    .word 0
fm_left:    .word 0
mp_off:     .word 0
mp_seg:     .word 0
.balign 4
cfg_flags:  .long 0

fail:                           # print the string at SI, then stop
1:  lodsb
    or al, al
    jz 2f
    mov ah, 0x0E
    mov bx, 7
    int 0x10
    jmp 1b
2:  hlt
    jmp 2b

msg_cpu: .asciz "DarcyINT: 80386 or newer required\r\n"
msg_a20: .asciz "DarcyINT: A20 gate failed\r\n"

# ---- CPU check: 8086 has flag bits 12-15 stuck at 1, a 286 has them stuck at 0 (real mode) ----
cpu_check:
    pushf
    xor ax, ax
    push ax
    popf                        # clear all flags
    pushf
    pop ax
    and ax, 0xF000
    cmp ax, 0xF000
    je cpu_old                  # 8086/8088
    mov ax, 0xF000
    push ax
    popf                        # try to set bits 12-15
    pushf
    pop ax
    and ax, 0xF000
    jz cpu_old                  # 80286
    popf                        # restore the caller's flags
    ret
cpu_old:
    mov si, offset msg_cpu
    jmp fail

# ---- A20 gate: test, then try BIOS, keyboard controller, fast gate (port 0x92) ----
# a20_check: ZF=1 if A20 is OFF (memory wraps at 1 MB), ZF=0 if it is ON
a20_check:
    push ds
    push es
    push si
    push di
    xor ax, ax
    mov ds, ax
    not ax
    mov es, ax                  # ES = FFFF
    mov si, 0x0600
    mov di, 0x0610              # FFFF:0610 = 0x100600, aliases 0000:0600 while A20 is off
    mov al, [si]
    push ax
    mov al, es:[di]
    push ax
    mov byte ptr [si], 0x00
    mov byte ptr es:[di], 0xFF
    cmp byte ptr [si], 0xFF     # equal -> the two addresses are the same memory -> A20 off
    pop ax
    mov es:[di], al             # put the original bytes back (mov/pop keep the flags)
    pop ax
    mov [si], al
    pop di
    pop si
    pop es
    pop ds
    ret

a20_poll:                       # keep checking for a while (hardware needs a moment); flags like a20_check
    mov cx, 0x4000
1:  call a20_check
    jnz 2f
    loop 1b
    xor ax, ax                  # ZF=1: still off
2:  ret

kbc_wait_write:                 # wait until the controller can take a byte (with a time limit)
    mov cx, 0xFFFF
1:  in al, 0x64
    test al, 2
    jz 2f
    loop 1b
2:  ret

kbc_wait_read:                  # wait until the controller has a byte for us (with a time limit)
    mov cx, 0xFFFF
1:  in al, 0x64
    test al, 1
    jnz 2f
    loop 1b
2:  ret

enable_a20:
    call a20_check
    jnz a20_done                # the BIOS already did it (the usual case)

    mov ax, 0x2401              # 1) BIOS service
    int 0x15
    call a20_poll
    jnz a20_done

    cli                         # 2) keyboard controller output port
    call kbc_wait_write
    mov al, 0xAD                #    disable the keyboard
    out 0x64, al
    call kbc_wait_write
    mov al, 0xD0                #    read output port
    out 0x64, al
    call kbc_wait_read
    in al, 0x60
    push ax
    call kbc_wait_write
    mov al, 0xD1                #    write output port
    out 0x64, al
    call kbc_wait_write
    pop ax
    or al, 2                    #    bit 1 = A20
    out 0x60, al
    call kbc_wait_write
    mov al, 0xAE                #    enable the keyboard again
    out 0x64, al
    call kbc_wait_write
    sti
    call a20_poll
    jnz a20_done

    in al, 0x92                 # 3) fast A20 gate
    or al, 2
    and al, 0xFE                #    never touch bit 0: it resets the machine
    out 0x92, al
    call a20_poll
    jnz a20_done

    mov si, offset msg_a20
    jmp fail
a20_done:
    ret

.balign 8
gdt:
    .quad 0x0000000000000000
    .quad 0x00CF9A000000FFFF    # 0x08 code, flat 4 GB
    .quad 0x00CF92000000FFFF    # 0x10 data, flat 4 GB
gdt_end:
gdt_desc:
    .word gdt_end - gdt - 1
    .long gdt

.code32
pm_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x9F000            # the stack is above the kernel image and its bss (which ends below 0x9A000: tools/checkmem.sh checks), below the BIOS data area
    call kmain
1:  hlt
    jmp 1b
