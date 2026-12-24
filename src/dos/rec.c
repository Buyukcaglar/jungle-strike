/* SPDX-License-Identifier: GPL-3.0-or-later
 * Runs recompiled blocks.  A block is used only while the bytes it was made from are in memory. */
#include "rec.h"
#include "pc.h"
#include <stdio.h>
#include <stdlib.h>

/* What is needed each time a block runs lies in one line of the processor's cache. to, next: where its last two runs led. */
typedef struct __attribute__((aligned(32))) {
    void (*run)(void);
    uint32_t at;                            /* its linear address */
    uint32_t to[2];
    uint16_t next[2];
    uint16_t seg, size;
    uint32_t seen;                          /* age_of its bytes when they were compared */
    int8_t hook, idle;
    bool same;                              /* they were the program's own */
} Block;
typedef struct { uint64_t last, mask; } BlockEnd;       /* the bytes after the last whole eight */
static BlockEnd *block_end;
static uint32_t piece_age[PIECES + 2];      /* counts how often the piece was found written to */
#ifdef REC_PROF                             /* a profile: instructions and runs of each block, for REC_PROF=FILE of the environment */
uint64_t rec_prof[65536][2];
#endif
static Block *block;
static uint16_t at[1 << 20];                /* linear address: number of its block + 1 */
static uint8_t image[(1 << 20) + 16];
static uint16_t load;

static inline uint64_t get8(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
/* The other thing they do while they wait: looking through a table of 256 keys for one that is down,
 *     test byte [bx+table],1 / je next / .. / next: inc bl / jne again
 * All keys that are up but the last are passed at once, as far as no event falls among them. */
static const uint8_t scan_code[18] = { 0xf6, 0x87, 0, 0, 1, 0x74, 7, 0xb0, 0xff, 0xc6, 0x87, 0, 0, 0x80, 0xfe, 0xc3, 0x75, 0xee };
static bool is_scan(const uint8_t *p)
{
    int i;
    for (i = 0; i < 18; i++) if (p[i] != scan_code[i] && i != 2 && i != 3 && i != 11 && i != 12) return false;
    return true;
}

void rec_init(uint16_t load_seg)
{
    int i;
    uint32_t a;
    load = load_seg;
    memset(at, 0, sizeof at);
    if (!block) {
        char *p = calloc((size_t)rec_count + 2, sizeof *block);
        block = (Block *)(void *)(p + (32 - ((uintptr_t)p & 31)) % 32);
        block_end = calloc((size_t)rec_count + 1, sizeof *block_end);
    }
    for (i = 0; i < PIECES + 2; i++) piece_age[i] = 1;
    for (a = 0; a < 1 << 20; a++) image[a] = x86_page[a >> 14] ? x86_page[a >> 14][a & 0x3fff] : 0;
    for (i = 0; i < rec_count && i < 0xfffe; i++) {
        const RecBlock *b = &rec_blocks[i];
        uint32_t n = b->size & 7u;
        a = ((uint32_t)(load + b->seg) << 4) + b->off;
        at[a] = (uint16_t)(i + 1);
        block[i + 1] = (Block){ .run = b->run, .at = a, .to = {~0u, ~0u}, .seg = (uint16_t)(load + b->seg), .size = b->size };
        block_end[i + 1].mask = n ? ~0ull >> (64 - 8 * n) : 0;
        block_end[i + 1].last = get8(image + a + (b->size & ~7u)) & block_end[i + 1].mask;
    }
    for (i = 0; rec_idle[i].off; i++) {
        a = ((uint32_t)load << 4) + rec_idle[i].off;
        if (at[a]) block[at[a]].idle = (int8_t)(i + 1);
    }
    for (a = (uint32_t)load << 4; a < 0xa0000 - 18; a++) if (at[a] && is_scan(image + a)) block[at[a]].idle = -1;
}
void rec_hook(void)
{
    int i;
    for (i = 1; i <= rec_count && i < 0xffff; i++) block[i].hook = 0;
    for (i = 0; i < 6; i++) if (at[x86_hook[i] & 0xfffff]) block[at[x86_hook[i] & 0xfffff]].hook = (int8_t)(i + 1);
}
uint64_t rec_until;
volatile unsigned rec_now;
void rec_name(unsigned n, char *to, int size)
{
    static const char *const what[] = {"written rows", "interpreter", "events", "bios and dos", "scene", "sound", "leaving the frame", "rest", "finding the next block", "skipping", "borrow", "return", "map",
        "is it shown", "vga picture", "vga copy", "string", "sound card", "things", "texts", "link", "frame"};
    if (n > 65000) snprintf(to, (size_t)size, "%s", n < NOW_COUNT ? what[n - NOW_ROW] : "?");
    else if (n && n <= (unsigned)rec_count) snprintf(to, (size_t)size, "%04x:%04x", rec_blocks[n - 1].seg, rec_blocks[n - 1].off);
    else snprintf(to, (size_t)size, "-");
}
/* The games wait in small loops (rec_idle: where a round begins) for an interrupt or the vertical blank. When a round has
 * brought back the very state of the processor it began with, taken as long as the one before it, and no interrupt came,
 * then all rounds do the same until something can happen: as many as surely end before that are taken at once. */
#ifdef REC_PROF
uint32_t rec_interp[1 << 20];               /* where the interpreter had to begin a block */
#endif
uint64_t rec_skipped, rec_ran;              /* for tests: instructions not run one by one; blocks run */
static void idle(int which)
{
    static struct { X86 c; unsigned ints; uint32_t took; int which; } last;
    X86 a, b;
    const uint64_t took64 = C.now - last.c.now, moved = C.next - last.c.next;
    const uint32_t took = took64 < 5000 ? (uint32_t)took64 : 0;
    bool same;
    memcpy(&a, &C, sizeof a); memcpy(&b, &last.c, sizeof b);                /* with what lies between the members */
    a.now = b.now = a.next = b.next = 0;
    if (rec_idle[which - 1].al) a.r[AX].l = b.r[AX].l = 0;                  /* what the round reads first, anew */
    same = last.which == which && last.ints == x86_ints && took && !memcmp(&a, &b, sizeof a);
    if (same && took == last.took && (moved == 0 || moved == took)) {
        uint64_t to = pc_quiet();
        if (!moved && C.next < to) to = C.next;                             /* else each round looks at the events itself */
        if (rec_until < to) to = rec_until;
        if (to > C.now + 4 * (uint64_t)took) {
            const uint64_t n = (to - C.now) / took - 2, by = n * took;
            C.now += by; rec_skipped += by;
            if (moved) C.next += by;
        }
    }
    memcpy(&last.c, &C, sizeof C); last.ints = x86_ints; last.took = same ? took : 0; last.which = which;
}
static void scan(uint32_t at_)
{
    const uint64_t to = C.next < rec_until ? C.next : rec_until;
    const uint32_t table = LIN(DS, X(BX)) + (uint32_t)(pc_flat(at_)[2] | pc_flat(at_)[3] << 8);
    uint32_t n = 0, most = 255u - L(BX);
    if (X(BX) + 0x100u + (uint32_t)(pc_flat(at_)[2] | pc_flat(at_)[3] << 8) > 0x10000 || table + 256 > FLAT || to <= C.now + 8) return;
    if ((to - C.now) / 4 - 1 < most) most = (uint32_t)((to - C.now) / 4 - 1);
    while (n < most && !(pc_flat(table)[n] & 1)) n++;
    L(BX) = (uint8_t)(L(BX) + n);
    C.now += 4 * n; rec_skipped += 4 * n;
}
/* The games write themselves some hundred little routines that draw eight pixels each, one for every pattern of clear ones:
 * a row of a few kinds of instructions and a return. Here they are done without the general interpreter's work, by the same
 * operations. False: the code is something else. */
static int row_size(const uint8_t *p)       /* of the instruction, 0: none of these */
{
    switch (p[0]) {
    case 0xa4: case 0xa5: case 0x47: case 0xac: case 0xad: case 0xc3: return 1;
    case 0x83: return p[1] == 0xc7 ? 3 : 0;                                 /* add di, n */
    case 0x86: return p[1] == 0xc4 ? 2 : 0;                                 /* xchg ah, al */
    case 0x26: return (p[1] == 0x88 || p[1] == 0x89) && p[2] == 0x45 ? 4 : 0;       /* mov es:[di+n], al or ax */
    case 0x66:
        if (p[1] == 0xa5 || p[1] == 0xad) return 2;
        if (p[1] == 0x0f && p[2] == 0xc8) return 3;                         /* bswap eax */
        return p[1] == 0x26 && p[2] == 0x89 && p[3] == 0x45 ? 5 : 0;        /* mov es:[di+n], eax */
    }
    return 0;
}
/* What a row does, worked out when it is first met and again when its page was written to: only moves of what the source has
 * at the same place, forward (steps), or something else that is done instruction by instruction (steps 0). */
typedef struct { uint32_t at, age; uint8_t steps, insns, size, step[13]; } Row;     /* step: bytes to copy; 0x80 | n: add di, n; INC: inc di */
enum { INC = 0xc1 };
static bool row_slowly(const uint8_t *p, int n)
{
    uint32_t v;
    for (;; p += row_size(p)) switch (p[0]) {
    case 0xa4: wr(LIN(ES, X(DI)), 1, rd(LIN(DS, X(SI)), 1)); X(SI)++; X(DI)++; break;
    case 0xa5: v = rd(LIN(DS, X(SI)), 2); wr(LIN(ES, X(DI)), 2, v); X(SI) = (uint16_t)(X(SI) + 2); X(DI) = (uint16_t)(X(DI) + 2); break;
    case 0x47: X(DI) = (uint16_t)inc(X(DI), 2); break;
    case 0xac: L(AX) = (uint8_t)rd(LIN(DS, X(SI)), 1); X(SI)++; break;
    case 0xad: X(AX) = (uint16_t)rd(LIN(DS, X(SI)), 2); X(SI) = (uint16_t)(X(SI) + 2); break;
    case 0x83: X(DI) = (uint16_t)alu(0, X(DI), (uint32_t)(int8_t)p[2], 2); break;
    case 0x86: X(AX) = __builtin_bswap16(X(AX)); break;
    case 0x26: v = LIN(ES, (uint16_t)(X(DI) + (int8_t)p[3])); if (p[1] == 0x88) wr(v, 1, L(AX)); else wr(v, 2, X(AX)); break;
    case 0x66:
        if (p[1] == 0xa5) { v = rd(LIN(DS, X(SI)), 4); wr(LIN(ES, X(DI)), 4, v); X(SI) = (uint16_t)(X(SI) + 4); X(DI) = (uint16_t)(X(DI) + 4); }
        else if (p[1] == 0xad) { E(AX) = rd(LIN(DS, X(SI)), 4); X(SI) = (uint16_t)(X(SI) + 4); }
        else if (p[1] == 0x0f) E(AX) = __builtin_bswap32(E(AX));
        else wr(LIN(ES, (uint16_t)(X(DI) + (int8_t)p[4])), 4, E(AX));
        break;
    default:                                                                /* c3 */
        C.now += (uint64_t)n + 1;
        C.ip = (uint16_t)pop(2);
        return true;
    }
}
/* of the pieces k to l. Ages only grow, so their sum tells whether any of them was written to. */
static inline uint32_t age_of(uint32_t k, uint32_t l)
{
    uint32_t age = 0;
    for (; k <= l; k++) {
        if (x86_dirty[k] & DIRTY_CODE) { x86_dirty[k] &= DIRTY_COPY; piece_age[k]++; }
        age += piece_age[k];
    }
    return age;
}
static bool row(uint32_t at_)
{
    static Row rows[1024];
    Row *r = &rows[(at_ >> 4 ^ at_ >> 14) & 1023];
    uint32_t age;
    int i;
    if (at_ > FLAT - 256 || C.df) return false;
    age = age_of(at_ >> PIECE, (at_ + 255) >> PIECE);                       /* 21 instructions are shorter than that */
    if (r->at != at_ || r->age != age) {
        const uint8_t *p = pc_flat(at_);
        int n = 0, s = 0, size = 0;
        bool moves = true;
        for (; (i = row_size(p)) != 0 && *p != 0xc3 && n < 20; p += i, n++) {
            const int c = p[0] == 0xa4 ? 1 : p[0] == 0xa5 ? 2 : p[0] == 0x66 && p[1] == 0xa5 ? 4 : p[0] == 0x47 ? INC : p[0] == 0x83 && p[2] < 64 ? 0x80 | p[2] : 0;
            if (!c || s == 13) moves = false; else { r->step[s++] = (uint8_t)c; size += c & 0x3f; }
        }
        r->at = at_; r->age = age;
        r->insns = i && *p == 0xc3 ? (uint8_t)(n + 1) : 0;
        r->steps = moves ? (uint8_t)s : 0;
        r->size = (uint8_t)size;
    }
    if (!r->insns) return false;
    if (r->steps) {
        const uint32_t from = LIN(DS, X(SI)) & 0x1fffff, to = LIN(ES, X(DI));
        const uint8_t *p;
        if (X(SI) + r->size <= 0x10000 && X(DI) + r->size < 0x10000 && to + r->size <= FLAT && from < PAGES << 14 && (from & 0x3fff) + r->size <= 0x4000 &&
            (p = x86_page[from >> 14]) != 0 && (p += from & 0x3fff, p + r->size <= pc_mem + to || p >= pc_mem + to + r->size)) {
            uint8_t *q = pc_mem + to;
            const uint8_t *const p0 = p;
            uint32_t di = X(DI);
            x86_wrote(to, r->size + 1u);
            for (i = 0; i < r->steps; i++) {
                const int c = r->step[i];
                if (c == INC) { di = inc(di, 2); q++; }
                else if (c & 0x80) { di = alu(0, di, (uint32_t)(c & 0x3f), 2); q += c & 0x3f; }
                else {
                    if (c == 4) { uint32_t v; memcpy(&v, p, 4); memcpy(q, &v, 4); }
                    else if (c == 2) { uint16_t v; memcpy(&v, p, 2); memcpy(q, &v, 2); }
                    else *q = *p;
                    p += c; q += c; di += (uint32_t)c;
                }
            }
            X(SI) = (uint16_t)(X(SI) + (p - p0)); X(DI) = (uint16_t)di;
            C.now += r->insns;
            C.ip = (uint16_t)pop(2);
            return true;
        }
    }
    return row_slowly(pc_flat(at_), r->insns - 1);
}
/* are the bytes the block was made from in memory? */
static bool compare(Block *b)
{
    const uint8_t *p = pc_flat(b->at), *q = image + b->at;      /* conventional memory is one piece: no EMS below A0000h */
    const BlockEnd *e = &block_end[b - block];
    const uint32_t n = b->size;
    uint32_t i;
    for (i = 0; i + 8 <= n; i += 8) if (get8(p + i) != get8(q + i)) return false;
    return (get8(p + i) & e->mask) == e->last;
}
static inline bool own(Block *b)
{
    const uint32_t age = age_of(b->at >> PIECE, (b->at + b->size - 1) >> PIECE);
    if (b->seen != age) {
        b->seen = age;
        b->same = compare(b);
    }
    return b->same;
}
bool x86_rec_run(uint64_t when)                      /* runs blocks until an event is due or there is none */
{
    bool any = false;
    unsigned ran = 0;
    Block *b, *from = NULL;                 /* the one that ran before */
    rec_until = when;
    do {
        const uint32_t a = LIN(CS, C.ip);
        if (a >= 0xa0000) break;
        if (from && from->to[0] == a) b = &block[from->next[0]];
        else if (from && from->to[1] == a) b = &block[from->next[1]];
        else {
            if (!at[a]) { from = NULL; goto other; }
            b = &block[at[a]];
            if (from) { from->to[1] = from->to[0]; from->next[1] = from->next[0]; from->to[0] = a; from->next[0] = at[a]; }
        }
        from = NULL;
        if (C.s[CS] != b->seg || !own(b)) goto other;
        if (__builtin_expect(b->hook | b->idle, 0)) {
            if (b->hook && x86_on_hook) x86_on_hook(b->hook - 1);
            if (b->idle) { rec_now = NOW_SKIP; if (b->idle > 0) idle(b->idle); else scan(a); }
        }
#ifdef REC_PROF
        { const uint64_t t0 = C.now; b->run(); rec_prof[at[a]][0] += C.now - t0; rec_prof[at[a]][1]++; }
#else
        rec_now = (unsigned)(b - block);
        __builtin_prefetch(&block[b->next[0]]);
        b->run(); ran++;
        rec_now = NOW_NEXT;
#endif
        any = true;
        from = b;
        continue;
other:
        rec_now = NOW_ROW;
        if (x86_seen || !row(a)) break;                                /* x86_seen: a test wants to know all that has no block */
        any = true;
        rec_now = NOW_NEXT;
    } while (C.now < when && !x86_due() && !C.halted);
    rec_ran += ran;
    return any;
}
bool rec_original(uint32_t a)
{
    uint32_t i;
    if (a < (uint32_t)load << 4 || a >= 0xa0000) return false;
    if (memcmp(pc_flat(a), image + a, 8)) return false;
    for (i = 0; i < 8 && !image[a + i]; i++) { }
    return i < 8;
}
