#ifndef DCYC_ACPI_H
#define DCYC_ACPI_H
#include "types.h"

/* Turning a real PC off (M26). The firmware describes how in its ACPI tables: the FADT gives the PM1 control ports, and the DSDT (or an SSDT)
 * has a small object _S5 with the two "sleep type" numbers of the soft-off state. Powering off is then one write: (type << 10) | bit 13
 * to the PM1a port (and to PM1b if there is one). acpi_find only READS tables (no port is touched here), so it is tested on the host with
 * a made-up memory; kernel/power.c does the port writes. */
struct acpi_off {
    u32 pm1a, pm1b;            /* PM1 control block ports (pm1b = 0: there is none) */
    u16 typ_a, typ_b;          /* SLP_TYPa / SLP_TYPb of S5 */
    u32 smi_cmd;               /* if SCI_EN (bit 0 of PM1a) is not set yet: write acpi_enable to this port first (0 = nothing to do) */
    u8  acpi_enable;
};

enum { ACPI_OK = 0, ACPI_NO_RSDP, ACPI_NO_TABLES, ACPI_NO_FADT, ACPI_BAD_FADT, ACPI_NO_S5 };

/* How a physical address becomes a pointer: the kernel runs with a flat 4 GB view, so the default is the address itself.
 * The host test gives its own (bounds-checked) reader; it returns 0 when [phys, phys+len) is not available. */
typedef const u8 *(*acpi_reader)(u32 phys, u32 len);
void acpi_set_reader(acpi_reader r);
void acpi_set_rsdp(u32 phys);                  /* the RSDP address the firmware reported (UEFI has no BIOS area to search); 0 = search the BIOS area */

int  acpi_find(struct acpi_off *out);          /* ACPI_OK, or why not (nothing is written to *out then) */
const char *acpi_error(int code);              /* a short English reason for the boot log */
#endif
