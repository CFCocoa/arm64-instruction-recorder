# arm64-instruction-recorder

Records what an arm64 processor does with random instructions, as a reference for emulators, translators and simulators.

The recorder chooses an instruction and a complete register state, runs it, and writes down what has changed: general and
vector registers, SP, PC, NZCV, FPCR, FPSR and memory, or that the instruction is undefined or faults. It covers integer
instructions, branches, loads and stores, atomics, floating point in all rounding modes and with FZ, DN and FZ16, vectors
and cryptography. Many operands are special: zeros, subnormal numbers, infinities, NaNs, the limits of integers, numbers
close to halfway between two others, and operands that cancel each other out.

## How to run it

On an Apple Silicon Mac, with Xcode or its command line tools:

    clang -arch arm64 -O2 recorder.c state.S -o recorder
    mkdir results
    ./recorder -l | xargs -P 4 -n 1 ./recorder -o results

`./recorder -l` lists the classes of instructions, which are in `classes.h`. Each one becomes a file. Options: `-s SEED` for
other instructions and values, `-n SCALE` as a factor for the number of cases, `-p ATTEMPTS` for how many cases a form of an
instruction may fault before the recorder gives up on it (16).

Or on GitHub: *Actions*, *Record*, *Run workflow*. The standard arm64 runners for macOS are virtual machines on Apple
Silicon, so the instructions run on the processor itself. The results are an artifact of the run. Its log shows the processor
and its features.

## What is left out

- What is different on each machine or in each process: signatures of pointers, counters, thread registers.
- X18, which belongs to the system, and X28, which the recorder needs itself.
- What Arm leaves open: registers that are used twice in one load or store, SP that is not aligned.
- System calls, breakpoints, and SVE and SME.

The recorder runs every case twice and drops those that are not the same.

## Format

A file has a header and then cases without anything in between. All numbers are little-endian.

| Header | |
|---|---|
| 8 bytes | `A64REC1` and a newline |
| 3 x 64 bytes | the class, the name of the processor, the build of macOS; filled up with zeros |
| u64 | seed |
| u64 | PC, the address of the first instruction |
| u64 | start of the memory |
| 2 x u64 | address and size of the page with the code |
| 2 x u64 | address and size of the data |
| 2 x u32 | bits that all instructions of the class have in common, and bits that make them different forms |
| 32 x u64, 32 x 16 bytes | X0 to X30, SP, and V0 to V31, the same for all cases of the file |

Memory goes from its start to the end of the data. Before each case, the 8 bytes at each address `a` that is a multiple of 8
are `mix(a)`:

    uint64_t mix(uint64_t z) {
        z += 0x9e3779b97f4a7c15;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
        z = (z ^ z >> 27) * 0x94d049bb133111eb;
        return z ^ z >> 31;
    }

The page with the code is different. No case loads from it.

| Case | |
|---|---|
| u8 | number of instructions, 1 to 4 (more than one only in `exclusive-sequence`) |
| u8 | which of the optional fields are there: 1, 2, 4, 8, 16 in the order below |
| u8 | NZCV before (upper half) and after (lower half) |
| u8 | signal of macOS, or 0: 4 is an undefined instruction, 10 a wrong alignment, 11 an invalid address |
| 3 x u8 | how many registers are different before the instruction, how many it changed, how many words in memory it changed |
| u32 each | the instructions |
| u32, optional | FPCR before, if it is not 0 |
| u32, optional | FPCR after, if it changed |
| u32, optional | FPSR before, if it is not 0 |
| u32, optional | FPSR after, if it changed |
| u64, optional | PC after, if it is not that of the next instruction |
| registers | those that are not as in the header, before the instruction |
| registers | those that are not as before, after the instruction |
| words | u32 offset in the data, u64 new value |

A register is one byte for its number and its value: 0 to 30 is X0 to X30 and 31 is SP, with 8 bytes, 32 to 63 is V0 to V31,
with 16 bytes, and 96 to 127 is V0 to V31 again, with the lower 8 bytes if the upper ones are 0.

After a signal, only the state before the instruction is there. A branch arrives at an address without instructions; that is the
PC after it, and does not count as a signal. Only three undefined cases of each form are written.
