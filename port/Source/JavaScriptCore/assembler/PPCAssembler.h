/*
 * Copyright (c) 2012-2013 NINTENDO.
 * Copyright (c) 2026 HandyAndy87.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions, and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions, and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY NINTENDO AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL NINTENDO OR CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
 * AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// This file is Nintendo's PPCAssembler.h from the Wii U 5.5.2 open source drop
// (WebKit_WiiU4.3/webkit/JavaScriptCore/assembler), reshaped for the JavaScriptCore 2.50 assembler API.
//
// 32-bit big-endian PowerPC as the 750CL (Espresso) runs it. Left out on purpose: every 64-bit
// instruction (fcfid, fctid, ld/std, the rld* rotates, mulld/divd), the optional forms the 750
// doesn't have (fsqrt, fsqrts, isel, mfocrf/mtocrf, AltiVec), lwsync (the 750 predates it, sync
// does the job), the paired-single forms (they depend on HID2[PSE]) and lwarx/stwcx. (no 32-bit
// tier emits them, and on Espresso every stwcx. needs a dcbst in front).

#pragma once

#include <wtf/Platform.h>

#if ENABLE(ASSEMBLER) && CPU(PPC)

#include "AssemblerBuffer.h"
#include "AssemblerCommon.h"
#include "PPCRegisters.h"
#include <algorithm>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <wtf/Assertions.h>
#include <wtf/StdLibExtras.h>
#include <wtf/Vector.h>
#include <wtf/text/ASCIILiteral.h>

#if OS(WIIU) && ENABLE(YARR_JIT)
#include "JSExportMacros.h"
#include <wtf/Function.h>
#endif

namespace JSC {

typedef uint32_t PPCWord;

namespace PPCRegisters {

typedef enum : int8_t {
#define REGISTER_ID(id, name, r, cs) id,
    FOR_EACH_GP_REGISTER(REGISTER_ID)
#undef REGISTER_ID

#define REGISTER_ALIAS(id, name, alias) id = alias,
    FOR_EACH_REGISTER_ALIAS(REGISTER_ALIAS)
#undef REGISTER_ALIAS

    InvalidGPRReg = -1,
} RegisterID;

typedef enum : int8_t {
#define REGISTER_ID(id, name) id,
    FOR_EACH_SP_REGISTER(REGISTER_ID)
#undef REGISTER_ID

    InvalidSPReg = -1,
} SPRegisterID;

typedef enum : int8_t {
#define REGISTER_ID(id, name, r, cs) id,
    FOR_EACH_FP_REGISTER(REGISTER_ID)
#undef REGISTER_ID

    InvalidFPRReg = -1,
} FPRegisterID;

} // namespace PPCRegisters

#if OS(WIIU) && ENABLE(YARR_JIT)
// Cafe OS's codegen pool only takes writes from the thread that set it up. A repatch of finished
// code asked for on any other thread, like the GC's collector thread unlinking calls into DFG code
// it jettisons, goes on a queue and leaves the code as it is. The pool's thread runs the queue in
// order before its own next repatch and when the heap finalizes a collection, which comes before
// any JS runs again. Defined with the allocator.
JS_EXPORT_PRIVATE bool repatchOffPoolThread();
JS_EXPORT_PRIVATE void queueRepatch(Function<void()>&&);
// Both do nothing off the pool's thread. The heap calls the second at finalize, and a drain
// anywhere else logs once, since the old code may have run in between.
JS_EXPORT_PRIVATE void runQueuedRepatches();
JS_EXPORT_PRIVATE void runQueuedRepatchesAtFinalize();
#endif

class PPCAssembler {
public:
    typedef PPCRegisters::RegisterID RegisterID;
    typedef PPCRegisters::SPRegisterID SPRegisterID;
    typedef PPCRegisters::FPRegisterID FPRegisterID;

    static constexpr RegisterID firstRegister() { return PPCRegisters::r0; }
    static constexpr RegisterID lastRegister() { return PPCRegisters::r31; }
    static constexpr unsigned numberOfRegisters() { return lastRegister() - firstRegister() + 1; }

    static constexpr SPRegisterID firstSPRegister() { return PPCRegisters::lr; }
    static constexpr SPRegisterID lastSPRegister() { return PPCRegisters::fpscr; }
    static constexpr unsigned numberOfSPRegisters() { return lastSPRegister() - firstSPRegister() + 1; }

    static constexpr FPRegisterID firstFPRegister() { return PPCRegisters::f0; }
    static constexpr FPRegisterID lastFPRegister() { return PPCRegisters::f31; }
    static constexpr unsigned numberOfFPRegisters() { return lastFPRegister() - firstFPRegister() + 1; }

    static ASCIILiteral gprName(RegisterID id)
    {
        ASSERT(id >= firstRegister() && id <= lastRegister());
        static constexpr ASCIILiteral nameForRegister[numberOfRegisters()] = {
#define REGISTER_NAME(id, name, r, cs) name,
        FOR_EACH_GP_REGISTER(REGISTER_NAME)
#undef REGISTER_NAME
        };
        return nameForRegister[id];
    }

    static ASCIILiteral sprName(SPRegisterID id)
    {
        ASSERT(id >= firstSPRegister() && id <= lastSPRegister());
        static constexpr ASCIILiteral nameForRegister[numberOfSPRegisters()] = {
#define REGISTER_NAME(id, name) name,
        FOR_EACH_SP_REGISTER(REGISTER_NAME)
#undef REGISTER_NAME
        };
        return nameForRegister[id];
    }

    static ASCIILiteral fprName(FPRegisterID id)
    {
        ASSERT(id >= firstFPRegister() && id <= lastFPRegister());
        static constexpr ASCIILiteral nameForRegister[numberOfFPRegisters()] = {
#define REGISTER_NAME(id, name, r, cs) name,
        FOR_EACH_FP_REGISTER(REGISTER_NAME)
#undef REGISTER_NAME
        };
        return nameForRegister[id];
    }

    static constexpr size_t instructionSize = sizeof(PPCWord);
    static constexpr size_t cacheLineSize = 32;

    PPCAssembler()
        : m_indexOfLastWatchpoint(INT_MIN)
        , m_indexOfTailOfLastWatchpoint(INT_MIN)
    {
    }

    AssemblerBuffer& buffer() { return m_buffer; }

    // PPC logical instructions
    enum {
        LOGIC_OP_SH_OP1 = 26,
        LOGIC_OP_SH_RS = 21,
        LOGIC_OP_SH_RA = 16,
        LOGIC_OP_SH_RB = 11,
        LOGIC_OP_SH_SH = 11,
        LOGIC_OP_SH_OP2 = 1
    };

    // PPC arithmetic instructions
    enum {
        ARITH_OP_SH_OP1 = 26,
        ARITH_OP_SH_RD = 21,
        ARITH_OP_SH_RA = 16,
        ARITH_OP_SH_RB = 11,
        ARITH_OP_SH_OE = 10,
        ARITH_OP_SH_OP2 = 1
    };

    // PPC float instructions
    enum {
        FLOAT_OP_SH_OP1 = 26,
        FLOAT_OP_SH_RD = 21,
        FLOAT_OP_SH_RA = 16,
        FLOAT_OP_SH_RB = 11,
        FLOAT_OP_SH_RC = 6,
        FLOAT_OP_SH_OP2 = 1
    };

    // PPC roll instructions
    enum {
        ROLL_OP_SH_OP1 = 26,
        ROLL_OP_SH_RS = 21,
        ROLL_OP_SH_RA = 16,
        ROLL_OP_SH_RB = 11,
        ROLL_OP_SH_SH = 11,
        ROLL_OP_SH_MB = 6,
        ROLL_OP_SH_ME = 1
    };

    // PPC branch instructions
    enum {
        BRANCH_OP_SH_OP1 = 26,
        BRANCH_OP_SH_BO = 21,
        BRANCH_OP_SH_BI = 16,
        BRANCH_OP_SH_BD = 2,
        BRANCH_OP_SH_LK = 0,
        BRANCH_OP_SH_OP2 = 1
    };

    // PPC move special instructions
    enum {
        MOVSPR_OP_SH_OP1 = 26,
        MOVSPR_OP_SH_RD = 21,
        MOVSPR_OP_SH_SPR = 11,
        MOVSPR_OP_SH_OP2 = 1
    };

    // PPC compare instructions
    enum {
        CMP_OP_SH_OP1 = 26,
        CMP_OP_SH_CR = 21,
        CMP_OP_SH_RA = 16,
        CMP_OP_SH_RB = 11,
        CMP_OP_SH_OP2 = 1
    };

    // A CR field's first bit number, so CR1 + 2 is cr1's EQ bit.
    enum CrID {
        CR0 = 0,
        CR1 = 4,
        CR2 = 8,
        CR3 = 12,
        CR4 = 16,
        CR5 = 20,
        CR6 = 24,
        CR7 = 28
    };

    enum {
        PPC_NOP = 24 << LOGIC_OP_SH_OP1, // ori 0, 0, 0
        PPC_TRAP = 0x7fe00008, // tw 31, 0, 0
        SPR_XER = 0x020,
        SPR_LR = 0x100,
        SPR_CTR = 0x120,
    };

    // bc's BO field: branch if the CR bit is clear, if it's set, or always.
    enum {
        BO_FALSE = 4,
        BO_TRUE = 12,
        BO_ALWAYS = 20,
        BO_DNZ = 16,
        BO_DZ = 18,
    };

    // A branch condition on one CR field. Even values branch when their bit is set, odd ones when
    // it's clear, so flipping the low bit inverts a condition.
    enum Condition : uint8_t {
        ConditionLT,
        ConditionGE,
        ConditionGT,
        ConditionLE,
        ConditionEQ,
        ConditionNE,
        ConditionSO,
        ConditionNS,
        ConditionAlways,
        ConditionInvalid
    };

    static Condition invert(Condition cond)
    {
        ASSERT(cond < ConditionAlways);
        return static_cast<Condition>(cond ^ 1);
    }

#define JUMP_ENUM_WITH_SIZE(index, value) (((value) << 3) | (index))
#define JUMP_ENUM_SIZE(jump) ((jump) >> 3)
    // Every jump goes into the buffer as the five-word block jumpBlock writes. A jump linked inside
    // its own buffer shrinks at link time to the words its target needs (see link). A JumpFixed one
    // keeps all five, since relinkJump and repatchJump rewrite the block in place later.
    enum JumpType : int {
        JumpFixed = JUMP_ENUM_WITH_SIZE(0, 5 * sizeof(PPCWord)),
        JumpNoCondition = JUMP_ENUM_WITH_SIZE(1, 5 * sizeof(PPCWord)),
        JumpCondition = JUMP_ENUM_WITH_SIZE(2, 5 * sizeof(PPCWord)),
    };
    enum JumpLinkType : int {
        LinkInvalid = JUMP_ENUM_WITH_SIZE(0, 0),
        LinkBranch = JUMP_ENUM_WITH_SIZE(1, sizeof(PPCWord)),
        LinkBranchOverB = JUMP_ENUM_WITH_SIZE(2, 2 * sizeof(PPCWord)),
        LinkBranchOverCTR = JUMP_ENUM_WITH_SIZE(3, 5 * sizeof(PPCWord)),
    };

    class LinkRecord {
    public:
        LinkRecord(intptr_t from, intptr_t to, JumpType type, Condition condition)
            : m_from(from)
            , m_to(to)
            , m_type(type)
            , m_linkType(LinkInvalid)
            , m_condition(condition)
        {
        }
        intptr_t from() const { return m_from; }
        void setFrom(const PPCAssembler*, intptr_t from) { m_from = from; }
        intptr_t to(const PPCAssembler*) const { return m_to; }
        JumpType type() const { return m_type; }
        JumpLinkType linkType() const { return m_linkType; }
        void setLinkType(JumpLinkType linkType) { ASSERT(m_linkType == LinkInvalid); m_linkType = linkType; }
        Condition condition() const { return m_condition; }
        bool isThunk() const { return false; }
    private:
        intptr_t m_from;
        intptr_t m_to;
        JumpType m_type;
        JumpLinkType m_linkType;
        Condition m_condition;
    };

    void emitInst(PPCWord op)
    {
        m_buffer.putInt(op);
    }

    void nop()
    {
        emitInst(PPC_NOP);
    }

    void move(RegisterID rd, RegisterID rs)
    {
        /* or rd, rs, rs */
        emitInst((31 << LOGIC_OP_SH_OP1) | (444 << LOGIC_OP_SH_OP2) | (rd << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (rs << LOGIC_OP_SH_RB));
    }

    /* Set an immediate value to a register.  This may generate 1 or 2
       instructions.  */
    void li(RegisterID dest, int imm)
    {
        if (imm >= -32768 && imm <= 32767)
            addi(dest, PPCRegisters::r0, imm);
        else {
            lis(dest, imm >> 16);
            if (imm & 0xffff)
                ori(dest, dest, imm);
        }
    }

    void lis(RegisterID rt, int imm)
    {
        /* addis rd, 0, imm */
        emitInst((15 << ARITH_OP_SH_OP1) | (rt << ARITH_OP_SH_RD) | (PPCRegisters::r0 << ARITH_OP_SH_RA) | (imm & 0xFFFF));
    }

    void addi(RegisterID rt, RegisterID rs, int imm)
    {
        emitInst((14 << ARITH_OP_SH_OP1) | (rt << ARITH_OP_SH_RD) | (rs << ARITH_OP_SH_RA) | (imm & 0xFFFF));
    }

    void addis(RegisterID rt, RegisterID rs, int imm)
    {
        /* addis rd, rs, imm */
        emitInst((15 << ARITH_OP_SH_OP1) | (rt << ARITH_OP_SH_RD) | (rs << ARITH_OP_SH_RA) | (imm & 0xFFFF));
    }

    void addic(RegisterID rt, RegisterID ra, int imm, bool flags = false)
    {
        /* addic rt, ra, imm / addic. rt, ra, imm */
        emitInst(((flags ? 13 : 12) << ARITH_OP_SH_OP1) | (rt << ARITH_OP_SH_RD) | (ra << ARITH_OP_SH_RA) | (imm & 0xFFFF));
    }

    void subfic(RegisterID rt, RegisterID ra, int imm)
    {
        /* rt = imm - ra, sets CA */
        emitInst((8 << ARITH_OP_SH_OP1) | (rt << ARITH_OP_SH_RD) | (ra << ARITH_OP_SH_RA) | (imm & 0xFFFF));
    }

    void add(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(266, rd, rs, rt, false, flags);
    }

    void addo(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(266, rd, rs, rt, true, flags);
    }

    void addc(RegisterID rd, RegisterID ra, RegisterID rb, bool flags = false)
    {
        emitXO(10, rd, ra, rb, false, flags);
    }

    void adde(RegisterID rd, RegisterID ra, RegisterID rb, bool flags = false)
    {
        emitXO(138, rd, ra, rb, false, flags);
    }

    void addze(RegisterID rd, RegisterID ra, bool flags = false)
    {
        emitXO(202, rd, ra, PPCRegisters::r0, false, flags);
    }

    void addme(RegisterID rd, RegisterID ra, bool flags = false)
    {
        emitXO(234, rd, ra, PPCRegisters::r0, false, flags);
    }

    void sub(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        /* subf rd, rt, rs */
        emitXO(40, rd, rt, rs, false, flags);
    }

    void subo(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        /* subf rd, rt, rs */
        emitXO(40, rd, rt, rs, true, flags);
    }

    // The subf family in assembler operand order: rd = rb - ra.
    void subf(RegisterID rd, RegisterID ra, RegisterID rb, bool flags = false)
    {
        emitXO(40, rd, ra, rb, false, flags);
    }

    void subfc(RegisterID rd, RegisterID ra, RegisterID rb, bool flags = false)
    {
        emitXO(8, rd, ra, rb, false, flags);
    }

    void subfe(RegisterID rd, RegisterID ra, RegisterID rb, bool flags = false)
    {
        emitXO(136, rd, ra, rb, false, flags);
    }

    void subfze(RegisterID rd, RegisterID ra, bool flags = false)
    {
        emitXO(200, rd, ra, PPCRegisters::r0, false, flags);
    }

    void subfme(RegisterID rd, RegisterID ra, bool flags = false)
    {
        emitXO(232, rd, ra, PPCRegisters::r0, false, flags);
    }

    void neg(RegisterID rd, RegisterID rs, bool flags = false)
    {
        /* neg rd, rs */
        emitXO(104, rd, rs, PPCRegisters::r0, false, flags);
    }

    void nego(RegisterID rd, RegisterID rs, bool flags = false)
    {
        /* neg rd, rs */
        emitXO(104, rd, rs, PPCRegisters::r0, true, flags);
    }

    void mullw(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(235, rd, rs, rt, false, flags);
    }

    void mulli(RegisterID rd, RegisterID rs, int imm)
    {
        emitInst((7 << ARITH_OP_SH_OP1) | (rd << ARITH_OP_SH_RD) | (rs << ARITH_OP_SH_RA) | (imm & 0xffff));
    }

    void mullwo(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(235, rd, rs, rt, true, flags);
    }

    void mulhw(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(75, rd, rs, rt, false, flags);
    }

    void mulhwu(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(11, rd, rs, rt, false, flags);
    }

    void divw(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(491, rd, rs, rt, false, flags);
    }

    void divwo(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(491, rd, rs, rt, true, flags);
    }

    void divwu(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitXO(459, rd, rs, rt, false, flags);
    }

    void andInsn(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        /* and rd, rs, rt */
        emitLogic(28, rd, rs, rt, flags);
    }

    void andc(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitLogic(60, rd, rs, rt, flags);
    }

    void andi(RegisterID rt, RegisterID rs, int imm)
    {
        /* andi. rt, rs, imm */
        emitInst((28 << LOGIC_OP_SH_OP1) | (rt << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (imm & 0xffff));
    }

    void andis(RegisterID rt, RegisterID rs, int imm)
    {
        /* andis. rt, rs, imm */
        emitInst((29 << LOGIC_OP_SH_OP1) | (rt << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (imm & 0xffff));
    }

    void nor(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitLogic(124, rd, rs, rt, flags);
    }

    void nand(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitLogic(476, rd, rs, rt, flags);
    }

    void eqv(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitLogic(284, rd, rs, rt, flags);
    }

    void orInsn(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        /* or rd, rs, rt */
        emitLogic(444, rd, rs, rt, flags);
    }

    void orc(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        emitLogic(412, rd, rs, rt, flags);
    }

    void ori(RegisterID rt, RegisterID rs, int imm)
    {
        emitInst((24 << LOGIC_OP_SH_OP1) | (rt << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (imm & 0xffff));
    }

    void oris(RegisterID rt, RegisterID rs, int imm)
    {
        emitInst((25 << LOGIC_OP_SH_OP1) | (rt << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (imm & 0xffff));
    }

    void xorInsn(RegisterID rd, RegisterID rs, RegisterID rt, bool flags = false)
    {
        /* xor rd, rs, rt */
        emitLogic(316, rd, rs, rt, flags);
    }

    void xori(RegisterID rt, RegisterID rs, int imm)
    {
        emitInst((26 << LOGIC_OP_SH_OP1) | (rt << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (imm & 0xffff));
    }

    void xoris(RegisterID rt, RegisterID rs, int imm)
    {
        emitInst((27 << LOGIC_OP_SH_OP1) | (rt << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (imm & 0xffff));
    }

    void cntlzw(RegisterID ra, RegisterID rs, bool flags = false)
    {
        emitLogic(26, ra, rs, PPCRegisters::r0, flags);
    }

    void cmp(CrID cr, RegisterID rt, RegisterID rs)
    {
        emitInst((31 << CMP_OP_SH_OP1) | (cr << CMP_OP_SH_CR) | (rt << CMP_OP_SH_RA) | (rs << CMP_OP_SH_RB));
    }

    void cmpl(CrID cr, RegisterID rt, RegisterID rs)
    {
        emitInst((31 << CMP_OP_SH_OP1) | (32 << CMP_OP_SH_OP2) | (cr << CMP_OP_SH_CR) | (rt << CMP_OP_SH_RA) | (rs << CMP_OP_SH_RB));
    }

    void cmpi(CrID cr, RegisterID rt, int imm)
    {
        emitInst((11 << CMP_OP_SH_OP1) | (cr << CMP_OP_SH_CR) | (rt << CMP_OP_SH_RA) | (imm & 0xffff));
    }

    void cmpli(CrID cr, RegisterID rt, int imm)
    {
        emitInst((10 << CMP_OP_SH_OP1) | (cr << CMP_OP_SH_CR) | (rt << CMP_OP_SH_RA) | (imm & 0xffff));
    }

    // CR bit logic. d, a and b are CR bit numbers (0-31), CrID plus 0-3 for LT, GT, EQ, SO.
    void crand(int d, int a, int b) { emitCrLogic(257, d, a, b); }
    void crandc(int d, int a, int b) { emitCrLogic(129, d, a, b); }
    void creqv(int d, int a, int b) { emitCrLogic(289, d, a, b); }
    void crnand(int d, int a, int b) { emitCrLogic(225, d, a, b); }
    void crnor(int d, int a, int b) { emitCrLogic(33, d, a, b); }
    void cror(int d, int a, int b) { emitCrLogic(449, d, a, b); }
    void crorc(int d, int a, int b) { emitCrLogic(417, d, a, b); }
    void crxor(int d, int a, int b) { emitCrLogic(193, d, a, b); }

    void mcrf(CrID crd, CrID crs)
    {
        emitInst((19 << LOGIC_OP_SH_OP1) | (crd << CMP_OP_SH_CR) | (crs << ARITH_OP_SH_RA));
    }

    void extsb(RegisterID rt, RegisterID rs, bool flags = false)
    {
        /* extsb rt, rs: rt is RA, rs is RS */
        emitLogic(954, rt, rs, PPCRegisters::r0, flags);
    }

    void extsh(RegisterID rt, RegisterID rs, bool flags = false)
    {
        /* extsh rt, rs: rt is RA, rs is RS */
        emitLogic(922, rt, rs, PPCRegisters::r0, flags);
    }

    void mfcr(RegisterID rt)
    {
        emitInst((31 << ARITH_OP_SH_OP1) | (19 << ARITH_OP_SH_OP2) | (rt << ARITH_OP_SH_RD));
    }

    void mtcrf(int mask, RegisterID rs)
    {
        emitInst((31 << ARITH_OP_SH_OP1) | (rs << ARITH_OP_SH_RD) | ((mask & 0xff) << 12) | (144 << ARITH_OP_SH_OP2));
    }

    void slwi(RegisterID rd, RegisterID rt, int shamt)
    {
        /* rlwinm rd, rt, shamt, 0, 31 - shamt */
        rlwinm(rd, rt, shamt & 0x1f, 0, 31 - (shamt & 0x1f));
    }

    void slw(RegisterID rd, RegisterID rt, RegisterID rs, bool flags = false)
    {
        emitLogic(24, rd, rt, rs, flags);
    }

    void srawi(RegisterID rd, RegisterID rt, int shamt, bool flags = false)
    {
        emitInst((31 << LOGIC_OP_SH_OP1) | (824 << LOGIC_OP_SH_OP2) | (rd << LOGIC_OP_SH_RA) | (rt << LOGIC_OP_SH_RS) | ((shamt & 0x1f) << LOGIC_OP_SH_SH) | flags);
    }

    void sraw(RegisterID rd, RegisterID rt, RegisterID rs, bool flags = false)
    {
        emitLogic(792, rd, rt, rs, flags);
    }

    void srwi(RegisterID rd, RegisterID rt, int shamt)
    {
        /* rlwinm rd, rt, 32 - shamt, shamt, 31 */
        rlwinm(rd, rt, (32 - (shamt & 0x1f)) & 0x1f, shamt & 0x1f, 31);
    }

    void srw(RegisterID rd, RegisterID rt, RegisterID rs, bool flags = false)
    {
        emitLogic(536, rd, rt, rs, flags);
    }

    void rlwinm(RegisterID rd, RegisterID rt, int shamt, int mb, int me, bool flags = false)
    {
        emitInst((21 << ROLL_OP_SH_OP1) | (rd << ROLL_OP_SH_RA) | (rt << ROLL_OP_SH_RS) | ((shamt & 0x1f) << ROLL_OP_SH_SH) | ((mb & 0x1f) << ROLL_OP_SH_MB) | ((me & 0x1f) << ROLL_OP_SH_ME) | flags);
    }

    void rlwimi(RegisterID rd, RegisterID rt, int shamt, int mb, int me, bool flags = false)
    {
        emitInst((20 << ROLL_OP_SH_OP1) | (rd << ROLL_OP_SH_RA) | (rt << ROLL_OP_SH_RS) | ((shamt & 0x1f) << ROLL_OP_SH_SH) | ((mb & 0x1f) << ROLL_OP_SH_MB) | ((me & 0x1f) << ROLL_OP_SH_ME) | flags);
    }

    void rlwnm(RegisterID rd, RegisterID rt, RegisterID rb, int mb, int me, bool flags = false)
    {
        emitInst((23 << ROLL_OP_SH_OP1) | (rd << ROLL_OP_SH_RA) | (rt << ROLL_OP_SH_RS) | (rb << ROLL_OP_SH_RB) | ((mb & 0x1f) << ROLL_OP_SH_MB) | ((me & 0x1f) << ROLL_OP_SH_ME) | flags);
    }

    // D-form loads and stores: rt, offset(rs). rs as r0 means an absolute address.
    void lbz(RegisterID rt, RegisterID rs, int offset) { emitD(34, rt, rs, offset); }
    void lbzu(RegisterID rt, RegisterID rs, int offset) { emitD(35, rt, rs, offset); }
    void lhz(RegisterID rt, RegisterID rs, int offset) { emitD(40, rt, rs, offset); }
    void lhzu(RegisterID rt, RegisterID rs, int offset) { emitD(41, rt, rs, offset); }
    void lha(RegisterID rt, RegisterID rs, int offset) { emitD(42, rt, rs, offset); }
    void lhau(RegisterID rt, RegisterID rs, int offset) { emitD(43, rt, rs, offset); }
    void lwz(RegisterID rt, RegisterID rs, int offset) { emitD(32, rt, rs, offset); }
    void lwzu(RegisterID rt, RegisterID rs, int offset) { emitD(33, rt, rs, offset); }
    void stb(RegisterID rt, RegisterID rs, int offset) { emitD(38, rt, rs, offset); }
    void stbu(RegisterID rt, RegisterID rs, int offset) { emitD(39, rt, rs, offset); }
    void sth(RegisterID rt, RegisterID rs, int offset) { emitD(44, rt, rs, offset); }
    void sthu(RegisterID rt, RegisterID rs, int offset) { emitD(45, rt, rs, offset); }
    void stw(RegisterID rt, RegisterID rs, int offset) { emitD(36, rt, rs, offset); }
    void stwu(RegisterID rt, RegisterID rs, int offset) { emitD(37, rt, rs, offset); }
    void lmw(RegisterID rt, RegisterID rs, int offset) { emitD(46, rt, rs, offset); }
    void stmw(RegisterID rt, RegisterID rs, int offset) { emitD(47, rt, rs, offset); }

    // X-form loads and stores: rt, ra, rb, address ra + rb (ra as r0 means rb alone).
    void lbzx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(87, rt, ra, rb); }
    void lhzx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(279, rt, ra, rb); }
    void lhax(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(343, rt, ra, rb); }
    void lwzx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(23, rt, ra, rb); }
    void stbx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(215, rt, ra, rb); }
    void sthx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(407, rt, ra, rb); }
    void stwx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(151, rt, ra, rb); }
    void stwux(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(183, rt, ra, rb); }
    void lhbrx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(790, rt, ra, rb); }
    void lwbrx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(534, rt, ra, rb); }
    void sthbrx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(918, rt, ra, rb); }
    void stwbrx(RegisterID rt, RegisterID ra, RegisterID rb) { emitX(662, rt, ra, rb); }

    void mtlr(RegisterID rs)
    {
        /* mtspr 8, rs */
        emitInst((31 << MOVSPR_OP_SH_OP1) | (rs << MOVSPR_OP_SH_RD) | (SPR_LR << MOVSPR_OP_SH_SPR) | (467 << MOVSPR_OP_SH_OP2));
    }

    void mflr(RegisterID rt)
    {
        /* mfspr 8, rt */
        emitInst((31 << MOVSPR_OP_SH_OP1) | (rt << MOVSPR_OP_SH_RD) | (SPR_LR << MOVSPR_OP_SH_SPR) | (339 << MOVSPR_OP_SH_OP2));
    }

    void mtctr(RegisterID rs)
    {
        /* mtspr 9, rs */
        emitInst((31 << MOVSPR_OP_SH_OP1) | (rs << MOVSPR_OP_SH_RD) | (SPR_CTR << MOVSPR_OP_SH_SPR) | (467 << MOVSPR_OP_SH_OP2));
    }

    void mfctr(RegisterID rt)
    {
        /* mfspr 9, rt */
        emitInst((31 << MOVSPR_OP_SH_OP1) | (rt << MOVSPR_OP_SH_RD) | (SPR_CTR << MOVSPR_OP_SH_SPR) | (339 << MOVSPR_OP_SH_OP2));
    }

    void mtxer(RegisterID rs)
    {
        /* mtspr 1, rs */
        emitInst((31 << MOVSPR_OP_SH_OP1) | (rs << MOVSPR_OP_SH_RD) | (SPR_XER << MOVSPR_OP_SH_SPR) | (467 << MOVSPR_OP_SH_OP2));
    }

    void mfxer(RegisterID rt)
    {
        /* mfspr 1, rt */
        emitInst((31 << MOVSPR_OP_SH_OP1) | (rt << MOVSPR_OP_SH_RD) | (SPR_XER << MOVSPR_OP_SH_SPR) | (339 << MOVSPR_OP_SH_OP2));
    }

    void mtfsb0(int bit)
    {
        emitInst((63 << MOVSPR_OP_SH_OP1) | (bit << MOVSPR_OP_SH_RD) | (70 << MOVSPR_OP_SH_OP2));
    }

    void mtfsb1(int bit)
    {
        emitInst((63 << MOVSPR_OP_SH_OP1) | (bit << MOVSPR_OP_SH_RD) | (38 << MOVSPR_OP_SH_OP2));
    }

    void mffs(FPRegisterID ft)
    {
        emitInst((63 << MOVSPR_OP_SH_OP1) | (ft << MOVSPR_OP_SH_RD) | (583 << MOVSPR_OP_SH_OP2));
    }

    void mtfsf(int mask, FPRegisterID fb)
    {
        emitInst((63 << FLOAT_OP_SH_OP1) | ((mask & 0xff) << 17) | (fb << FLOAT_OP_SH_RB) | (711 << FLOAT_OP_SH_OP2));
    }

    void mtfsfi(CrID cr, int imm)
    {
        emitInst((63 << FLOAT_OP_SH_OP1) | (cr << CMP_OP_SH_CR) | ((imm & 0xf) << 12) | (134 << FLOAT_OP_SH_OP2));
    }

    void mcrxr(CrID cr)
    {
        emitInst((31 << MOVSPR_OP_SH_OP1) | (cr << CMP_OP_SH_CR) | (512 << MOVSPR_OP_SH_OP2));
    }

    void sync() { emitInst(0x7c0004ac); }
    void isync() { emitInst(0x4c00012c); }
    void eieio() { emitInst(0x7c0006ac); }
    void dcbst(RegisterID ra, RegisterID rb) { emitX(54, PPCRegisters::r0, ra, rb); }
    void dcbf(RegisterID ra, RegisterID rb) { emitX(86, PPCRegisters::r0, ra, rb); }
    void icbi(RegisterID ra, RegisterID rb) { emitX(982, PPCRegisters::r0, ra, rb); }

    void tw(int to, RegisterID ra, RegisterID rb) { emitInst((31 << ARITH_OP_SH_OP1) | ((to & 0x1f) << ARITH_OP_SH_RD) | (ra << ARITH_OP_SH_RA) | (rb << ARITH_OP_SH_RB) | (4 << ARITH_OP_SH_OP2)); }
    void twi(int to, RegisterID ra, int imm) { emitInst((3 << ARITH_OP_SH_OP1) | ((to & 0x1f) << ARITH_OP_SH_RD) | (ra << ARITH_OP_SH_RA) | (imm & 0xffff)); }
    void trap() { emitInst(PPC_TRAP); }

    void bctr(void)
    {
        emitInst((19 << BRANCH_OP_SH_OP1) | (528 << BRANCH_OP_SH_OP2) | (20 << BRANCH_OP_SH_BO));
    }

    void blr(void)
    {
        emitInst((19 << BRANCH_OP_SH_OP1) | (16 << BRANCH_OP_SH_OP2) | (20 << BRANCH_OP_SH_BO));
    }

    void bctrl(void)
    {
        emitInst((19 << BRANCH_OP_SH_OP1) | (528 << BRANCH_OP_SH_OP2) | (20 << BRANCH_OP_SH_BO) | (1 << BRANCH_OP_SH_LK));
    }

    void blrl(void)
    {
        emitInst((19 << BRANCH_OP_SH_OP1) | (16 << BRANCH_OP_SH_OP2) | (20 << BRANCH_OP_SH_BO) | (1 << BRANCH_OP_SH_LK));
    }

    // A program interrupt, which Cafe OS turns into a crash dump.
    void bkpt()
    {
        trap();
    }

    // Branch displacements are in bytes from the branch itself.
    void b(int imm)
    {
        /* b imm */
        emitInst((18 << BRANCH_OP_SH_OP1) | (imm & 0x03fffffc));
    }

    void bl(int imm)
    {
        /* bl imm */
        emitInst((18 << BRANCH_OP_SH_OP1) | (imm & 0x03fffffc) | (1 << BRANCH_OP_SH_LK));
    }

    void bc(int bo, int bi, int imm)
    {
        /* bc BO, BI, imm */
        emitInst((16 << BRANCH_OP_SH_OP1) | ((bo & 0x1f) << BRANCH_OP_SH_BO) | ((bi & 0x1f) << BRANCH_OP_SH_BI) | (imm & 0xfffc));
    }

    void bc(Condition cond, CrID cr, int imm)
    {
        if (cond == ConditionAlways)
            bc(BO_ALWAYS, 0, imm);
        else
            bc((cond & 1) ? BO_FALSE : BO_TRUE, cr + (cond >> 1), imm);
    }

    void bt(int imm) { bc(BO_ALWAYS, 0, imm); }
    void bge(CrID cr, int imm) { bc(ConditionGE, cr, imm); }
    void blt(CrID cr, int imm) { bc(ConditionLT, cr, imm); }
    void ble(CrID cr, int imm) { bc(ConditionLE, cr, imm); }
    void bgt(CrID cr, int imm) { bc(ConditionGT, cr, imm); }
    void bne(CrID cr, int imm) { bc(ConditionNE, cr, imm); }
    void beq(CrID cr, int imm) { bc(ConditionEQ, cr, imm); }
    void bso(CrID cr, int imm) { bc(ConditionSO, cr, imm); }
    void bno(CrID cr, int imm) { bc(ConditionNS, cr, imm); }
    void bdnz(int imm) { bc(BO_DNZ, 0, imm); }
    void bdz(int imm) { bc(BO_DZ, 0, imm); }

    void fabs(FPRegisterID ft, FPRegisterID fs) { emitFloatX(264, ft, fs); }
    void fneg(FPRegisterID ft, FPRegisterID fs) { emitFloatX(40, ft, fs); }
    void fnabs(FPRegisterID ft, FPRegisterID fs) { emitFloatX(136, ft, fs); }
    void fmr(FPRegisterID ft, FPRegisterID fs) { emitFloatX(72, ft, fs); }

    void frsp(FPRegisterID ft, FPRegisterID fs)
    {
        // NOTE-- HID2[PSE] should be zero!
        emitFloatX(12, ft, fs);
    }

    void fctiw(FPRegisterID fd, FPRegisterID ft, bool flags = false) { emitFloatX(14, fd, ft, flags); }
    void fctiwz(FPRegisterID fd, FPRegisterID ft, bool flags = false) { emitFloatX(15, fd, ft, flags); }

    // A-form arithmetic: fd = fa op fb, or fa * fc (+/-) fb for the multiply-adds. The single
    // forms round to single precision.
    void fadd(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(63, 21, fd, fs, ft, PPCRegisters::f0); }
    void fsub(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(63, 20, fd, fs, ft, PPCRegisters::f0); }
    void fmul(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(63, 25, fd, fs, PPCRegisters::f0, ft); }
    void fdiv(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(63, 18, fd, fs, ft, PPCRegisters::f0); }
    void fadds(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(59, 21, fd, fs, ft, PPCRegisters::f0); }
    void fsubs(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(59, 20, fd, fs, ft, PPCRegisters::f0); }
    void fmuls(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(59, 25, fd, fs, PPCRegisters::f0, ft); }
    void fdivs(FPRegisterID fd, FPRegisterID fs, FPRegisterID ft) { emitFloatA(59, 18, fd, fs, ft, PPCRegisters::f0); }
    void fmadd(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(63, 29, fd, fa, fb, fc); }
    void fmsub(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(63, 28, fd, fa, fb, fc); }
    void fnmadd(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(63, 31, fd, fa, fb, fc); }
    void fnmsub(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(63, 30, fd, fa, fb, fc); }
    void fmadds(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(59, 29, fd, fa, fb, fc); }
    void fmsubs(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(59, 28, fd, fa, fb, fc); }
    void fnmadds(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(59, 31, fd, fa, fb, fc); }
    void fnmsubs(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(59, 30, fd, fa, fb, fc); }
    // fd = fa >= 0 ? fc : fb
    void fsel(FPRegisterID fd, FPRegisterID fa, FPRegisterID fc, FPRegisterID fb) { emitFloatA(63, 23, fd, fa, fb, fc); }
    void fres(FPRegisterID fd, FPRegisterID fb) { emitFloatA(59, 24, fd, PPCRegisters::f0, fb, PPCRegisters::f0); }
    void frsqrte(FPRegisterID fd, FPRegisterID fb) { emitFloatA(63, 26, fd, PPCRegisters::f0, fb, PPCRegisters::f0); }

    void lfs(FPRegisterID ft, RegisterID rs, int offset) { emitD(48, ft, rs, offset); }
    void lfd(FPRegisterID ft, RegisterID rs, int offset) { emitD(50, ft, rs, offset); }
    void stfs(FPRegisterID ft, RegisterID rs, int offset) { emitD(52, ft, rs, offset); }
    void stfd(FPRegisterID ft, RegisterID rs, int offset) { emitD(54, ft, rs, offset); }
    void lfsx(FPRegisterID ft, RegisterID ra, RegisterID rb) { emitX(535, ft, ra, rb); }
    void lfdx(FPRegisterID ft, RegisterID ra, RegisterID rb) { emitX(599, ft, ra, rb); }
    void stfsx(FPRegisterID ft, RegisterID ra, RegisterID rb) { emitX(663, ft, ra, rb); }
    void stfdx(FPRegisterID ft, RegisterID ra, RegisterID rb) { emitX(727, ft, ra, rb); }
    void stfiwx(FPRegisterID ft, RegisterID ra, RegisterID rb) { emitX(983, ft, ra, rb); }

    void fcmpo(CrID cr, FPRegisterID fs, FPRegisterID ft)
    {
        emitInst((63 << CMP_OP_SH_OP1) | (32 << CMP_OP_SH_OP2) | (cr << CMP_OP_SH_CR) | (fs << CMP_OP_SH_RA) | (ft << CMP_OP_SH_RB));
    }

    void fcmpu(CrID cr, FPRegisterID fs, FPRegisterID ft)
    {
        emitInst((63 << CMP_OP_SH_OP1) | (cr << CMP_OP_SH_CR) | (fs << CMP_OP_SH_RA) | (ft << CMP_OP_SH_RB));
    }

    // Patchable sequences. Each has a fixed size and returns the label its linker expects.

    // A jump: bc (bc 20, 0 when unconditional) and four nops. Returns the label past the block.
    AssemblerLabel jumpBlock(Condition cond = ConditionAlways, CrID cr = CR0)
    {
        bc(cond, cr, 0);
        nop();
        nop();
        nop();
        nop();
        return m_buffer.label();
    }

    // A call that starts out as a bl and grows into the lis/ori form when the target is out of
    // bl's reach. Returns the label past it, the return address.
    AssemblerLabel nearCallBlock()
    {
        nop();
        nop();
        nop();
        bl(0);
        return m_buffer.label();
    }

    // A call through lr, r0 holding the target. Returns the label past it.
    AssemblerLabel callBlock()
    {
        lis(PPCRegisters::r0, 0);
        ori(PPCRegisters::r0, PPCRegisters::r0, 0);
        mtlr(PPCRegisters::r0);
        blrl();
        return m_buffer.label();
    }

    // rd = value in exactly two words, so linkPointer and repatchPointer can rewrite it. Returns
    // the label of the lis.
    AssemblerLabel movePatchable(RegisterID rd, uint32_t value)
    {
        AssemblerLabel result = m_buffer.label();
        lis(rd, value >> 16);
        ori(rd, rd, value & 0xffff);
        return result;
    }

    // General helpers

    AssemblerLabel labelIgnoringWatchpoints()
    {
        return m_buffer.label();
    }

    // True while the next word would land in the maxJumpReplacementSize bytes after the last
    // watchpoint label. A jump that starts there has to keep its full block, or the replacement
    // jump would cover code that compaction pulled in behind it.
    bool inWatchpointTail() const
    {
        return static_cast<int>(m_buffer.codeSize()) < m_indexOfTailOfLastWatchpoint;
    }

    AssemblerLabel labelForWatchpoint()
    {
        AssemblerLabel result = m_buffer.label();
        if (static_cast<int>(result.offset()) != m_indexOfLastWatchpoint)
            result = label();
        m_indexOfLastWatchpoint = result.offset();
        m_indexOfTailOfLastWatchpoint = result.offset() + maxJumpReplacementSize();
        return result;
    }

    AssemblerLabel label()
    {
        AssemblerLabel result = m_buffer.label();
        while (static_cast<int>(result.offset()) < m_indexOfTailOfLastWatchpoint) [[unlikely]] {
            nop();
            result = m_buffer.label();
        }
        return result;
    }

    AssemblerLabel align(int alignment)
    {
        while (!m_buffer.isAligned(alignment))
            bkpt();

        return label();
    }

    AssemblerLabel alignWithNop(int alignment)
    {
        while (!m_buffer.isAligned(alignment))
            nop();

        return label();
    }

    static void* getRelocatedAddress(void* code, AssemblerLabel label)
    {
        ASSERT(label.isSet());
        return reinterpret_cast<void*>(reinterpret_cast<char*>(code) + label.offset());
    }

    static int getDifferenceBetweenLabels(AssemblerLabel a, AssemblerLabel b)
    {
        return b.offset() - a.offset();
    }

    // Assembler admin methods:

    size_t codeSize() const
    {
        return m_buffer.codeSize();
    }

    unsigned debugOffset() { return m_buffer.debugOffset(); }

    static unsigned getCallReturnOffset(AssemblerLabel call)
    {
        ASSERT(call.isSet());
        return call.offset();
    }

    static bool canCompact(JumpType jumpType) { return jumpType != JumpFixed; }

    static int jumpSizeDelta(JumpType jumpType, JumpLinkType jumpLinkType) { return JUMP_ENUM_SIZE(jumpType) - JUMP_ENUM_SIZE(jumpLinkType); }

    // from is the end of the block as the buffer has it, before this jump shrinks. An unconditional
    // jump compacts to a bare b with b's reach; everything else takes the shapes a fresh block links to.
    static JumpLinkType computeJumpType(JumpType jumpType, const uint8_t* from, const uint8_t* to)
    {
        intptr_t diff = reinterpret_cast<intptr_t>(to) - (reinterpret_cast<intptr_t>(from) - 5 * sizeof(PPCWord));
        if (jumpType == JumpNoCondition)
            return fitsBranch26(diff) ? LinkBranch : LinkBranchOverCTR;
        const PPCWord fresh[5] = { 0, PPC_NOP, PPC_NOP, PPC_NOP, PPC_NOP };
        return linkTypeFor(fresh, reinterpret_cast<intptr_t>(from) - 5 * sizeof(PPCWord), reinterpret_cast<intptr_t>(to));
    }

    static JumpLinkType computeJumpType(LinkRecord& record, const uint8_t* from, const uint8_t* to)
    {
        JumpLinkType linkType = computeJumpType(record.type(), from, to);
        record.setLinkType(linkType);
        return linkType;
    }

    Vector<LinkRecord, 0, UnsafeVectorOverflow>& jumpsToLink()
    {
        std::sort(m_jumpsToLink.begin(), m_jumpsToLink.end(), [](auto& a, auto& b) {
            return a.from() < b.from();
        });
        return m_jumpsToLink;
    }

    // from is where the jump ends in the copy being written, fromInstruction the same place at the
    // address the code runs from. A compacted jump is the first JUMP_ENUM_SIZE(linkType) bytes of
    // its block, with the bc jumpBlock wrote still in its first word. A forward target only moves
    // closer as later jumps shrink, so the shape computeJumpType picked still reaches.
    template<MachineCodeCopyMode copy>
    static void link(LinkRecord& record, uint8_t* from, const uint8_t* fromInstruction, uint8_t* to)
    {
        intptr_t target = reinterpret_cast<intptr_t>(to);
        if (!canCompact(record.type()) || record.linkType() == LinkBranchOverCTR || record.linkType() == LinkInvalid) {
            PPCWord* block = reinterpret_cast_ptr<PPCWord*>(from) - 5;
            intptr_t blockAddress = reinterpret_cast<intptr_t>(fromInstruction) - 5 * sizeof(PPCWord);
            writeJumpBlock<copy>(linkTypeFor(block, blockAddress, target), block, blockAddress, target);
            return;
        }
        size_t size = JUMP_ENUM_SIZE(record.linkType());
        PPCWord* start = reinterpret_cast_ptr<PPCWord*>(from - size);
        intptr_t startAddress = reinterpret_cast<intptr_t>(fromInstruction) - static_cast<intptr_t>(size);
        writeCompactJump<copy>(record.linkType(), start, startAddress, target);
    }

    // Linking & patching:
    //
    // 'link' and 'patch' methods are for use on unprotected code - such as the code
    // within the AssemblerBuffer, and code being patched by the patch buffer.  Once
    // code has been finalized it is (platform support permitting) within a non-
    // writable region of memory; to modify the code in an execute-only execuable
    // pool the 'repatch' and 'relink' methods should be used.

    // Links inside the buffer. Only the relative shapes fit here, since the buffer gets copied.
    void linkJump(AssemblerLabel from, AssemblerLabel to)
    {
        ASSERT(to.isSet());
        ASSERT(from.isSet());
        char* base = static_cast<char*>(m_buffer.data());
        PPCWord* block = reinterpret_cast_ptr<PPCWord*>(base + from.offset()) - 5;
        intptr_t target = reinterpret_cast<intptr_t>(base + to.offset());
        JumpLinkType linkType = linkTypeFor(block, reinterpret_cast<intptr_t>(block), target);
        RELEASE_ASSERT(linkType != LinkBranchOverCTR);
        writeJumpBlock<MachineCodeCopyMode::Memcpy>(linkType, block, reinterpret_cast<intptr_t>(block), target);
    }

    void linkJump(AssemblerLabel from, AssemblerLabel to, JumpType type, Condition condition)
    {
        ASSERT(to.isSet());
        ASSERT(from.isSet());
        m_jumpsToLink.append(LinkRecord(from.offset(), to.offset(), type, condition));
    }

    static void linkJump(void* code, AssemblerLabel from, void* to)
    {
        ASSERT(from.isSet());
        PPCWord* block = reinterpret_cast_ptr<PPCWord*>(static_cast<char*>(code) + from.offset()) - 5;
        writeJumpBlock<MachineCodeCopyMode::Memcpy>(block, to);
    }

    static void linkTailCall(void* code, AssemblerLabel from, void* to)
    {
        linkJump(code, from, to);
    }

    static void linkCall(void* code, AssemblerLabel from, void* to)
    {
        ASSERT(from.isSet());
        PPCWord* block = reinterpret_cast_ptr<PPCWord*>(static_cast<char*>(code) + from.offset()) - 4;
        writeCallBlock<MachineCodeCopyMode::Memcpy>(block, reinterpret_cast<intptr_t>(block), reinterpret_cast<intptr_t>(to));
    }

    static void linkPointer(void* code, AssemblerLabel where, void* value)
    {
        ASSERT(where.isSet());
        setPointer<MachineCodeCopyMode::Memcpy>(reinterpret_cast_ptr<PPCWord*>(static_cast<char*>(code) + where.offset()), value);
    }

    // The static relink and repatch methods take the address the code runs from, and write
    // through it. Off the codegen pool's thread each one queues itself for the pool's thread.
    static void relinkJump(void* from, void* to)
    {
        if (queuedForPoolThread([=] { relinkJump(from, to); }))
            return;
        PPCWord* block = reinterpret_cast_ptr<PPCWord*>(from) - 5;
        unsigned size = writeJumpBlock<MachineCodeCopyMode::JITMemcpy>(block, to);
        cacheFlush(block, size);
    }

    static void relinkTailCall(void* from, void* to)
    {
        relinkJump(from, to);
    }

    static void relinkCall(void* from, void* to)
    {
        if (queuedForPoolThread([=] { relinkCall(from, to); }))
            return;
        PPCWord* block = reinterpret_cast<PPCWord*>(from) - 4;
        writeCallBlock<MachineCodeCopyMode::JITMemcpy>(block, reinterpret_cast<intptr_t>(block), reinterpret_cast<intptr_t>(to));
        cacheFlush(block, 4 * sizeof(PPCWord));
    }

    static void* readCallTarget(void* from)
    {
        PPCWord* block = reinterpret_cast<PPCWord*>(from) - 4;
        if ((block[3] & 0xfc000000) == 0x48000000) {
            int32_t displacement = static_cast<int32_t>((block[3] & 0x03fffffc) << 6) >> 6;
            return reinterpret_cast<char*>(block + 3) + displacement;
        }
        return readPointer(block);
    }

    static void repatchInt32(void* from, int32_t to)
    {
        if (queuedForPoolThread([=] { repatchInt32(from, to); }))
            return;
        setInt32<MachineCodeCopyMode::JITMemcpy>(reinterpret_cast<PPCWord*>(from), to);
        cacheFlush(from, 2 * sizeof(PPCWord));
    }

    static int32_t readInt32(void* from)
    {
        PPCWord* insn = reinterpret_cast<PPCWord*>(from);
        ASSERT((insn[0] & 0xfc000000) == 0x3c000000); // lis
        ASSERT((insn[1] & 0xfc000000) == 0x60000000); // ori
        return static_cast<int32_t>(((insn[0] & 0xffff) << 16) | (insn[1] & 0xffff));
    }

    static void repatchCompact(void* where, int32_t value)
    {
        repatchInt32(where, value);
    }

    static void repatchPointer(void* where, void* value)
    {
        if (queuedForPoolThread([=] { repatchPointer(where, value); }))
            return;
        setPointer<MachineCodeCopyMode::JITMemcpy>(reinterpret_cast<PPCWord*>(where), value);
        cacheFlush(where, 2 * sizeof(PPCWord));
    }

    static void* readPointer(void* where)
    {
        return reinterpret_cast<void*>(static_cast<uintptr_t>(static_cast<uint32_t>(readInt32(where))));
    }

    // Writes a b, or lis/ori/mtctr/bctr through r0 when the target is out of b's reach.
    static void replaceWithJump(void* instructionStart, void* to)
    {
        if (queuedForPoolThread([=] { replaceWithJump(instructionStart, to); }))
            return;
        PPCWord* where = reinterpret_cast<PPCWord*>(instructionStart);
        intptr_t diff = reinterpret_cast<intptr_t>(to) - reinterpret_cast<intptr_t>(where);
        if (fitsBranch26(diff)) {
            PPCWord insn = 0x48000000 | (diff & 0x03fffffc);
            machineCodeCopy<MachineCodeCopyMode::JITMemcpy>(where, &insn, sizeof(insn));
            cacheFlush(where, sizeof(insn));
            return;
        }
        PPCWord words[4];
        farJumpWords(words, reinterpret_cast<intptr_t>(to), SPR_CTR, false);
        machineCodeCopy<MachineCodeCopyMode::JITMemcpy>(where, words, sizeof(words));
        cacheFlush(where, sizeof(words));
    }

    static void replaceWithNops(void* instructionStart, size_t memoryToFillWithNopsInBytes)
    {
        if (queuedForPoolThread([=] { replaceWithNops(instructionStart, memoryToFillWithNopsInBytes); }))
            return;
        fillNops<MachineCodeCopyMode::JITMemcpy>(instructionStart, memoryToFillWithNopsInBytes);
        cacheFlush(instructionStart, memoryToFillWithNopsInBytes);
    }

    // Off the pool's thread, queues the repatch and returns true. On it, runs what's queued first,
    // so repatches land in the order they were asked for.
    template<typename Repatch>
    static bool queuedForPoolThread(Repatch&& repatch)
    {
#if OS(WIIU) && ENABLE(YARR_JIT)
        if (repatchOffPoolThread()) {
            queueRepatch(Function<void()>(std::forward<Repatch>(repatch)));
            return true;
        }
        runQueuedRepatches();
#else
        UNUSED_PARAM(repatch);
#endif
        return false;
    }

    static constexpr ptrdiff_t maxJumpReplacementSize()
    {
        return 4 * sizeof(PPCWord);
    }

    static constexpr ptrdiff_t patchableJumpSize()
    {
        return 5 * sizeof(PPCWord);
    }

    template<MachineCodeCopyMode copy>
    static void fillNops(void* base, size_t size)
    {
        RELEASE_ASSERT(!(size % sizeof(PPCWord)));
        PPCWord* ptr = static_cast<PPCWord*>(base);
        const PPCWord insn = PPC_NOP;
        for (size_t i = 0; i < size / sizeof(PPCWord); ++i)
            machineCodeCopy<copy>(ptr + i, &insn, sizeof(insn));
    }

    // Pushes written code out of the data cache and drops stale lines from the instruction cache,
    // one 32-byte line at a time. Under Cafe OS's codegen area the two halves go on either side of
    // the switch from RW- to R-X, so they're callable apart.
    static void flushDataCache(void* code, size_t size)
    {
#if defined(__powerpc__) || defined(__PPC__)
        uintptr_t line = reinterpret_cast<uintptr_t>(code) & ~(cacheLineSize - 1);
        uintptr_t end = reinterpret_cast<uintptr_t>(code) + size;
        for (; line < end; line += cacheLineSize)
            asm volatile("dcbst 0,%0" : : "r"(line) : "memory");
        asm volatile("sync" : : : "memory");
#else
        // Host builds only assemble code, they never run it.
        UNUSED_PARAM(code);
        UNUSED_PARAM(size);
#endif
    }

    static void invalidateInstructionCache(void* code, size_t size)
    {
#if defined(__powerpc__) || defined(__PPC__)
        uintptr_t line = reinterpret_cast<uintptr_t>(code) & ~(cacheLineSize - 1);
        uintptr_t end = reinterpret_cast<uintptr_t>(code) + size;
        for (; line < end; line += cacheLineSize)
            asm volatile("icbi 0,%0" : : "r"(line) : "memory");
        asm volatile("sync; isync" : : : "memory");
#else
        UNUSED_PARAM(code);
        UNUSED_PARAM(size);
#endif
    }

    static void cacheFlush(void* code, size_t size)
    {
        flushDataCache(code, size);
        invalidateInstructionCache(code, size);
    }

private:
    void emitD(int op, int rt, RegisterID ra, int imm)
    {
        emitInst((op << ARITH_OP_SH_OP1) | (rt << ARITH_OP_SH_RD) | (ra << ARITH_OP_SH_RA) | (imm & 0xFFFF));
    }

    void emitX(int xo, int rt, RegisterID ra, RegisterID rb)
    {
        emitInst((31 << ARITH_OP_SH_OP1) | (rt << ARITH_OP_SH_RD) | (ra << ARITH_OP_SH_RA) | (rb << ARITH_OP_SH_RB) | (xo << ARITH_OP_SH_OP2));
    }

    void emitXO(int xo, RegisterID rd, RegisterID ra, RegisterID rb, bool oe, bool flags)
    {
        emitInst((31 << ARITH_OP_SH_OP1) | (rd << ARITH_OP_SH_RD) | (ra << ARITH_OP_SH_RA) | (rb << ARITH_OP_SH_RB) | (oe << ARITH_OP_SH_OE) | (xo << ARITH_OP_SH_OP2) | flags);
    }

    // X-form logic ops put the destination in RA and the source in RS.
    void emitLogic(int xo, RegisterID ra, RegisterID rs, RegisterID rb, bool flags)
    {
        emitInst((31 << LOGIC_OP_SH_OP1) | (xo << LOGIC_OP_SH_OP2) | (ra << LOGIC_OP_SH_RA) | (rs << LOGIC_OP_SH_RS) | (rb << LOGIC_OP_SH_RB) | flags);
    }

    void emitCrLogic(int xo, int d, int a, int b)
    {
        emitInst((19 << LOGIC_OP_SH_OP1) | (xo << LOGIC_OP_SH_OP2) | ((d & 0x1f) << LOGIC_OP_SH_RS) | ((a & 0x1f) << LOGIC_OP_SH_RA) | ((b & 0x1f) << LOGIC_OP_SH_RB));
    }

    void emitFloatX(int xo, FPRegisterID ft, FPRegisterID fb, bool flags = false)
    {
        emitInst((63 << FLOAT_OP_SH_OP1) | (ft << FLOAT_OP_SH_RD) | (fb << FLOAT_OP_SH_RB) | (xo << FLOAT_OP_SH_OP2) | flags);
    }

    void emitFloatA(int op, int xo, FPRegisterID fd, FPRegisterID fa, FPRegisterID fb, FPRegisterID fc)
    {
        emitInst((op << FLOAT_OP_SH_OP1) | (fd << FLOAT_OP_SH_RD) | (fa << FLOAT_OP_SH_RA) | (fb << FLOAT_OP_SH_RB) | (fc << FLOAT_OP_SH_RC) | (xo << FLOAT_OP_SH_OP2));
    }

    static bool fitsBranch16(intptr_t diff) { return diff >= -32768 && diff <= 32767; }
    static bool fitsBranch26(intptr_t diff) { return diff >= -0x2000000 && diff <= 0x1ffffff; }

    // lis r0, hi; ori r0, r0, lo; mt(spr) r0; b(spr)[l]
    static void farJumpWords(PPCWord* words, intptr_t to, int spr, bool link)
    {
        ASSERT(static_cast<uint64_t>(static_cast<uintptr_t>(to)) <= 0xffffffffu);
        uint32_t target = static_cast<uint32_t>(to);
        words[0] = (15 << ARITH_OP_SH_OP1) | (target >> 16);
        words[1] = (24 << LOGIC_OP_SH_OP1) | (target & 0xffff);
        words[2] = (31 << MOVSPR_OP_SH_OP1) | (spr << MOVSPR_OP_SH_SPR) | (467 << MOVSPR_OP_SH_OP2);
        words[3] = (19 << BRANCH_OP_SH_OP1) | ((spr == SPR_CTR ? 528 : 16) << BRANCH_OP_SH_OP2) | (20 << BRANCH_OP_SH_BO) | (link ? 1 : 0);
    }

    /*
        A jump block:
          beq cr, target        // or 'bt' (bc 20, 0) for an unconditional jump
          nop
          nop
          nop
          nop
        1:

        links to the first shape that reaches, and a block that has grown never shrinks:
          beq cr, target                                        LinkBranch, +-32 KB
          b 1f
          nop
          nop
          nop

          bne cr, 1f
          b target                                              LinkBranchOverB, +-32 MB
          nop
          nop
          nop

          bne cr, 1f
          lis r0, target >> 16
          ori r0, r0, target & 0xffff
          mtctr r0
          bctr                                                  LinkBranchOverCTR, anywhere
        1:

        A 'bt' has no inverted form, so in the long shapes it becomes a nop. The last shape
        clobbers r0 and ctr. The b in the near shape skips the padding, which the 750 folds
        away in fetch, so a branch that falls through runs two words instead of five.

        A jump that compacts at link time (see link) keeps only the words its shape needs:
          beq cr, target                                        LinkBranch, +-32 KB
          b target                                              LinkBranch unconditional, +-32 MB

          bne cr, 1f
          b target                                              LinkBranchOverB, +-32 MB
        1:
    */
    static constexpr PPCWord PPC_SKIP_BLOCK = 0x48000000 | (4 * sizeof(PPCWord));

    // A block that still has only its first word linked: the padding as jumpBlock wrote it or as
    // the near shape leaves it.
    static bool isSingleBranch(const PPCWord* block)
    {
        return block[1] == PPC_NOP || block[1] == PPC_SKIP_BLOCK;
    }

    static bool isBranchAlways(PPCWord insn)
    {
        return (insn & 0xffff0000) == ((16 << BRANCH_OP_SH_OP1) | (BO_ALWAYS << BRANCH_OP_SH_BO));
    }

    static JumpLinkType linkTypeFor(const PPCWord* block, intptr_t blockAddress, intptr_t to)
    {
        intptr_t diff = to - blockAddress;
        if (isSingleBranch(block) && fitsBranch16(diff))
            return LinkBranch;
        if (block[2] == PPC_NOP && fitsBranch26(diff - static_cast<intptr_t>(sizeof(PPCWord))))
            return LinkBranchOverB;
        return LinkBranchOverCTR;
    }

    template<MachineCodeCopyMode copy>
    static unsigned writeJumpBlock(PPCWord* block, void* to)
    {
        intptr_t blockAddress = reinterpret_cast<intptr_t>(block);
        JumpLinkType linkType = linkTypeFor(block, blockAddress, reinterpret_cast<intptr_t>(to));
        return writeJumpBlock<copy>(linkType, block, blockAddress, reinterpret_cast<intptr_t>(to));
    }

    // Returns how many bytes from the start of the block it wrote.
    template<MachineCodeCopyMode copy>
    static unsigned writeJumpBlock(JumpLinkType linkType, PPCWord* block, intptr_t blockAddress, intptr_t to)
    {
        ASSERT((block[0] & 0xfc000000) == 0x40000000 || block[0] == PPC_NOP);
        PPCWord words[5];
        memcpy(words, block, sizeof(words));
        intptr_t diff = to - blockAddress;

        if (linkType == LinkBranch) {
            words[0] = (words[0] & 0xffff0003) | (diff & 0xfffc);
            words[1] = PPC_SKIP_BLOCK;
            machineCodeCopy<copy>(block, words, 2 * sizeof(PPCWord));
            return 2 * sizeof(PPCWord);
        }

        // Still a single branch: invert it to hop over the block.
        if (isSingleBranch(words)) {
            if (isBranchAlways(words[0]))
                words[0] = PPC_NOP;
            else
                words[0] = ((words[0] & 0xffff0003) ^ (8 << BRANCH_OP_SH_BO)) | (5 * sizeof(PPCWord));
        }

        if (linkType == LinkBranchOverB) {
            words[1] = 0x48000000 | ((diff - sizeof(PPCWord)) & 0x03fffffc);
            machineCodeCopy<copy>(block, words, 2 * sizeof(PPCWord));
            return 2 * sizeof(PPCWord);
        }

        RELEASE_ASSERT(linkType == LinkBranchOverCTR);
        farJumpWords(words + 1, to, SPR_CTR, false);
        machineCodeCopy<copy>(block, words, sizeof(words));
        return sizeof(words);
    }

    // Writes a compacted jump over the first word or two of its block. The block's first word is
    // the bc jumpBlock wrote, which says whether the jump is conditional.
    template<MachineCodeCopyMode copy>
    static void writeCompactJump(JumpLinkType linkType, PPCWord* start, intptr_t startAddress, intptr_t to)
    {
        PPCWord words[2];
        words[0] = start[0];
        ASSERT((words[0] & 0xfc000000) == 0x40000000);
        intptr_t diff = to - startAddress;

        if (linkType == LinkBranch) {
            if (isBranchAlways(words[0])) {
                RELEASE_ASSERT(fitsBranch26(diff));
                words[0] = 0x48000000 | (diff & 0x03fffffc);
            } else {
                RELEASE_ASSERT(fitsBranch16(diff));
                words[0] = (words[0] & 0xffff0003) | (diff & 0xfffc);
            }
            machineCodeCopy<copy>(start, words, sizeof(PPCWord));
            return;
        }

        RELEASE_ASSERT(linkType == LinkBranchOverB && !isBranchAlways(words[0]));
        RELEASE_ASSERT(fitsBranch26(diff - static_cast<intptr_t>(sizeof(PPCWord))));
        words[0] = ((words[0] & 0xffff0003) ^ (8 << BRANCH_OP_SH_BO)) | (2 * sizeof(PPCWord));
        words[1] = 0x48000000 | ((diff - sizeof(PPCWord)) & 0x03fffffc);
        machineCodeCopy<copy>(start, words, sizeof(words));
    }

    /*
        A call block:
          nop
          nop
          nop
          bl target
        becomes, when the target is out of bl's reach:
          lis r0, target >> 16
          ori r0, r0, target & 0xffff
          mtlr r0
          blrl
        and a call already in that shape only gets its lis/ori rewritten.
    */
    template<MachineCodeCopyMode copy>
    static void writeCallBlock(PPCWord* block, intptr_t blockAddress, intptr_t to)
    {
        PPCWord words[4];
        memcpy(words, block, sizeof(words));
        if ((words[3] & 0xfc000000) == 0x48000000) {
            intptr_t diff = to - (blockAddress + 3 * static_cast<intptr_t>(sizeof(PPCWord)));
            if (fitsBranch26(diff)) {
                words[3] = (words[3] & 0xfc000003) | (diff & 0x03fffffc);
                machineCodeCopy<copy>(block + 3, words + 3, sizeof(PPCWord));
                return;
            }
            farJumpWords(words, to, SPR_LR, true);
            machineCodeCopy<copy>(block, words, sizeof(words));
            return;
        }
        ASSERT(words[3] == 0x4e800021); // blrl
        setInt32<copy>(block, static_cast<int32_t>(to));
    }

    template<MachineCodeCopyMode copy>
    static void setInt32(PPCWord* where, int32_t value)
    {
        ASSERT((where[0] & 0xfc000000) == 0x3c000000); // lis
        ASSERT((where[1] & 0xfc000000) == 0x60000000); // ori
        PPCWord words[2];
        words[0] = (where[0] & 0xffff0000) | ((static_cast<uint32_t>(value) >> 16) & 0xffff);
        words[1] = (where[1] & 0xffff0000) | (static_cast<uint32_t>(value) & 0xffff);
        machineCodeCopy<copy>(where, words, sizeof(words));
    }

    template<MachineCodeCopyMode copy>
    static void setPointer(PPCWord* where, void* value)
    {
        ASSERT(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(value)) <= 0xffffffffu);
        setInt32<copy>(where, static_cast<int32_t>(reinterpret_cast<uintptr_t>(value)));
    }

    AssemblerBuffer m_buffer;
    Vector<LinkRecord, 0, UnsafeVectorOverflow> m_jumpsToLink;
    int m_indexOfLastWatchpoint;
    int m_indexOfTailOfLastWatchpoint;
};

} // namespace JSC

#endif // ENABLE(ASSEMBLER) && CPU(PPC)
