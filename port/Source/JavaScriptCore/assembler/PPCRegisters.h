/*
 * Register tables for 32-bit PowerPC, in the FOR_EACH_*_REGISTER shape the 2.50 assembler
 * layer builds its enums and name tables from.
 */

#pragma once

#include <wtf/Platform.h>

#if CPU(PPC)

// 32-bit PowerPC under the EABI devkitPPC and Cafe OS use: r1 is the stack pointer, r2 and r13 are
// the small data bases and never get touched, r14-r31 and f14-f31 are callee-saved. r0 reads as
// zero when it's the base of a D-form address or the first operand of addi/addis, so the encoder
// only ever uses it as a plain scratch value.

#define RegisterNames PPCRegisters

#define FOR_EACH_GP_REGISTER(macro) \
    macro(r0, "r0"_s, 0, 0)         \
    macro(r1, "r1"_s, 1, 1)         \
    macro(r2, "r2"_s, 1, 0)         \
    macro(r3, "r3"_s, 0, 0)         \
    macro(r4, "r4"_s, 0, 0)         \
    macro(r5, "r5"_s, 0, 0)         \
    macro(r6, "r6"_s, 0, 0)         \
    macro(r7, "r7"_s, 0, 0)         \
    macro(r8, "r8"_s, 0, 0)         \
    macro(r9, "r9"_s, 0, 0)         \
    macro(r10, "r10"_s, 0, 0)       \
    macro(r11, "r11"_s, 0, 0)       \
    macro(r12, "r12"_s, 0, 0)       \
    macro(r13, "r13"_s, 1, 0)       \
    macro(r14, "r14"_s, 0, 1)       \
    macro(r15, "r15"_s, 0, 1)       \
    macro(r16, "r16"_s, 0, 1)       \
    macro(r17, "r17"_s, 0, 1)       \
    macro(r18, "r18"_s, 0, 1)       \
    macro(r19, "r19"_s, 0, 1)       \
    macro(r20, "r20"_s, 0, 1)       \
    macro(r21, "r21"_s, 0, 1)       \
    macro(r22, "r22"_s, 0, 1)       \
    macro(r23, "r23"_s, 0, 1)       \
    macro(r24, "r24"_s, 0, 1)       \
    macro(r25, "r25"_s, 0, 1)       \
    macro(r26, "r26"_s, 0, 1)       \
    macro(r27, "r27"_s, 0, 1)       \
    macro(r28, "r28"_s, 0, 1)       \
    macro(r29, "r29"_s, 0, 1)       \
    macro(r30, "r30"_s, 0, 1)       \
    macro(r31, "r31"_s, 0, 1)

#define FOR_EACH_REGISTER_ALIAS(macro) \
    macro(sp, "sp"_s, r1)

#define FOR_EACH_SP_REGISTER(macro) \
    macro(lr, "lr"_s)               \
    macro(ctr, "ctr"_s)             \
    macro(xer, "xer"_s)             \
    macro(cr, "cr"_s)               \
    macro(fpscr, "fpscr"_s)

#define FOR_EACH_FP_REGISTER(macro) \
    macro(f0, "f0"_s, 0, 0)         \
    macro(f1, "f1"_s, 0, 0)         \
    macro(f2, "f2"_s, 0, 0)         \
    macro(f3, "f3"_s, 0, 0)         \
    macro(f4, "f4"_s, 0, 0)         \
    macro(f5, "f5"_s, 0, 0)         \
    macro(f6, "f6"_s, 0, 0)         \
    macro(f7, "f7"_s, 0, 0)         \
    macro(f8, "f8"_s, 0, 0)         \
    macro(f9, "f9"_s, 0, 0)         \
    macro(f10, "f10"_s, 0, 0)       \
    macro(f11, "f11"_s, 0, 0)       \
    macro(f12, "f12"_s, 0, 0)       \
    macro(f13, "f13"_s, 0, 0)       \
    macro(f14, "f14"_s, 0, 1)       \
    macro(f15, "f15"_s, 0, 1)       \
    macro(f16, "f16"_s, 0, 1)       \
    macro(f17, "f17"_s, 0, 1)       \
    macro(f18, "f18"_s, 0, 1)       \
    macro(f19, "f19"_s, 0, 1)       \
    macro(f20, "f20"_s, 0, 1)       \
    macro(f21, "f21"_s, 0, 1)       \
    macro(f22, "f22"_s, 0, 1)       \
    macro(f23, "f23"_s, 0, 1)       \
    macro(f24, "f24"_s, 0, 1)       \
    macro(f25, "f25"_s, 0, 1)       \
    macro(f26, "f26"_s, 0, 1)       \
    macro(f27, "f27"_s, 0, 1)       \
    macro(f28, "f28"_s, 0, 1)       \
    macro(f29, "f29"_s, 0, 1)       \
    macro(f30, "f30"_s, 0, 1)       \
    macro(f31, "f31"_s, 0, 1)

#endif // CPU(PPC)
