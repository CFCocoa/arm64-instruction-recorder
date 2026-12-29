// The classes of instructions to record. `mask` and `value` say which encodings belong to a class. Every combination
// of the bits in `forms` is a form of its own, all other bits are random.

// What the instruction does with the registers in its fields at bits 0, 5, 16 and 10:
//   x  general register or XZR      s  general register or SP
//   v  vector register              b  one of both
//   m  address, register or SP      o  offset of an address
//   4  up to four vector registers  e  vector register for an element, with 4 or 5 bits
//   .  not a register
//
// `lanes` says what the vector registers hold:
//   i  integers of the size in bits 22-23                          h  half precision
//   f  single or double precision, bit 22                          p  the precision in bits 22-23
//   n  integers, for shifts by a constant: the size in bits 19-22  t  small bytes, for table lookups
//   c  integers or numbers of the size in bits 22-23               .  anything

enum kind { PLAIN, FLOATING, MEMORY, BRANCH, LIST, EXCLUSIVE };

struct class {
    const char *name;
    uint32_t mask, value, forms;
    enum kind kind;
    const char *registers;
    char lanes;
    int cases;  // for each form
};

static const struct class classes[] = {
    // Integers, with constants
    {"adr", 0x1f000000, 0x10000000, 0x80000000, PLAIN, "x...", '.', 0},
    {"add-constant", 0x1f800000, 0x11000000, 0xe0400000, PLAIN, "ss..", '.', 0},
    {"logical-constant", 0x1f800000, 0x12000000, 0xe0000000, PLAIN, "sx..", '.', 0},
    {"move-wide", 0x1f800000, 0x12800000, 0xe0600000, PLAIN, "x...", '.', 0},
    {"bitfield", 0x1f800000, 0x13000000, 0xe0400000, PLAIN, "xx..", '.', 0},
    {"extract", 0x1f800000, 0x13800000, 0xe0600000, PLAIN, "xxx.", '.', 0},
    // Integers, with registers
    {"logical-shifted", 0x1f000000, 0x0a000000, 0xe0e00000, PLAIN, "xxx.", '.', 400},
    {"add-shifted", 0x1f200000, 0x0b000000, 0xe0c00000, PLAIN, "xxx.", '.', 400},
    {"add-extended", 0x1f200000, 0x0b200000, 0xe0c0e000, PLAIN, "ssx.", '.', 200},
    {"add-carry", 0x1fe0fc00, 0x1a000000, 0xe0000000, PLAIN, "xxx.", '.', 0},
    {"rotate-into-flags", 0x1fe07c00, 0x1a000400, 0xe0000010, PLAIN, ".x..", '.', 0},
    {"evaluate-into-flags", 0x1fffbc1f, 0x1a00080d, 0xe0004000, PLAIN, ".x..", '.', 0},
    {"compare-conditional", 0x1fe00000, 0x1a400000, 0xe0000c10, PLAIN, ".xx.", '.', 1000},
    {"select", 0x1fe00000, 0x1a800000, 0xe0000c00, PLAIN, "xxx.", '.', 1000},
    {"two-sources", 0x5fe00000, 0x1ac00000, 0xa000fc00, PLAIN, "xxx.", '.', 400},
    {"one-source", 0x5fff0000, 0x5ac00000, 0xa000fc00, PLAIN, "xx..", '.', 700},
    {"three-sources", 0x1f000000, 0x1b000000, 0xe0e08000, PLAIN, "xxxx", '.', 700},
    // Branches
    {"branch", 0x7c000000, 0x14000000, 0x80000000, BRANCH, "....", '.', 0},
    {"branch-conditional", 0xff000000, 0x54000000, 0x0000001f, BRANCH, "....", '.', 500},
    {"branch-on-zero", 0x7e000000, 0x34000000, 0x81000000, BRANCH, "x...", '.', 0},
    {"branch-on-bit", 0x7e000000, 0x36000000, 0x81000000, BRANCH, "x...", '.', 0},
    {"branch-to-register", 0xfe1ffc1f, 0xd61f0000, 0x01e00000, BRANCH, ".x..", '.', 0},
    // Loads and stores
    {"load-literal", 0x3f000000, 0x18000000, 0xc0000000, MEMORY, "x...", '.', 0},
    {"load-literal-vector", 0x3f000000, 0x1c000000, 0xc0000000, MEMORY, "v...", '.', 0},
    {"offset", 0x3f000000, 0x39000000, 0xc0c00000, MEMORY, "xm..", '.', 800},
    {"offset-vector", 0x3f000000, 0x3d000000, 0xc0c00000, MEMORY, "vm..", '.', 1200},
    {"unscaled-indexed", 0x3f200000, 0x38000000, 0xc0c00c00, MEMORY, "xm..", '.', 300},
    {"unscaled-indexed-vector", 0x3f200000, 0x3c000000, 0xc0c00c00, MEMORY, "vm..", '.', 300},
    {"register-offset", 0x3f200c00, 0x38200800, 0xc0c0f000, MEMORY, "xmo.", '.', 150},
    {"register-offset-vector", 0x3f200c00, 0x3c200800, 0xc0c0f000, MEMORY, "vmo.", '.', 150},
    {"pair", 0x3e000000, 0x28000000, 0xc1c00000, MEMORY, "xm.x", '.', 600},
    {"pair-vector", 0x3e000000, 0x2c000000, 0xc1c00000, MEMORY, "vm.v", '.', 600},
    {"ordered-unscaled", 0x3f200c00, 0x19000000, 0xc0c00000, MEMORY, "xm..", '.', 900},
    {"exclusive-ordered-swap", 0x3f000000, 0x08000000, 0xc0e08000, MEMORY, "xmxx", '.', 400},
    {"atomic", 0x3f200c00, 0x38200000, 0xc0c0f000, MEMORY, "xmx.", '.', 100},
    {"exclusive-sequence", 0, 0, 0x000000ff, EXCLUSIVE, "....", '.', 80},
    {"structures", 0xbfbf0000, 0x0c000000, 0x4040fc00, MEMORY, "4m..", '.', 120},
    {"structures-indexed", 0xbfa00000, 0x0c800000, 0x4040fc00, MEMORY, "4mx.", '.', 120},
    {"structure-element", 0xbf9f0000, 0x0d000000, 0x4060fc00, MEMORY, "4m..", '.', 60},
    {"structure-element-indexed", 0xbf800000, 0x0d800000, 0x4060fc00, MEMORY, "4mx.", '.', 60},
    // System registers, flags, cache maintenance: the encodings are in `list`
    {"system", 0, 0, 0x0000003f, LIST, "x...", '.', 300},
    // Floating point
    {"fp-fixed-point", 0x5f200000, 0x1e000000, 0xa0df0000, FLOATING, "bb..", 'p', 700},
    {"fp-integer", 0x5f20fc00, 0x1e200000, 0xa0df0000, FLOATING, "bb..", 'p', 500},
    {"fp-one-source", 0xff207c00, 0x1e204000, 0x00df8000, FLOATING, "vv..", 'p', 800},
    {"fp-compare", 0xff203c00, 0x1e202000, 0x00c0c01f, FLOATING, ".vv.", 'p', 1000},
    {"fp-constant", 0xff201c00, 0x1e201000, 0x00c003e0, FLOATING, "v...", 'p', 0},
    {"fp-compare-conditional", 0xff200c00, 0x1e200400, 0x00c00010, FLOATING, ".vv.", 'p', 2500},
    {"fp-two-sources", 0xff200c00, 0x1e200800, 0x00c0f000, FLOATING, "vvv.", 'p', 1500},
    {"fp-select", 0xff200c00, 0x1e200c00, 0x00c00000, FLOATING, "vvv.", 'p', 0},
    {"fp-three-sources", 0xff000000, 0x1f000000, 0x00e08000, FLOATING, "vvvv", 'p', 3000},
    // Vectors, and their scalar forms
    {"three-same", 0x9f200400, 0x0e200400, 0x60c0f800, FLOATING, "vvv.", 'c', 300},
    {"three-same-half", 0x9f60c400, 0x0e400400, 0x60803800, FLOATING, "vvv.", 'h', 400},
    {"three-same-extra", 0x9f208400, 0x0e008400, 0x60c07800, FLOATING, "vvv.", 'c', 400},
    {"three-different", 0x9f200c00, 0x0e200000, 0x60c0f000, PLAIN, "vvv.", 'i', 200},
    {"two-registers", 0x9f3e0c00, 0x0e200800, 0x60c1f000, FLOATING, "vv..", 'c', 300},
    {"two-registers-half", 0x9f7e0c00, 0x0e780800, 0x6081f000, FLOATING, "vv..", 'h', 400},
    {"across", 0x9f3e0c00, 0x0e300800, 0x60c1f000, FLOATING, "vv..", 'c', 400},
    {"copy", 0x9fe08400, 0x0e000400, 0x60007800, PLAIN, "bb..", '.', 1500},
    {"permute", 0xbf208c00, 0x0e000800, 0x40c07000, PLAIN, "vvv.", 'i', 300},
    {"table", 0xbf208c00, 0x0e000000, 0x40c07000, PLAIN, "v4v.", 't', 700},
    {"extract-vector", 0xbf208400, 0x2e000000, 0x40c00000, PLAIN, "vvv.", '.', 0},
    {"vector-constant", 0x9ff80400, 0x0f000400, 0x6000f800, PLAIN, "v...", '.', 200},
    {"shift-constant", 0x9f800400, 0x0f000400, 0x6078f800, FLOATING, "vv..", 'n', 50},
    {"by-element", 0x9f000400, 0x0f000000, 0x60c0f000, FLOATING, "vve.", 'c', 400},
    {"scalar-three-same", 0xdf200400, 0x5e200400, 0x20c0f800, FLOATING, "vvv.", 'c', 400},
    {"scalar-three-same-half", 0xdf60c400, 0x5e400400, 0x20803800, FLOATING, "vvv.", 'h', 1500},
    {"scalar-three-same-extra", 0xdf208400, 0x5e008400, 0x20c07800, FLOATING, "vvv.", 'c', 1000},
    {"scalar-three-different", 0xdf200c00, 0x5e200000, 0x20c0f000, PLAIN, "vvv.", 'i', 0},
    {"scalar-two-registers", 0xdf3e0c00, 0x5e200800, 0x20c1f000, FLOATING, "vv..", 'c', 600},
    {"scalar-two-registers-half", 0xdf7e0c00, 0x5e780800, 0x2081f000, FLOATING, "vv..", 'h', 800},
    {"scalar-pairwise", 0xdf3e0c00, 0x5e300800, 0x20c1f000, FLOATING, "vv..", 'c', 1000},
    {"scalar-copy", 0xdfe08400, 0x5e000400, 0x20007800, PLAIN, "vv..", '.', 0},
    {"scalar-shift-constant", 0xdf800400, 0x5f000400, 0x2078f800, FLOATING, "vv..", 'n', 100},
    {"scalar-by-element", 0xdf000400, 0x5f000000, 0x20c0f000, FLOATING, "vve.", 'c', 800},
    // Cryptography
    {"aes", 0xff3e0c00, 0x4e280800, 0x00c1f000, PLAIN, "vv..", '.', 0},
    {"sha-three-registers", 0xff208c00, 0x5e000000, 0x00c07000, PLAIN, "vvv.", '.', 0},
    {"sha-two-registers", 0xff3e0c00, 0x5e280800, 0x00c1f000, PLAIN, "vv..", '.', 0},
    {"sha3-four-registers", 0xff000000, 0xce000000, 0x00e08000, PLAIN, "vvvv", '.', 1500},
    {"sha512", 0xffe00000, 0xce600000, 0x0000fc00, PLAIN, "vvv.", '.', 0},
    {"sha512-two-registers", 0xfffff000, 0xcec08000, 0x00000c00, PLAIN, "vv..", '.', 0},
    // Anything else, mostly to see what is undefined
    {"any-integer", 0x0e000000, 0x0a000000, 0, PLAIN, "ssxx", '.', 60000},
    {"any-constant", 0x1c000000, 0x10000000, 0, PLAIN, "ssx.", '.', 20000},
    {"any-vector", 0x0e000000, 0x0e000000, 0, FLOATING, "bbvv", 'c', 100000},
};

// Class "system". Where bits 0-4 are 0, the register is random. It holds an address for `dc` and `ic`.
static const uint32_t list[] = {
    0xd53b4200, 0xd51b4200,  // mrs, msr nzcv
    0xd53b4400, 0xd51b4400,  // mrs, msr fpcr
    0xd53b4420, 0xd51b4420,  // mrs, msr fpsr
    0xd53b42a0, 0xd51b42a0,  // mrs, msr dit
    0xd500401f, 0xd500403f, 0xd500405f,                          // cfinv, xaflag, axflag
    0xd50b7420, 0xd50b7520,                                      // dc zva, ic ivau
    0xd50b7a20, 0xd50b7b20, 0xd50b7c20, 0xd50b7d20, 0xd50b7e20,  // dc cvac, cvau, cvap, cvadp, civac
    0xd503201f, 0xd503203f, 0xd503209f, 0xd50320bf, 0xd503229f,  // nop, yield, sev, sevl, csdb
    0xd503241f, 0xd503245f, 0xd503249f, 0xd50324df,              // bti, bti c, bti j, bti jc
    0xd50320ff, 0xdac143e0, 0xdac147e0,                          // xpaclri, xpaci, xpacd
    0xd5033f5f, 0xd5033fbf, 0xd5033bbf, 0xd50339bf, 0xd5033abf,  // clrex, dmb sy, ish, ishld, ishst
    0xd5033f9f, 0xd5033b9f, 0xd5033fdf, 0xd50330ff,              // dsb sy, ish, isb, sb
    0xd503405f, 0xd503415f,                                      // msr dit, #0 and #1
};
