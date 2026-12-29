// Records what an arm64 processor does with random instructions. See README.md for the format of the results.

#include <errno.h>
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/ucontext.h>
#include <sys/wait.h>
#include <unistd.h>

#include "classes.h"

#define COUNT(a) (sizeof(a) / sizeof(*(a)))

typedef __uint128_t u128;

// ---------------------------------------------------------------- memory

// Fixed addresses, so that results with addresses in them mean the same everywhere. Around the code there is memory for
// loads relative to PC, which reach 1 MB in both directions. Nothing else is close to it, so branches end in a signal.
#define AREA 0x9000000000u
#define CODE (AREA + 0x200000)
#define CODE_SIZE 0x4000
#define DATA (AREA + 0x400000)
#define DATA_SIZE 0x30000
// Addresses in registers are in the middle of the data: the largest offset is 64 KB.
#define POINTERS (DATA + 0x14000)
#define POINTERS_SIZE 0x2000

struct state {
    uint64_t x[31], sp, nzcv, fpcr, fpsr, pc;
    u128 v[32];
    uint64_t caller_sp;
    int signal;
};
_Static_assert(offsetof(struct state, sp) == 248 && offsetof(struct state, nzcv) == 256 && offsetof(struct state, v) == 288 && offsetof(struct state, caller_sp) == 800, "state.S");

extern const char run_start[], run_slot[], run_leave[], run_end[];
#define SLOT (CODE + (uint64_t)(run_slot - run_start))
#define BRK 0xd4200000u
#define NOP 0xd503201fu

static uint64_t mix(uint64_t z) {
    z += 0x9e3779b97f4a7c15;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
    z = (z ^ z >> 27) * 0x94d049bb133111eb;
    return z ^ z >> 31;
}

// Before each instruction, memory holds a function of the address.
static uint64_t memory_at(uint64_t address) {
    uint64_t low = mix(address & ~7ull), shift = (address & 7) * 8;
    return shift ? low >> shift | mix((address & ~7ull) + 8) << (64 - shift) : low;
}

static uint64_t *pristine;

static void map(uint64_t at, size_t size) {
    if (mmap((void *)at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED) {
        perror("mmap");
        exit(1);
    }
    for (uint64_t a = at; a < at + size; a += 8) *(uint64_t *)a = mix(a);
}

static void set_up_memory(void) {
    void *code = mmap((void *)CODE, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    if (code != (void *)CODE) {
        if (code != MAP_FAILED) munmap(code, CODE_SIZE);
        code = mmap((void *)CODE, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT | MAP_FIXED, -1, 0);
    }
    if (code != (void *)CODE) {
        fprintf(stderr, "no memory for code at %#llx: %s\n", (unsigned long long)CODE, strerror(errno));
        exit(1);
    }
    pthread_jit_write_protect_np(0);
    for (int i = 0; i < CODE_SIZE / 4; i++) ((uint32_t *)code)[i] = BRK;
    memcpy(code, run_start, run_end - run_start);
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(code, CODE_SIZE);
    map(AREA, CODE - AREA);
    map(CODE + CODE_SIZE, DATA - CODE - CODE_SIZE);
    map(DATA, DATA_SIZE);
    pristine = malloc(DATA_SIZE);
    memcpy(pristine, (void *)DATA, DATA_SIZE);
}

// ---------------------------------------------------------------- running instructions

static struct state now;

static void on_signal(int signal, siginfo_t *info, void *context) {
    (void)info;
    _STRUCT_MCONTEXT *m = ((ucontext_t *)context)->uc_mcontext;
    memcpy(now.x, &m->__ss, 31 * 8);
    now.sp = m->__ss.__sp;
    now.pc = m->__ss.__pc;
    now.nzcv = m->__ss.__cpsr & 0xf0000000;
    now.fpsr = m->__ns.__fpsr;
    now.fpcr = m->__ns.__fpcr;
    memcpy(now.v, m->__ns.__v, sizeof now.v);
    now.signal = signal;
    m->__ss.__x[28] = (uint64_t)&now;
    m->__ss.__pc = CODE + (run_leave - run_start);
}

static void set_up_signals(void) {
    stack_t stack = {.ss_sp = malloc(1 << 17), .ss_size = 1 << 17};
    sigaltstack(&stack, NULL);
    struct sigaction action = {.sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    int signals[] = {SIGILL, SIGTRAP, SIGFPE, SIGBUS, SIGSEGV};
    for (size_t i = 0; i < COUNT(signals); i++) sigaction(signals[i], &action, NULL);
}

static void run(const struct state *before, const uint32_t *insns, int count, struct state *after) {
    uint32_t *slot = (uint32_t *)SLOT;
    pthread_jit_write_protect_np(0);
    for (int i = 0; i < 4; i++) slot[i] = i < count ? insns[i] : NOP;
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(slot, 16);
    now = *before;
    now.signal = 0;
    now.pc = SLOT + 4 * count;
    ((void (*)(struct state *))CODE)(&now);
    *after = now;
    // These two are not part of the results.
    after->x[18] = before->x[18];
    after->x[28] = before->x[28];
}

// ---------------------------------------------------------------- random values

static uint64_t random_state;

static uint64_t rnd(void) { return mix(random_state += 0x9e3779b97f4a7c15); }
static uint64_t below(uint64_t n) { return rnd() % n; }
static uint64_t ones(int bits) { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }

// An integer that has to be rounded to become a number of half, single or double precision, close to halfway.
static uint64_t tie(void) {
    int precision = (int[]){11, 24, 53}[below(3)], shift = 1 + below(64 - precision);
    uint64_t upper = (rnd() & ones(precision)) | 1ull << (precision - 1);
    return (upper << shift | 1ull << (shift - 1)) + below(3) - 1;
}

static uint64_t integer(int bits) {
    uint64_t v;
    switch (below(14)) {
    case 0: v = 0; break;
    case 1: v = ~0ull; break;
    case 2: v = 1; break;
    case 3: v = (1ull << (bits - 1)) + below(3); break;
    case 4: v = (1ull << (bits - 1)) - 1 - below(3); break;
    case 5: v = 1ull << below(bits); break;
    case 6: v = below(256); break;
    case 7: v = -below(256); break;
    case 8: v = tie(); break;
    case 9: v = -tie(); break;
    default: v = rnd(); break;
    }
    return v & ones(bits);
}

struct format { int bits, fraction, bias; };
static struct format format_of(int bits) {
    return bits == 16 ? (struct format){16, 10, 15} : bits == 32 ? (struct format){32, 23, 127} : (struct format){64, 52, 1023};
}

static uint64_t fraction(struct format f) {
    uint64_t all = ones(f.fraction);
    switch (below(6)) {
    case 0: return 0;
    case 1: return all - below(2);
    case 2: return below(4);
    case 3: {  // close to halfway between two numbers of the next smaller format
        int rest = f.bits == 64 ? 29 : f.bits == 32 ? 13 : 5;
        return (((rnd() & all) >> rest << rest | 1ull << (rest - 1)) + below(3) - 1) & all;
    }
    case 4: return (rnd() & 15) << (f.fraction - 4);
    default: return rnd() & all;
    }
}

// The bits of a floating-point number, or of a NaN
static uint64_t number(int bits) {
    struct format f = format_of(bits);
    int top = 2 * f.bias + 1, exponent;
    uint64_t sign = (rnd() & 1) << (bits - 1), quiet = 1ull << (f.fraction - 1);
    switch (below(17)) {
    case 0: return sign;
    case 1: return sign | (uint64_t)top << f.fraction;
    case 2: return sign | (uint64_t)top << f.fraction | quiet | (below(2) ? rnd() & (quiet - 1) : 0);
    case 3: return sign | (uint64_t)top << f.fraction | (1 + rnd() % (quiet - 1));
    case 4:  // the smallest and largest numbers
        return sign | (uint64_t[]){1, ones(f.fraction), 1ull << f.fraction, ((uint64_t)top << f.fraction) - 1}[below(4)];
    case 5: return sign | (rnd() & ones(f.fraction)) >> below(f.fraction);
    case 6: {  // 1/2, 1, 3/2, 2, 5/2, ...
        double v = (double)(1 + below(16)) / 2;
        union { __fp16 h; uint16_t b; } h = {.h = v};
        union { float s; uint32_t b; } s = {.s = v};
        union { double d; uint64_t b; } d = {.d = v};
        return sign | (bits == 16 ? h.b : bits == 32 ? s.b : d.b);
    }
    case 7: case 8:  // limits of integers
        exponent = f.bias + (int[]){7, 8, 15, 16, 31, 32, 63, 64}[below(8)];
        if (exponent >= top) exponent = top - 1;
        return sign | (((uint64_t)exponent << f.fraction) + below(5) - 2);
    case 9: return rnd() & ones(bits);
    case 10: case 11: exponent = f.bias + (int)below(2 * f.fraction + 6) - f.fraction - 3; break;
    case 12: exponent = below(f.fraction + 3); break;
    case 13: exponent = top - 1 - below(4); break;
    case 14: exponent = f.bias / 2 + below(8) - 4; break;      // the product of two is tiny
    case 15: exponent = f.bias + f.bias / 2 + below(4); break;  // the product of two is huge
    default: {  // around the limits of the next smaller format
        struct format g = format_of(bits == 64 ? 32 : 16);
        exponent = f.bias + (below(2) ? g.bias - 1 + (int)below(3) : -g.bias - g.fraction - 1 + (int)below(g.fraction + 5));
        break;
    }
    }
    if (exponent < 0) exponent = 0;
    if (exponent >= top) exponent = top - 1;
    return sign | (uint64_t)exponent << f.fraction | fraction(f);
}

// ---------------------------------------------------------------- random states

static struct state base;

static uint64_t get(const u128 *v, int bits, int lane) { return ((const uint64_t *)v)[lane * bits / 64] >> lane * bits % 64 & ones(bits); }
static void put(u128 *v, int bits, int lane, uint64_t to) {
    uint64_t *half = &((uint64_t *)v)[lane * bits / 64];
    int shift = lane * bits % 64;
    *half = (*half & ~(ones(bits) << shift)) | (to & ones(bits)) << shift;
}

static u128 vector(int bits, bool floating) {
    u128 v = 0;
    for (int i = 0; i < 128 / bits; i++) put(&v, bits, i, floating ? number(bits) : integer(bits));
    return v;
}

// The size of the elements for `struct class.lanes`, and whether they are numbers
static int lane_bits(char lanes, uint32_t insn, bool *floating) {
    int size = insn >> 22 & 3, high = insn >> 19 & 15;
    *floating = true;
    switch (lanes) {
    case 'f': return size & 1 ? 64 : 32;
    case 'h': return 16;
    case 'p': return size == 0 ? 32 : size == 1 ? 64 : 16;
    case 'c':
        *floating = below(2);
        return *floating && size != 1 ? (size & 1 ? 64 : 32) : 8 << size;
    case 'n': *floating = below(4) == 0 && high > 1; return high >= 8 ? 64 : high >= 4 ? 32 : high >= 2 ? 16 : 8;
    case 'i': *floating = false; return 8 << size;
    default: *floating = false; return 8 << below(4);
    }
}

static void random_vector(struct state *s, int n, char lanes, uint32_t insn) {
    bool floating;
    int bits = lane_bits(lanes, insn, &floating);
    if (lanes == 't' && below(4)) {
        for (int i = 0; i < 16; i++) put(&s->v[n], 8, i, below(80));
        return;
    }
    if (below(5) == 0) {
        bits = 16 << below(3);
        floating = below(2);
    }
    s->v[n] = vector(bits, floating);
}

static double as_double(uint64_t b, int bits) {
    if (bits == 16) { union { uint16_t b; __fp16 h; } u = {.b = b}; return u.h; }
    if (bits == 32) { union { uint32_t b; float s; } u = {.b = b}; return u.s; }
    union { uint64_t b; double d; } u = {.b = b};
    return u.d;
}
static uint64_t of_double(double v, int bits) {
    if (bits == 16) { union { uint16_t b; __fp16 h; } u = {.h = v}; return u.b; }
    if (bits == 32) { union { uint32_t b; float s; } u = {.s = v}; return u.b; }
    union { uint64_t b; double d; } u = {.d = v};
    return u.b;
}

// Independent operands are rarely equal, and sums rarely cancel out.
static void relate(struct state *s, uint32_t insn, const struct class *c) {
    int n = insn >> 5 & 31, m = insn >> 16 & 31, a = c->registers[3] == 'v' ? insn >> 10 & 31 : insn & 31;
    bool floating;
    int bits = lane_bits(c->lanes, insn, &floating);
    bool amounts = !floating && below(2);  // for shifts by the amounts in Vm
    for (int i = 0; i < 128 / bits; i++) {
        uint64_t x = get(&s->v[n], bits, i), y = get(&s->v[m], bits, i), sign = 1ull << (bits - 1);
        if (amounts) {
            put(&s->v[m], bits, i, (rnd() & ~0xffull) | ((below(2 * bits + 6) - bits - 3) & 0xff));
        } else if (!floating) {
            put(&s->v[m], bits, i, x + below(3) - 1);
        } else {
            double product = as_double(x, bits) * as_double(y, bits);
            switch (below(6)) {
            case 0: put(&s->v[m], bits, i, x); break;
            case 1: put(&s->v[m], bits, i, x ^ sign); break;
            case 2: put(&s->v[m], bits, i, (x + below(3) - 1) ^ (below(2) ? sign : 0)); break;
            case 3: put(&s->v[a], bits, i, of_double(-product, bits)); break;
            case 4: put(&s->v[a], bits, i, of_double(-product, bits) + below(3) - 1); break;
            default: put(&s->v[a], bits, i, of_double(product, bits) + below(3) - 1); break;
            }
        }
    }
}

static uint64_t general(void) { return below(3) ? integer(64) : integer(32) | (below(2) ? rnd() << 32 : 0); }

static uint64_t pointer(void) { return POINTERS + (below(4) ? below(POINTERS_SIZE) & ~15ull : below(POINTERS_SIZE)); }

static uint64_t *general_register(struct state *s, int n, bool sp) { return n < 31 ? &s->x[n] : sp ? &s->sp : NULL; }

static void random_state_for(struct state *s, uint32_t insn, const struct class *c) {
    static const int at[] = {0, 5, 16, 10};
    *s = base;
    s->nzcv = below(16) << 28;
    if (c->kind == FLOATING && below(2)) {
        s->fpcr = below(4) << 22 | (uint64_t)(below(3) == 0) << 24 | (uint64_t)(below(3) == 0) << 25
            | (uint64_t)(below(8) == 0) << 19 | (uint64_t)(below(16) == 0) << 26;
    }
    if (c->kind == LIST) s->fpsr = rnd() & 0x0800009f;
    // Addresses last: a register can have more than one role.
    for (int i = 0; i < 4; i++) {
        int n = insn >> at[i] & 31;
        char role = c->registers[i];
        uint64_t *x = general_register(s, n, role == 's');
        if ((role == 'x' || role == 's' || role == 'b') && x) *x = general();
        if (role == 'v' || role == 'b') random_vector(s, n, c->lanes, insn);
        if (role == 'e') {
            random_vector(s, n, c->lanes, insn);
            random_vector(s, n & 15, c->lanes, insn);
        }
        if (role == '4') for (int k = 0; k < 4; k++) random_vector(s, (n + k) & 31, '.', insn);
    }
    if (c->registers[1] == 'v' && c->registers[2] == 'v' && below(4) == 0) relate(s, insn, c);
    if (c->registers[1] == 'x' && c->registers[2] == 'x' && below(8) == 0) {
        uint64_t *n = general_register(s, insn >> 5 & 31, false), *m = general_register(s, insn >> 16 & 31, false);
        if (n && m) *m = *n + below(3) - 1;
    }
    if (c->registers[1] == 'm') {
        int n = insn >> 5 & 31;
        uint64_t to = pointer();
        *general_register(s, n, true) = n == 31 ? to & ~15ull : to;  // SP has to be aligned
        uint64_t *rm = general_register(s, insn >> 16 & 31, false);
        if (c->registers[2] == 'o' && rm) {
            uint64_t offset = below(4) ? below(256) : -below(256), junk = rnd() << 32;
            int option = insn >> 13 & 7;
            *rm = option == 2 ? (offset & 255) | junk : option == 6 ? (uint32_t)offset | junk : offset;
        }
        // Compare-and-swap: often what is in memory
        if ((insn & 0x3f000000) == 0x08000000 && insn >> 21 & 1 && below(2)) {
            int size = insn >> 30, rs = insn >> 16 & 31;
            bool pair = !(insn >> 23 & 1);
            uint64_t low = memory_at(s->x[n < 31 ? n : 0]), high = memory_at(s->x[n < 31 ? n : 0] + 8);
            if (n == 31) low = memory_at(s->sp), high = memory_at(s->sp + 8);
            if (pair && size == 0) high = low >> 32 | rnd() << 32, low = (uint32_t)low | rnd() << 32;
            if (!pair && size < 3) low = (low & ones(8 << size)) | rnd() << (8 << size);
            if (rs != n && rs < 31) s->x[rs] = low;
            if (pair && rs + 1 != n && rs + 1 < 31) s->x[rs + 1] = high;
        }
    }
    if (c->kind == LIST && (insn & 0xfff80000) == 0xd5080000 && (insn & 31) < 31) s->x[insn & 31] = pointer();
    if (c->kind == BRANCH && c->registers[1] == 'x' && (insn >> 5 & 31) < 31) s->x[insn >> 5 & 31] = CODE + 0x1000 + 4 * below(0xc00);
    s->x[18] = base.x[18];
    s->x[28] = base.x[28];
}

// ---------------------------------------------------------------- random instructions

static bool is_general(char role) { return role && strchr("xsbmo", role); }

// Not the registers that the recorder needs: x18 belongs to the system, x28 to state.S.
static uint32_t avoid_registers(uint32_t insn, const char *roles) {
    static const int at[] = {0, 5, 16, 10};
    for (int i = 0; i < 4; i++) {
        while (is_general(roles[i]) && ((insn >> at[i] & 31) == 18 || (insn >> at[i] & 31) == 28)) {
            insn = (insn & ~(31u << at[i])) | (uint32_t)below(32) << at[i];
        }
    }
    return insn;
}

// Signatures and keys of pointers are different on each machine.
static bool is_secret(uint32_t insn) {
    return (insn & 0x7fffc000) == 0x5ac10000 || (insn & 0xffe0fc00) == 0x9ac03000;
}

// Whether Arm leaves open what a load or store does, because it uses a register twice
static bool is_unpredictable(uint32_t insn) {
    int t = insn & 31, n = insn >> 5 & 31, t2 = insn >> 10 & 31, s = insn >> 16 & 31;
    bool load = insn >> 22 & 1, vector = insn >> 26 & 1;
    if ((insn & 0x3a000000) == 0x28000000) {
        bool writes_back = insn >> 23 & 1;
        return (load && t == t2) || (writes_back && !vector && n != 31 && (t == n || t2 == n));
    }
    if ((insn & 0x3b200400) == 0x38000400) return !vector && t == n && n != 31;
    if ((insn & 0x3f800000) == 0x08000000) {
        bool pair = insn >> 21 & 1;
        if (pair && insn >> 31 == 0) {  // compare-and-swap of a pair, of even registers
            return s == 17 || t == 17 || s == 27 || t == 27;
        }
        if (load) return pair && t == t2;
        return s == t || (pair && s == t2) || (s == n && n != 31);
    }
    return false;
}

static bool random_instruction(uint32_t form, const struct class *c, uint32_t *out) {
    uint32_t insn = ((uint32_t)rnd() & ~c->mask) | c->value;
    // Put the bits of the number of the form into the places that `forms` names.
    for (uint32_t rest = c->forms, bit; (bit = rest & -rest); rest -= bit, form >>= 1) insn = (insn & ~bit) | (form & 1 ? bit : 0);
    insn = avoid_registers(insn, c->registers);
    if (is_secret(insn) || (c->kind == MEMORY && is_unpredictable(insn))) return false;
    if ((c->lanes == 'n') && (insn >> 19 & 15) == 0) return false;  // class vector-constant
    if ((insn & 0x3f000000) == 0x08000000) {
        // Fields without a register hold 31.
        bool pair = insn >> 21 & 1, ordered = insn >> 23 & 1, load = insn >> 22 & 1;
        if (!pair || ordered || insn >> 31 == 0) insn |= 31 << 10;
        if (ordered ? !pair : load && !(pair && insn >> 31 == 0)) insn |= 31 << 16;
    }
    if ((insn & 0x3f20fc00) == 0x3820c000) insn |= 31 << 16;  // ldapr
    if ((insn & 0x3f200c00) == 0x38200800 && (insn >> 16 & 31) == (insn >> 5 & 31)) return false;  // no address
    if (c->registers[2] == 'x' && (insn & 0x3e800000) == 0x0c800000 && below(2)) insn |= 31 << 16;  // the usual step
    if ((insn & 0x3b000000) == 0x18000000) {  // not from the code itself
        uint64_t address = SLOT + ((int32_t)(insn << 8) >> 11 & ~3);
        if (address + 16 > CODE && address < CODE + CODE_SIZE) return false;
    }
    if (c->kind == BRANCH) {
        int64_t offset = (insn & 0x7c000000) == 0x14000000 ? (int32_t)(insn << 6) >> 4 : (insn & 0x7e000000) == 0x36000000
            ? (int32_t)(insn << 13) >> 16 & ~3 : (int32_t)(insn << 8) >> 11 & ~3;
        uint64_t target = SLOT + offset;
        if (c->registers[1] != 'x' && target >= CODE && target < CODE + (run_end - run_start)) return false;
    }
    *out = insn;
    return true;
}

// Load exclusive, perhaps something else, and store exclusive. Returns the number of instructions.
static int exclusive_sequence(uint32_t form, uint32_t *insns, struct state *s) {
    uint32_t size = form & 3, pair = form >> 2 & 1, acquire = form >> 3 & 1, release = form >> 4 & 1, variant = form >> 5 & 3;
    bool store_loaded = form >> 7 & 1;
    if (pair && size < 2) return 0;
    uint32_t r[6];  // address, loaded, loaded 2, stored, stored 2, status: all different
    for (int i = 0; i < 6; i++) {
    again:
        r[i] = below(31);
        if (r[i] == 18 || r[i] == 28) goto again;
        for (int k = 0; k < i; k++) if (r[k] == r[i]) goto again;
    }
    if (store_loaded) r[3] = r[1], r[4] = r[2];
    uint32_t common = size << 30 | 0x08000000 | pair << 21 | r[0] << 5;
    *s = base;
    s->nzcv = below(16) << 28;
    for (int i = 1; i < 6; i++) s->x[r[i]] = general();
    s->x[r[0]] = pointer() & ~(uint64_t)((pair ? 2u << size : 1u << size) - 1);
    int n = 0;
    if (variant != 3) insns[n++] = common | 1 << 22 | 31 << 16 | acquire << 15 | (pair ? r[2] : 31) << 10 | r[1];
    if (variant == 1) insns[n++] = 0xd5033f5f;                          // clrex
    if (variant == 2) insns[n++] = 0x91000400 | r[1] << 5 | r[1];       // add x, x, #1
    insns[n++] = common | r[5] << 16 | release << 15 | (pair ? r[4] : 31) << 10 | r[3];
    return n;
}

// ---------------------------------------------------------------- results

// Everything here is shared with the child process that runs the instructions. If an instruction ends that process
// instead of causing a signal, as in some emulators, the parent starts another one that goes on after it.
#define ROOM ((size_t)1 << 30)
struct form { int attempts, good, bad; };
static struct shared {
    int form, wanted;
    bool second_round, running;
    struct form forms[1 << 12];
    uint64_t cases, faults[32], ended, unstable;
    size_t size;
    uint8_t *out;
} *shared;

static void write_bytes(const void *p, size_t n) {
    if (shared->size + n > ROOM) abort();
    memcpy(shared->out + shared->size, p, n);
    shared->size += n;
}
static void write8(uint8_t v) { write_bytes(&v, 1); }
static void write32(uint32_t v) { write_bytes(&v, 4); }
static void write64(uint64_t v) { write_bytes(&v, 8); }

// Registers of `s` that are not as in `than`. Returns their number.
static int write_registers(const struct state *s, const struct state *than) {
    int count = 0;
    for (int i = 0; i < 32; i++) {
        uint64_t v = i < 31 ? s->x[i] : s->sp;
        if (v == (i < 31 ? than->x[i] : than->sp)) continue;
        write8(i);
        write64(v);
        count++;
    }
    for (int i = 0; i < 32; i++) {
        if (s->v[i] == than->v[i]) continue;
        bool short_one = s->v[i] >> 64 == 0;
        write8(32 + i + (short_one ? 64 : 0));
        write_bytes(&s->v[i], short_one ? 8 : 16);
        count++;
    }
    return count;
}

enum { FPCR_BEFORE = 1, FPCR_AFTER = 2, FPSR_BEFORE = 4, FPSR_AFTER = 8, PC_AFTER = 16 };

static void write_case(const uint32_t *insns, int count, const struct state *before, const struct state *after) {
    uint64_t next = SLOT + 4 * count;
    bool complete = after->signal == 0;
    int flags = (before->fpcr ? FPCR_BEFORE : 0) | (complete && after->fpcr != before->fpcr ? FPCR_AFTER : 0) | (before->fpsr ? FPSR_BEFORE : 0)
        | (complete && after->fpsr != before->fpsr ? FPSR_AFTER : 0) | (complete && after->pc != next ? PC_AFTER : 0);
    size_t start = shared->size;
    write8(count);
    write8(flags);
    write8(before->nzcv >> 28 << 4 | (complete ? after->nzcv : before->nzcv) >> 28);
    write8(after->signal);
    write8(0), write8(0), write8(0);  // numbers of registers before and after, and of changed words in memory
    for (int i = 0; i < count; i++) write32(insns[i]);
    if (flags & FPCR_BEFORE) write32(before->fpcr);
    if (flags & FPCR_AFTER) write32(after->fpcr);
    if (flags & FPSR_BEFORE) write32(before->fpsr);
    if (flags & FPSR_AFTER) write32(after->fpsr);
    if (flags & PC_AFTER) write64(after->pc);
    shared->out[start + 4] = write_registers(before, &base);
    if (!complete) return;
    shared->out[start + 5] = write_registers(after, before);
    const uint64_t *data = (const uint64_t *)DATA;
    int words = 0;
    for (size_t at = 0; at < DATA_SIZE / 8; at += 512) {
        if (memcmp(data + at, pristine + at, 4096) == 0) continue;
        for (size_t i = at; i < at + 512; i++) {
            if (data[i] == pristine[i]) continue;
            write32(i * 8);
            write64(data[i]);
            words++;
        }
    }
    shared->out[start + 6] = words;
}

static void restore_memory(void) {
    if (memcmp((void *)DATA, pristine, DATA_SIZE)) memcpy((void *)DATA, pristine, DATA_SIZE);
}

static bool same(const struct state *a, const struct state *b) {
    return a->signal == b->signal && a->pc == b->pc && (a->signal
        || (!memcmp(a->x, b->x, sizeof a->x) && a->sp == b->sp && a->nzcv == b->nzcv && a->fpcr == b->fpcr && a->fpsr == b->fpsr
            && !memcmp(a->v, b->v, sizeof a->v)));
}

// ---------------------------------------------------------------- recording

static uint64_t seed = 1;
static double scale = 1;
static int patience = 16;

static int forms_of(const struct class *c) { return c->kind == LIST ? (int)COUNT(list) : 1 << __builtin_popcount(c->forms); }

#define CASES_IN_A_CLASS 12000
#define FAULTS_IN_A_FORM 3

// Runs instructions of one form until there are enough results.
static void record_form(const struct class *c, int number, struct form *form) {
    static struct state before, after, again;
    bool uses_memory = c->kind == MEMORY || c->kind == LIST || c->kind == EXCLUSIVE;
    for (; form->attempts < 4 * shared->wanted + 16 && form->good < shared->wanted; ) {
        if (form->good == 0 && form->bad >= patience) return;
        random_state = mix(mix(mix(seed) + (c - classes)) + number) + (uint64_t)form->attempts++ * 0x632be59bd9b4e019;
        uint32_t insns[4];
        int count = 1;
        if (c->kind == EXCLUSIVE) {
            count = exclusive_sequence(number, insns, &before);
            if (count == 0) return;
        } else if (c->kind == LIST) {
            insns[0] = list[number];
            if ((insns[0] & 31) == 0) insns[0] = avoid_registers(insns[0] | below(32), c->registers);
        } else if (!random_instruction(number, c, insns)) {
            continue;
        }
        if (c->kind != EXCLUSIVE) random_state_for(&before, insns[0], c);

        shared->running = true;
        run(&before, insns, count, &after);
        shared->running = false;
        // A branch arrives somewhere without instructions, and causes a signal there.
        if (c->kind == BRANCH && after.pc != SLOT) after.signal = 0;
        size_t start = shared->size;
        if (!after.signal || form->bad < FAULTS_IN_A_FORM || after.signal != SIGILL) write_case(insns, count, &before, &after);
        if (uses_memory) restore_memory();
        // Once more: what is not the same the second time does not belong into the results.
        run(&before, insns, count, &again);
        if (c->kind == BRANCH && again.pc != SLOT) again.signal = 0;
        if (uses_memory) restore_memory();
        if (!same(&after, &again)) {
            shared->size = start;
            shared->unstable++;
        } else if (after.signal) {
            form->bad++;
            shared->faults[after.signal]++;
        } else {
            form->good++;
            shared->cases++;
        }
    }
}

// Every form gets its number of results first. If too many forms are undefined, the others get more in a second round.
static void record_forms(const struct class *c) {
    for (;;) {
        for (; shared->form < forms_of(c); shared->form++) {
            struct form *form = &shared->forms[shared->form];
            if (!shared->second_round || form->good) record_form(c, shared->form, form);
        }
        int defined = 0;
        for (int i = 0; i < forms_of(c); i++) defined += shared->forms[i].good != 0;
        if (shared->second_round || !defined || shared->cases >= CASES_IN_A_CLASS * scale) return;
        shared->second_round = true;
        shared->wanted = CASES_IN_A_CLASS * scale / defined + 1;
        shared->form = 0;
    }
}

static void make_base(void) {
    random_state = 0;
    for (int i = 0; i < 31; i++) base.x[i] = rnd();
    base.sp = POINTERS & ~15ull;
    for (int i = 0; i < 32; i++) base.v[i] = (u128)rnd() << 64 | rnd();
}

static void text(char *to, size_t size, const char *name) {
    memset(to, 0, size);
    size--;
    if (sysctlbyname(name, to, &size, NULL, 0)) strcpy(to, "?");
}

static void write_header(const struct class *c) {
    char name[64], processor[64], system[64];
    memset(name, 0, sizeof name);
    strncpy(name, c->name, sizeof name - 1);
    text(processor, sizeof processor, "machdep.cpu.brand_string");
    text(system, sizeof system, "kern.osversion");
    write_bytes("A64REC1\n", 8);
    write_bytes(name, 64), write_bytes(processor, 64), write_bytes(system, 64);
    write64(seed), write64(SLOT), write64(AREA), write64(CODE), write64(CODE_SIZE), write64(DATA), write64(DATA_SIZE);
    write32(c->kind == LIST ? ~0u : c->mask), write32(c->forms);
    write_bytes(base.x, sizeof base.x);
    write64(base.sp);
    write_bytes(base.v, sizeof base.v);
}

static int record_class(const struct class *c, const char *folder) {
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    shared->out = mmap(NULL, ROOM, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (shared->out == MAP_FAILED) return perror("mmap"), 1;
    write_header(c);
    int all = forms_of(c), least = CASES_IN_A_CLASS * scale / all;
    shared->wanted = c->cases * scale > least ? c->cases * scale : least;
    if (shared->wanted < 1) shared->wanted = 1;
    fflush(stdout);
    for (;;) {
        pid_t child = fork();
        if (child == 0) {
            set_up_memory();
            set_up_signals();
            record_forms(c);
            _exit(0);
        }
        int status;
        waitpid(child, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) break;
        if (!shared->running) return fprintf(stderr, "%s: the recorder failed\n", c->name), 1;
        shared->running = false;
        shared->ended++;
        shared->forms[shared->form].bad++;
    }
    int defined = 0;
    for (int i = 0; i < all; i++) defined += shared->forms[i].good != 0;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.rec", folder, c->name);
    FILE *f = fopen(path, "w");
    if (!f || fwrite(shared->out, 1, shared->size, f) != shared->size || fclose(f)) return perror(path), 1;
    printf("%-28s %4d forms, %4d without results, %7llu results, %5.1f MB, signals: %llu ILL %llu BUS %llu SEGV %llu other",
        c->name, defined, all - defined, shared->cases, shared->size / 1e6, shared->faults[SIGILL],
        shared->faults[SIGBUS], shared->faults[SIGSEGV], shared->faults[SIGTRAP] + shared->faults[SIGFPE]);
    if (shared->unstable) printf(", %llu not the same twice", shared->unstable);
    if (shared->ended) printf(", %llu ended the process", shared->ended);
    printf("\n");
    return 0;
}

int main(int argc, char **argv) {
    const char *folder = ".";
    int option, bad = 0;
    while ((option = getopt(argc, argv, "ls:n:p:o:")) != -1) {
        switch (option) {
        case 'l':
            for (size_t i = 0; i < COUNT(classes); i++) puts(classes[i].name);
            return 0;
        case 's': seed = strtoull(optarg, NULL, 0); break;
        case 'n': scale = atof(optarg); break;
        case 'p': patience = atoi(optarg); break;
        case 'o': folder = optarg; break;
        default:
            fprintf(stderr, "usage: recorder -l | [-s SEED] [-n SCALE] [-p ATTEMPTS] [-o FOLDER] [CLASS...]\n");
            return 2;
        }
    }
    make_base();
    for (size_t i = 0; i < COUNT(classes); i++) {
        bool wanted = optind == argc;
        for (int k = optind; k < argc; k++) wanted |= !strcmp(argv[k], classes[i].name);
        if (wanted) bad |= record_class(&classes[i], folder);
    }
    return bad;
}
