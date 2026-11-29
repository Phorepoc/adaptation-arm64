/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* Rung L2 C entry, running high (TTBR1) with the MMU on. PL011 polled console.
 * Provenance: basis: spec: Arm PL011 TRM (DDI 0183) UARTDR/UARTFR; devicetree spec v0.4 (FDT header).
 *   derived: new code (our own). not-read: Linux amba-pl011 (GPL). */
typedef unsigned long u64; typedef unsigned int u32;
#define KVA_OFF 0xFFFFFF8000000000UL
static volatile u32 *const uart = (volatile u32 *)(KVA_OFF + 0x09000000UL);
static void putc_(char c) { while (uart[0x18 / 4] & (1 << 5)) {} uart[0] = (u32)c; }
static void puts_(const char *s) { for (; *s; s++) { if (*s == '\n') putc_('\r'); putc_(*s); } }
static void hex(u64 v) { puts_("0x"); for (int i = 60; i >= 0; i -= 4) putc_("0123456789ABCDEF"[(v >> i) & 15]); }
static u32 be32(const unsigned char *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u64 sysreg_sctlr(void) { u64 v; __asm__ volatile("mrs %0, sctlr_el1" : "=r"(v)); return v; }
static u64 sysreg_el(void) { u64 v; __asm__ volatile("mrs %0, CurrentEL" : "=r"(v)); return v >> 2; }

void kmain_high(u64 dtb_pa, u64 entry_el) {
    puts_("\nBOOTSTRAP MMU ON\n");
    puts_("  entered at EL"); putc_('0' + (char)entry_el); puts_(", now EL"); putc_('0' + (char)sysreg_el());
    puts_(", SCTLR_EL1 "); hex(sysreg_sctlr()); puts_("\n  kmain_high at "); hex((u64)&kmain_high);
    puts_("\n  DTB pa "); hex(dtb_pa);
    const unsigned char *dtb = (const unsigned char *)(dtb_pa + KVA_OFF);   /* read through the high map */
    if (dtb_pa && be32(dtb) == 0xd00dfeed) { puts_(" magic ok, size "); hex(be32(dtb + 4)); }
    else puts_(" NO DTB");
    puts_("\nBOOTSTRAP DONE (L3 = nkern next)\n");
    for (;;) __asm__ volatile("wfe");
}
