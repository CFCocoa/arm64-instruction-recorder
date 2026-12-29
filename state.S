// Runs up to four instructions with a complete register state.
//
// `run_start` to `run_end` is copied to a page of its own. It is called with the address of a `struct state` in x0,
// loads all registers from it, runs the instructions at `run_slot`, and stores all registers in it again. x28 keeps
// the address meanwhile, so the instructions must not use it. Signal handlers continue at `run_leave`, with the
// address in x28.

#define X(n) #(8 * n)
#define SP #248
#define NZCV #256
#define FPCR #264
#define FPSR #272
#define V #288
#define CALLER_SP #800

.arch armv8.4-a
.globl _run_start, _run_slot, _run_leave, _run_end
.p2align 4
_run_start:
    stp x29, x30, [sp, #-16]!
    stp x27, x28, [sp, #-16]!
    stp x25, x26, [sp, #-16]!
    stp x23, x24, [sp, #-16]!
    stp x21, x22, [sp, #-16]!
    stp x19, x20, [sp, #-16]!
    stp d14, d15, [sp, #-16]!
    stp d12, d13, [sp, #-16]!
    stp d10, d11, [sp, #-16]!
    stp d8, d9, [sp, #-16]!
    mov x28, x0
    mov x1, sp
    str x1, [x28, CALLER_SP]
    add x1, x28, V
    ldp q0, q1, [x1]
    ldp q2, q3, [x1, #32]
    ldp q4, q5, [x1, #64]
    ldp q6, q7, [x1, #96]
    ldp q8, q9, [x1, #128]
    ldp q10, q11, [x1, #160]
    ldp q12, q13, [x1, #192]
    ldp q14, q15, [x1, #224]
    ldp q16, q17, [x1, #256]
    ldp q18, q19, [x1, #288]
    ldp q20, q21, [x1, #320]
    ldp q22, q23, [x1, #352]
    ldp q24, q25, [x1, #384]
    ldp q26, q27, [x1, #416]
    ldp q28, q29, [x1, #448]
    ldp q30, q31, [x1, #480]
    ldr x1, [x28, SP]
    mov sp, x1
    ldr x1, [x28, FPCR]
    msr fpcr, x1
    ldr x1, [x28, FPSR]
    msr fpsr, x1
    ldr x1, [x28, NZCV]
    msr nzcv, x1
    clrex
    ldp x2, x3, [x28, X(2)]
    ldp x4, x5, [x28, X(4)]
    ldp x6, x7, [x28, X(6)]
    ldp x8, x9, [x28, X(8)]
    ldp x10, x11, [x28, X(10)]
    ldp x12, x13, [x28, X(12)]
    ldp x14, x15, [x28, X(14)]
    ldp x16, x17, [x28, X(16)]
    ldr x19, [x28, X(19)]
    ldp x20, x21, [x28, X(20)]
    ldp x22, x23, [x28, X(22)]
    ldp x24, x25, [x28, X(24)]
    ldp x26, x27, [x28, X(26)]
    ldp x29, x30, [x28, X(29)]
    ldp x0, x1, [x28]
_run_slot:
    nop
    nop
    nop
    nop
    stp x0, x1, [x28]
    stp x2, x3, [x28, X(2)]
    stp x4, x5, [x28, X(4)]
    stp x6, x7, [x28, X(6)]
    stp x8, x9, [x28, X(8)]
    stp x10, x11, [x28, X(10)]
    stp x12, x13, [x28, X(12)]
    stp x14, x15, [x28, X(14)]
    stp x16, x17, [x28, X(16)]
    str x19, [x28, X(19)]
    stp x20, x21, [x28, X(20)]
    stp x22, x23, [x28, X(22)]
    stp x24, x25, [x28, X(24)]
    stp x26, x27, [x28, X(26)]
    stp x29, x30, [x28, X(29)]
    mrs x1, nzcv
    str x1, [x28, NZCV]
    mrs x1, fpsr
    str x1, [x28, FPSR]
    mrs x1, fpcr
    str x1, [x28, FPCR]
    mov x1, sp
    str x1, [x28, SP]
    add x1, x28, V
    stp q0, q1, [x1]
    stp q2, q3, [x1, #32]
    stp q4, q5, [x1, #64]
    stp q6, q7, [x1, #96]
    stp q8, q9, [x1, #128]
    stp q10, q11, [x1, #160]
    stp q12, q13, [x1, #192]
    stp q14, q15, [x1, #224]
    stp q16, q17, [x1, #256]
    stp q18, q19, [x1, #288]
    stp q20, q21, [x1, #320]
    stp q22, q23, [x1, #352]
    stp q24, q25, [x1, #384]
    stp q26, q27, [x1, #416]
    stp q28, q29, [x1, #448]
    stp q30, q31, [x1, #480]
_run_leave:
    msr fpcr, xzr
    msr dit, #0
    ldr x1, [x28, CALLER_SP]
    mov sp, x1
    ldp d8, d9, [sp], #16
    ldp d10, d11, [sp], #16
    ldp d12, d13, [sp], #16
    ldp d14, d15, [sp], #16
    ldp x19, x20, [sp], #16
    ldp x21, x22, [sp], #16
    ldp x23, x24, [sp], #16
    ldp x25, x26, [sp], #16
    ldp x27, x28, [sp], #16
    ldp x29, x30, [sp], #16
    ret
_run_end:
