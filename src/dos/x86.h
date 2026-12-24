/* SPDX-License-Identifier: GPL-3.0-or-later
 * A 386 in real mode: its registers, its memory, and what each kind of instruction does.  The interpreter
 * (x86.c) and the recompiled code (tools/x86/gen.py) are built from the same functions, so they agree flag for flag.
 *
 * Time is counted in instructions.  Interrupts and other events are looked at only after an instruction that ends a
 * block (a jump, taken or not, a call, a return, port access, sti, popf), so both run the same way to the last bit. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { AX, CX, DX, BX, SP, BP, SI, DI };
enum { ES, CS, SS, DS, FS, GS };

typedef struct {
    union { uint32_t e; uint16_t x; struct { uint8_t l, h; }; } r[8];
    uint16_t s[6];
    uint16_t ip;
    uint8_t cf, of, af, df, ifl, tf;
    uint8_t pr;                             /* parity of this byte */
    uint32_t zr;                            /* zero flag: this is 0 */
    int32_t sr;                             /* sign flag: this is negative */
    uint32_t high;                          /* the flags above bit 11, as written */
    uint64_t now, next;                     /* instructions so far; when to look at the events */
    bool halted;
} X86;
extern X86 C;

#define E(n) (C.r[n].e)
#define X(n) (C.r[n].x)
#define L(n) (C.r[n].l)
#define H(n) (C.r[n].h)

/* ---- memory: 1 MB and the 64 KB above it in pages of 16 KB, so that EMS pages are mapped by a pointer ---- */
#define PAGES 68
extern uint8_t *x86_page[PAGES];            /* 0: video memory (or nothing) */
extern uint8_t pc_mem[PAGES << 14];         /* conventional memory and ROM */
static inline const uint8_t *pc_flat(uint32_t a) { return pc_mem + a; }
uint32_t vga_read(uint32_t a, int w);
bool vga_copy(uint32_t a, const uint8_t *from, uint32_t n);     /* writes n bytes, or false: not in this mode */
void vga_write(uint32_t a, int w, uint32_t v);
uint32_t pc_in(uint16_t port, int w);
void pc_out(uint16_t port, int w, uint32_t v);
void pc_events(void);                       /* called when now >= next */
void pc_rom(void);                          /* cs:ip is in the ROM: do the service there and return from it */
void x86_bad(const char *what);

/* conventional memory is one piece that never moves; everything else goes by the pages */
#define FLAT 0x9fffcu
/* Which pieces (of 1 << PIECE bytes) of conventional memory were written to: one bit for pc_borrow, which then need not copy all of it, and one for
 * rec.c, which looks again whether the code there is still the program's own. Who writes to pc_mem by another way than wr()
 * calls x86_wrote. The pieces are small because Desert Strike keeps variables within its code. */
#ifndef PIECE
#define PIECE 8
#endif
#define PIECES (0xa0000 >> PIECE)
extern uint8_t x86_dirty[1 << (21 - PIECE)];
enum { DIRTY_COPY = 1, DIRTY_CODE = 2, DIRTY = 3 };
static inline void x86_wrote(uint32_t a, uint32_t n) { uint32_t i; for (i = a >> PIECE; i <= (a + n - 1) >> PIECE; i++) x86_dirty[i & ((1 << (21 - PIECE)) - 1)] = DIRTY; }
#define INLINE static inline __attribute__((always_inline))
uint32_t rd_page(uint32_t a, int w);
void wr_page(uint32_t a, int w, uint32_t v);
void rd_block(uint8_t *to, uint32_t a, uint32_t n);     /* n bytes from there on, by the pages */
INLINE uint32_t rd(uint32_t a, int w)
{
    a &= 0x1fffff;
    if (__builtin_expect(a < FLAT, 1)) {
        const uint8_t *p = pc_mem + a;
        uint16_t h;
        uint32_t v;
        if (w == 1) return *p;
        if (w == 2) { memcpy(&h, p, 2); return h; }
        memcpy(&v, p, 4);
        return v;
    }
    return rd_page(a, w);
}
INLINE void wr(uint32_t a, int w, uint32_t v)
{
    a &= 0x1fffff;
    if (__builtin_expect(a < FLAT, 1)) {
        uint8_t *p = pc_mem + a;
        const uint16_t h = (uint16_t)v;
        x86_dirty[a >> PIECE] = DIRTY;
        if (w > 1) x86_dirty[(a + (uint32_t)w - 1) >> PIECE] = DIRTY;
        if (w == 1) *p = (uint8_t)v; else if (w == 2) memcpy(p, &h, 2); else memcpy(p, &v, 4);
        return;
    }
    wr_page(a, w, v);
}
#define LIN(seg, off) (((uint32_t)C.s[seg] << 4) + (off))

static inline uint32_t m_(int w) { return w == 4 ? ~0u : w == 2 ? 0xffffu : 0xffu; }
static inline int32_t sx(uint32_t v, int w) { return w == 4 ? (int32_t)v : w == 2 ? (int16_t)v : (int8_t)v; }

/* ---- registers by number and size ---- */
static inline uint32_t rg(int n, int w) { return w == 4 ? E(n) : w == 2 ? X(n) : n < 4 ? L(n) : H(n & 3); }
static inline void rs(int n, int w, uint32_t v)
{
    if (w == 4) E(n) = v; else if (w == 2) X(n) = (uint16_t)v; else if (n < 4) L(n) = (uint8_t)v; else H(n & 3) = (uint8_t)v;
}

/* ---- flags ---- */
static inline void szp(uint32_t v, int w) { C.zr = v & m_(w); C.sr = sx(v, w); C.pr = (uint8_t)v; }
static inline bool pf_(void) { return !(__builtin_popcount(C.pr) & 1); }
static inline bool cc(int n)
{
    bool r;
    switch (n >> 1) {
    case 0: r = C.of; break;
    case 1: r = C.cf; break;
    case 2: r = !C.zr; break;
    case 3: r = C.cf || !C.zr; break;
    case 4: r = C.sr < 0; break;
    case 5: r = pf_(); break;
    case 6: r = (C.sr < 0) != C.of; break;
    default: r = !C.zr || (C.sr < 0) != C.of; break;
    }
    return r != (n & 1);
}
static inline uint32_t flags_get(void)
{
    return C.cf | 2u | (uint32_t)pf_() << 2 | (uint32_t)C.af << 4 | (uint32_t)!C.zr << 6 | (uint32_t)(C.sr < 0) << 7
        | (uint32_t)C.tf << 8 | (uint32_t)C.ifl << 9 | (uint32_t)C.df << 10 | (uint32_t)C.of << 11 | C.high;
}
/* interrupts turned on: look at the waiting ones after the next instruction, not at the next timed event */
static inline void x86_ints_on(void) { if (!C.ifl && C.next > C.now + 1) C.next = C.now + 1; C.ifl = 1; }
static inline void flags_set(uint32_t f, int w)
{
    if (f & 0x200) x86_ints_on();
    C.cf = f & 1; C.pr = f & 4 ? 0 : 1; C.af = f >> 4 & 1; C.zr = !(f >> 6 & 1); C.sr = f & 0x80 ? -1 : 0;
    C.tf = f >> 8 & 1; C.ifl = f >> 9 & 1; C.df = f >> 10 & 1; C.of = f >> 11 & 1;
    C.high = w == 4 ? f & 0x47000 : (C.high & 0x40000) | (f & 0x7000);
}

/* ---- arithmetic ---- */
static inline uint32_t adc_(uint32_t a, uint32_t b, uint32_t c, int w)
{
    uint64_t r;
    uint32_t v;
    a &= m_(w); b &= m_(w);
    r = (uint64_t)a + b + c; v = (uint32_t)r;
    C.cf = r >> 8 * w & 1; C.of = ((a ^ v) & (b ^ v)) >> (8 * w - 1) & 1; C.af = (a ^ b ^ v) >> 4 & 1;
    szp(v, w);
    return v & m_(w);
}
static inline uint32_t sbb_(uint32_t a, uint32_t b, uint32_t c, int w)
{
    uint32_t v;
    a &= m_(w); b &= m_(w);
    v = a - b - c;
    C.cf = (uint64_t)a < (uint64_t)b + c; C.of = ((a ^ b) & (a ^ v)) >> (8 * w - 1) & 1; C.af = (a ^ b ^ v) >> 4 & 1;
    szp(v, w);
    return v & m_(w);
}
static inline uint32_t logic(uint32_t v, int w) { C.cf = C.of = C.af = 0; szp(v, w); return v & m_(w); }
static inline uint32_t alu(int op, uint32_t a, uint32_t b, int w)       /* 7 is cmp: its result is not stored */
{
    switch (op) {
    case 0: return adc_(a, b, 0, w);
    case 1: return logic(a | b, w);
    case 2: return adc_(a, b, C.cf, w);
    case 3: return sbb_(a, b, C.cf, w);
    case 4: return logic(a & b, w);
    case 6: return logic(a ^ b, w);
    default: return sbb_(a, b, 0, w);
    }
}
static inline uint32_t inc(uint32_t a, int w) { uint8_t c = C.cf; a = adc_(a, 1, 0, w); C.cf = c; return a; }
static inline uint32_t dec(uint32_t a, int w) { uint8_t c = C.cf; a = sbb_(a, 1, 0, w); C.cf = c; return a; }

uint32_t shift(int op, uint32_t a, uint32_t n, int w);                  /* rol ror rcl rcr shl shr shl sar */
/* the same with a count known here: rotations, by one through the carry */
INLINE uint32_t shift_c(int op, uint32_t a, uint32_t n, int w)
{
    const uint32_t bits = 8 * (uint32_t)w, m = m_(w);
    uint32_t v, i;
    if (op < 2 && n & 31) {
        a &= m;
        i = n & (bits - 1);
        if (op) i = (bits - i) & (bits - 1);
        v = i ? (a << i | a >> (bits - i)) & m : a;
        if (op) { C.cf = v >> (bits - 1) & 1; C.of = (v >> (bits - 1) ^ v >> (bits - 2)) & 1; }
        else { C.cf = v & 1; C.of = (v >> (bits - 1) & 1) ^ C.cf; }
        return v;
    }
    if (op == 2 && n == 1) {
        a &= m;
        v = (a << 1 | C.cf) & m;
        C.cf = a >> (bits - 1) & 1;
        C.of = (v >> (bits - 1) & 1) ^ C.cf;
        return v;
    }
    if (op == 3 && n == 1) {
        a &= m;
        v = a >> 1 | (uint32_t)C.cf << (bits - 1);
        C.cf = a & 1;
        C.of = (v >> (bits - 1) ^ v >> (bits - 2)) & 1;
        return v;
    }
    return shift(op, a, n, w);
}
uint32_t shld(uint32_t a, uint32_t b, uint32_t n, int w);
uint32_t shrd(uint32_t a, uint32_t b, uint32_t n, int w);
static inline uint32_t shl1(uint32_t a, uint32_t n, int w)              /* 0 < n < bits */
{
    uint32_t v = a << n;
    C.cf = (a & m_(w)) >> (8 * w - (int)n) & 1; C.of = (v >> (8 * w - 1) & 1) ^ C.cf; C.af = 0;
    szp(v, w);
    return v & m_(w);
}
static inline uint32_t shr1(uint32_t a, uint32_t n, int w)
{
    uint32_t v = (a &= m_(w)) >> n;
    C.cf = a >> (n - 1) & 1; C.of = (a >> (8 * w - 1) & 1) && n == 1; C.af = 0;
    szp(v, w);
    return v;
}
static inline uint32_t sar1(uint32_t a, uint32_t n, int w)
{
    int32_t v = sx(a, w) >> n;
    C.cf = sx(a, w) >> (n - 1) & 1; C.of = 0; C.af = 0;
    szp((uint32_t)v, w);
    return (uint32_t)v & m_(w);
}
void mul(uint32_t a, int w);
void imul1(uint32_t a, int w);
uint32_t imul2(uint32_t a, uint32_t b, int w);
bool div_(uint32_t a, int w);                                           /* false: divide error */
bool idiv_(uint32_t a, int w);
uint32_t bitop(int op, uint32_t a, uint32_t n, int w);                  /* bt bts btr btc; cf is the old bit */
uint32_t bsf(uint32_t old, uint32_t a, int w);
uint32_t bsr(uint32_t old, uint32_t a, int w);
void adjust(int op);                                                    /* daa das aaa aas, by opcode */
void aam(int n);
void aad(int n);

/* ---- stack ---- */
static inline void push(uint32_t v, int w) { X(SP) = (uint16_t)(X(SP) - w); wr(LIN(SS, X(SP)), w, v); }
static inline uint32_t pop(int w) { uint32_t v = rd(LIN(SS, X(SP)), w); X(SP) = (uint16_t)(X(SP) + w); return v; }
void pusha_(int w);
void popa_(int w);

/* ---- string instructions: op is the opcode with its lowest bit cleared; rep 0, 0xf2 or 0xf3; seg is the source's ---- */
void string_(int op, int w, int rep, int seg, bool a32);

extern unsigned x86_ints;                   /* counts them */
void x86_int(int n);                        /* push flags, cs, ip and go to vector n */
void x86_step(void);                        /* interpret one instruction */
void x86_run_until(uint64_t when);          /* run (recompiled where it can) */
bool x86_rec_run(uint64_t when);                     /* run recompiled blocks from cs:ip until then or until an event is due; false: there is none */
extern bool x86_use_rec;
extern uint16_t *x86_seen;                  /* [1 << 20]: the segment of each block the interpreter ran, by address */
extern uint32_t x86_hook[6];                /* x86_on_hook(n) is called before the block at this address runs */
extern void (*x86_on_hook)(int n);
void rec_hook(void);                        /* after a change of x86_hook */
extern void (*x86_on_call)(void);           /* the interpreter has just entered a routine (for traces) */
/* n string moves of 4 bytes one after the other, forward: at once where that is the same */
static inline void movsd_row(int seg, int n)
{
    const uint32_t size = 4u * (uint32_t)n, from = LIN(seg, X(SI)) & 0x1fffff, to = LIN(ES, X(DI)) & 0x1fffff;
    const uint8_t *p;
    if (!C.df && X(SI) + size <= 0x10000 && X(DI) + size <= 0x10000 && to + size <= FLAT && from < PAGES << 14 &&
        (from & 0x3fff) + size <= 0x4000 && (p = x86_page[from >> 14]) != 0 && (p += from & 0x3fff, p + size <= pc_mem + to || p >= pc_mem + to + size)) {
        uint8_t *q = pc_mem + to;
        int i;
        x86_wrote(to, size);
        for (i = 0; i < n; i++) { uint32_t v; memcpy(&v, p + i * 4, 4); memcpy(q + i * 4, &v, 4); }
        X(SI) = (uint16_t)(X(SI) + size); X(DI) = (uint16_t)(X(DI) + size);
        return;
    }
    while (n--) {
        const uint16_t d = (uint16_t)(C.df ? -4 : 4);
        wr(LIN(ES, X(DI)), 4, rd(LIN(seg, X(SI)), 4)); X(SI) = (uint16_t)(X(SI) + d); X(DI) = (uint16_t)(X(DI) + d);
    }
}
/* rows of n of them, register step added to di between two rows, as the games draw a tile */
INLINE void movsd_rows(int seg, int n, int rows, int step)
{
    const uint32_t size = 4u * (uint32_t)n, all = size * (uint32_t)rows, by = X(step), di = X(DI), over = (by + size) * (uint32_t)(rows - 1) + size;
    const uint32_t from = LIN(seg, X(SI)) & 0x1fffff, to = LIN(ES, di) & 0x1fffff;
    const uint8_t *p;
    int y;
    if (!C.df && X(SI) + all <= 0x10000 && di + over <= 0x10000 && to + over <= FLAT && from < PAGES << 14 &&
        (from & 0x3fff) + all <= 0x4000 && (p = x86_page[from >> 14]) != 0 && (p += from & 0x3fff, p + all <= pc_mem + to || p >= pc_mem + to + over)) {
        uint8_t *q = pc_mem + to;
        __builtin_prefetch(p + 32);
        for (y = 0; y < rows; y++) {
            __builtin_prefetch(q + 32, 1);                                  /* the next tile's place */
            memcpy(q, p, size);
            x86_dirty[(uint32_t)(q - pc_mem) >> PIECE] = DIRTY;
            x86_dirty[((uint32_t)(q - pc_mem) + size - 1) >> PIECE] = DIRTY;
            q += size + by; p += size;
        }
        X(SI) = (uint16_t)(X(SI) + all);
        alu(0, di + over - size - by, by, 2);                               /* the flags of the last addition */
        X(DI) = (uint16_t)(di + over);
        return;
    }
    for (y = 0; y < rows; y++) {
        if (y) X(DI) = (uint16_t)alu(0, X(DI), X(step), 2);
        movsd_row(seg, n);
    }
}

static inline bool x86_due(void) { return C.now >= C.next; }

/* "loop $", the games' way to wait and most of all they run: as many rounds at once as pass until x86_rec_run would
 * look at the events or return, so that the state is what single rounds make */
extern uint64_t rec_until;                  /* x86_rec_run's `when` */
static inline void rec_delay(uint16_t self, uint16_t after)
{
    const uint64_t to = C.next < rec_until ? C.next : rec_until;
    const uint32_t left = X(CX) ? X(CX) : 0x10000;
    uint32_t n = to > C.now + 1 ? to - C.now < left ? (uint32_t)(to - C.now) : left : 1;
    C.now += n;
    X(CX) = (uint16_t)(left - n);
    C.ip = n == left ? after : self;
}
