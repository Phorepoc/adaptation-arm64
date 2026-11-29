/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* board.c -- Phorepoc AArch64 rung L3 board: PL011 console, a minimal FDT reader (GIC addresses), GICv3
 * (distributor + this CPU's redistributor + the ICC system-register CPU interface), the generic timer tick, and
 * kmain_high (entered from the L2 bootstrap with the MMU on, running high).
 * Provenance:
 *   basis:   spec: Arm GICv3/v4 architecture spec (IHI 0069): GICD_CTLR, GICR_WAKER, GICR_IGROUPR0/ISENABLER0/
 *            IPRIORITYR, ICC_SRE/PMR/IGRPEN1/IAR1/EOIR1; Arm ARM D11 (generic timer CNTV_*); devicetree spec v0.4
 *            (FDT structure block); PL011 TRM; QEMU virt's DT binding "arm,gic-v3" (reg = dist, redist)
 *   derived: new code (our own)
 *   not-read: Linux irq-gic-v3.c / arm_arch_timer.c (GPL)
 */
typedef unsigned long u64; typedef unsigned int u32; typedef unsigned char u8;
#define KVA_OFF 0xFFFFFF8000000000UL
#define PA2VA(p) ((u64)(p) + KVA_OFF)

static volatile u32 *uart = (volatile u32 *)PA2VA(0x09000000UL);
static void kputc(char c) { while (uart[0x18 / 4] & (1 << 5)) {} uart[0] = (u32)c; }
void kputs(const char *s) { for (; *s; s++) { if (*s == '\n') kputc('\r'); kputc(*s); } }
void kputdec(unsigned long long v) { char b[21]; int i = 20; b[i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); kputs(b + i); }
void kputhex(u64 v) { kputs("0x"); for (int i = 60; i >= 0; i -= 4) kputc("0123456789ABCDEF"[(v >> i) & 15]); }

/* ---- FDT: find the first node whose compatible list holds `compat`, return its reg (2 cells addr, 2 size) ---- */
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int fdt_reg(const u8 *fdt, const char *compat, u64 *reg, int nreg)
{
    if (be32(fdt) != 0xd00dfeed) return -1;
    const u8 *st = fdt + be32(fdt + 8); const char *strs = (const char *)fdt + be32(fdt + 12);
    const u8 *p = st; int match = 0, depth = 0, mdepth = -1; const u8 *regp = 0; u32 reglen = 0;
    for (;;) {
        u32 tok = be32(p); p += 4;
        if (tok == 1) {
            depth++; regp = 0; match = 0;
            if (compat[0] == '/') {                             /* "/name": match a node-name prefix (memory@...) */
                const char *a = compat + 1, *b = (const char *)p;
                while (*a && *a == *b) { a++; b++; }
                if (!*a) { match = 1; mdepth = depth; }
            }
            while (*p) p++; p = (const u8 *)(((u64)p + 4) & ~3UL);
        }
        else if (tok == 2) { if (match && depth == mdepth) break; depth--; match = 0; regp = 0; }
        else if (tok == 3) {
            u32 len = be32(p), no = be32(p + 4); const char *name = strs + no; const u8 *val = p + 8;
            if (streq(name, "compatible")) for (u32 o = 0; o < len; ) { if (streq((const char *)val + o, compat)) { match = 1; mdepth = depth; } while (o < len && val[o]) o++; o++; }
            if (streq(name, "reg")) { regp = val; reglen = len; }
            p = (const u8 *)(((u64)(val + len) + 3) & ~3UL);
            if (match && regp) break;
        } else if (tok == 4) {}
        else return -1;
    }
    if (!match || !regp) return -1;
    int n = 0;
    if (compat[0] == '/' && reglen >= 16 && nreg >= 2) {         /* /name: (address, size) of the first entry */
        reg[0] = (u64)be32(regp) << 32 | be32(regp + 4); reg[1] = (u64)be32(regp + 8) << 32 | be32(regp + 12); return 2;
    }
    for (u32 o = 0; o + 8 <= reglen && n < nreg; o += 16) reg[n++] = (u64)be32(regp + o) << 32 | be32(regp + o + 4);
    return n;
}

/* ---- GICv3 ---- */
static volatile u8 *gicd, *gicr;
#define R32(b, o) (*(volatile u32 *)((b) + (o)))
#define TIMER_INTID 27          /* the EL1 virtual timer PPI */
static void gic_init(void)
{
    R32(gicd, 0x0) = (1 << 4) | (1 << 1) | 1;               /* GICD_CTLR: ARE, EnableGrp1, EnableGrp0 */
    R32(gicr, 0x14) &= ~(1u << 1);                           /* GICR_WAKER.ProcessorSleep = 0 */
    while (R32(gicr, 0x14) & (1u << 2)) {}                   /* wait ChildrenAsleep = 0 */
    volatile u8 *sgi = gicr + 0x10000;
    R32(sgi, 0x80) |= 1u << TIMER_INTID;                     /* GICR_IGROUPR0: group 1 */
    *(volatile u8 *)(sgi + 0x400 + TIMER_INTID) = 0x80;      /* GICR_IPRIORITYR */
    R32(sgi, 0x100) = 1u << TIMER_INTID;                     /* GICR_ISENABLER0 */
    u64 v;
    __asm__ volatile("mrs %0, S3_0_C12_C12_5" : "=r"(v));    /* ICC_SRE_EL1 */
    __asm__ volatile("msr S3_0_C12_C12_5, %0; isb" : : "r"(v | 1));
    __asm__ volatile("msr S3_0_C4_C6_0, %0" : : "r"(0xffUL)); /* ICC_PMR_EL1 */
    __asm__ volatile("msr S3_0_C12_C12_7, %0; isb" : : "r"(1UL)); /* ICC_IGRPEN1_EL1 */
}

/* ---- generic timer ---- */
static u64 tick_tval;
static void timer_arm(void) { __asm__ volatile("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb" : : "r"(tick_tval), "r"(1UL)); }

void timer_tick(void);          /* board_threads.cpp: drives the REAL TScheduler */
void irq_dispatch(void)
{
    u64 iar;
    __asm__ volatile("mrs %0, S3_0_C12_C12_0" : "=r"(iar));  /* ICC_IAR1_EL1 */
    u32 id = (u32)iar & 0xffffff;
    if (id >= 1020) return;                                  /* spurious */
    if (id == TIMER_INTID) timer_arm();
    __asm__ volatile("msr S3_0_C12_C12_1, %0; isb" : : "r"(iar));  /* ICC_EOIR1_EL1: EOI before any switch */
    if (id == TIMER_INTID) timer_tick();
}

void exc_fatal(u64 kind, u64 esr, u64 elr, u64 far)
{
    kputs("\nFATAL exception kind "); kputdec(kind); kputs(" ESR "); kputhex(esr); kputs(" ELR "); kputhex(elr);
    kputs(" FAR "); kputhex(far); kputs("\n");
    for (;;) __asm__ volatile("wfe");
}

/* L5 (TPhysAddr is 64-bit under LP64, fix F25): with -m 6G QEMU virt RAM runs 1 GB .. 7 GB, so it crosses the
   4 GB physical line. Read the RAM range from the DTB /memory node, map the LAST GB of RAM high with one more L1
   block in the TTBR1 table, and write + read back a pattern there through a 64-bit physical address. */
typedef u64 TPhysAddr64;
extern u64 pt_l1_ttbr1[];
static void ram_above_4g_check(const u8 *fdt)
{
    u64 reg[2];
    if (fdt_reg(fdt, "/memory", reg, 2) != 2) { kputs("  [L5] no /memory node\n"); return; }
    TPhysAddr64 base = reg[0], top = reg[0] + reg[1];
    kputs("  [L5] RAM from DTB: "); kputhex(base); kputs(" .. "); kputhex(top); kputs("\n");
    if (top <= 0x100000000UL) { kputs("  [L5] RAM ends below 4 GB (run with MEM=6G)\n"); return; }
    TPhysAddr64 blk = (top - 1) & ~0x3FFFFFFFUL;                 /* the last 1 GB block of RAM, PA > 4 GB */
    u64 slot = 8;                                                /* VA KVA_OFF + 8 GB: unused by the 2 GB map */
    pt_l1_ttbr1[slot] = blk | 0x401 | (3 << 8) | (1 << 2);       /* AF, ISH, normal WB (MAIR attr1) */
    __asm__ volatile("dsb ishst; tlbi vmalle1is; dsb ish; isb" ::: "memory");
    TPhysAddr64 pa = top - 4096;
    volatile u64 *va = (volatile u64 *)(KVA_OFF + (slot << 30) + (pa - blk));
    for (int i = 0; i < 512; i++) va[i] = pa ^ (u64)i * 0x9E3779B97F4A7C15UL;
    int bad = 0;
    for (int i = 0; i < 512; i++) if (va[i] != (pa ^ (u64)i * 0x9E3779B97F4A7C15UL)) bad++;
    kputs(bad ? "L5 RAM ABOVE 4G FAIL" : "L5 RAM ABOVE 4G PASS"); kputs(": wrote+read 4 KB at PA "); kputhex(pa);
    kputs(" via VA "); kputhex((u64)va); kputs("\n");
}

extern char vectors_el1[];
void board_threads_setup(void);
void kmain_high(u64 dtb_pa, u64 entry_el)
{
    kputs("\nBOOTSTRAP MMU ON (entered at EL"); kputdec(entry_el); kputs(")\n");
    __asm__ volatile("msr vbar_el1, %0; isb" : : "r"(vectors_el1));
    u64 reg[2];
    if (fdt_reg((const u8 *)PA2VA(dtb_pa), "arm,gic-v3", reg, 2) != 2) { kputs("L3: no arm,gic-v3 in the DTB\n"); for (;;) {} }
    kputs("  GICv3 from DTB: GICD "); kputhex(reg[0]); kputs(" GICR "); kputhex(reg[1]); kputs("\n");
    gicd = (volatile u8 *)PA2VA(reg[0]); gicr = (volatile u8 *)PA2VA(reg[1]);
    gic_init();
    u64 frq; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frq));
    tick_tval = frq / 100;
    kputs("  generic timer "); kputdec(frq); kputs(" Hz, tick 100 Hz (CNTV, PPI 27)\n");
    ram_above_4g_check((const u8 *)PA2VA(dtb_pa));
    board_threads_setup();
    timer_arm();
    __asm__ volatile("msr daifclr, #2");
    for (;;) __asm__ volatile("wfi");                        /* the idle thread */
}
