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

// Grown from Nintendo's MacroAssemblerPPC.h in the Wii U 5.5.2 open source drop
// (WebKit_WiiU4.3/webkit/JavaScriptCore/assembler), reshaped for the JavaScriptCore 2.50 macro
// assembler API.
//
// Has what YarrJIT and the 32-bit baseline JIT use. The rest of what 2.50's MacroAssembler.h
// needs to compile is a stub that logs its name and crashes if it's ever called.
//
// Scratch registers: r0 holds immediates and far jump targets and is never a base (r0 in the
// base field of a D-form or indexed access reads as zero), r11 holds addresses, r12 loaded
// data, f0 floating point temporaries, and f12 and f13 too in the rounding ops. Compares only use cr0. Loads and stores are big-endian, so load16 and load32 put the
// byte at the lowest address in the high bits, the other way round from the little-endian
// targets YarrJIT's character packing was written for.

#pragma once

#include <wtf/Platform.h>

#if ENABLE(ASSEMBLER) && CPU(PPC)

#include "AbstractMacroAssembler.h"
#include "PPCAssembler.h"
#include <atomic>
#include <cstdlib>
#include <cstring>

// coreinit's own header would bring wut's BOOL, TRUE and FALSE into every file that includes this.
#if OS(WIIU)
extern "C" void OSReport(const char* format, ...);
#endif

namespace JSC {

using Assembler = TARGET_ASSEMBLER;

class MacroAssemblerPPC : public AbstractMacroAssembler<Assembler> {
public:
    static constexpr size_t nearJumpRange = 32 * MB;
    static constexpr unsigned numGPRs = 32;
    static constexpr unsigned numFPRs = 32;

    static constexpr RegisterID immTempRegister = PPCRegisters::r0;
    static constexpr RegisterID addressTempRegister = PPCRegisters::r11;
    static constexpr RegisterID dataTempRegister = PPCRegisters::r12;
    static constexpr FPRegisterID fpTempRegister = PPCRegisters::f0;

    static constexpr RegisterID stackPointerRegister = PPCRegisters::sp;
    static constexpr RegisterID framePointerRegister = PPCRegisters::r31;

    static constexpr RegisterID s_scratchRegister = addressTempRegister;
    RegisterID scratchRegister()
    {
        RELEASE_ASSERT(m_allowScratchRegister);
        return s_scratchRegister;
    }

    MacroAssemblerPPC() = default;

    typedef PPCAssembler::LinkRecord LinkRecord;
    typedef PPCAssembler::JumpType JumpType;
    typedef PPCAssembler::JumpLinkType JumpLinkType;
    typedef PPCAssembler::Condition Condition;

    Vector<LinkRecord, 0, UnsafeVectorOverflow>& jumpsToLink() { return m_assembler.jumpsToLink(); }
    static bool canCompact(JumpType jumpType) { return PPCAssembler::canCompact(jumpType); }
    static JumpLinkType computeJumpType(LinkRecord& record, const uint8_t* from, const uint8_t* to) { return PPCAssembler::computeJumpType(record, from, to); }
    static int jumpSizeDelta(JumpType jumpType, JumpLinkType jumpLinkType) { return PPCAssembler::jumpSizeDelta(jumpType, jumpLinkType); }
    template<MachineCodeCopyMode copy>
    ALWAYS_INLINE static void link(LinkRecord& record, uint8_t* from, const uint8_t* fromInstruction, uint8_t* to) { PPCAssembler::link<copy>(record, from, fromInstruction, to); }

    static bool isCompactPtrAlignedAddressOffset(ptrdiff_t value) { return isInt16(value); }

    enum RelationalCondition {
        Equal,
        NotEqual,
        Above,
        AboveOrEqual,
        Below,
        BelowOrEqual,
        GreaterThan,
        GreaterThanOrEqual,
        LessThan,
        LessThanOrEqual
    };

    enum ResultCondition {
        Carry,
        Overflow,
        Signed,
        PositiveOrZero,
        Zero,
        NonZero
    };

    enum DoubleCondition {
        DoubleEqualAndOrdered,
        DoubleNotEqualAndOrdered,
        DoubleGreaterThanAndOrdered,
        DoubleGreaterThanOrEqualAndOrdered,
        DoubleLessThanAndOrdered,
        DoubleLessThanOrEqualAndOrdered,
        DoubleEqualOrUnordered,
        DoubleNotEqualOrUnordered,
        DoubleGreaterThanOrUnordered,
        DoubleGreaterThanOrEqualOrUnordered,
        DoubleLessThanOrUnordered,
        DoubleLessThanOrEqualOrUnordered
    };

    static RelationalCondition invert(RelationalCondition cond)
    {
        switch (cond) {
        case Equal:
            return NotEqual;
        case NotEqual:
            return Equal;
        case Above:
            return BelowOrEqual;
        case AboveOrEqual:
            return Below;
        case Below:
            return AboveOrEqual;
        case BelowOrEqual:
            return Above;
        case GreaterThan:
            return LessThanOrEqual;
        case GreaterThanOrEqual:
            return LessThan;
        case LessThan:
            return GreaterThanOrEqual;
        case LessThanOrEqual:
            return GreaterThan;
        }
        RELEASE_ASSERT_NOT_REACHED();
        return Equal;
    }

    static ResultCondition invert(ResultCondition cond)
    {
        switch (cond) {
        case Zero:
            return NonZero;
        case NonZero:
            return Zero;
        case Signed:
            return PositiveOrZero;
        case PositiveOrZero:
            return Signed;
        default:
            RELEASE_ASSERT_NOT_REACHED();
            return Zero;
        }
    }

    static bool supportsFloatingPoint() { return true; }
    static bool supportsFloatingPointTruncate() { return true; }
    static bool supportsFloatingPointSqrt() { return false; }
    static bool supportsFloatingPointAbs() { return true; }
    // WEBKIT_JIT_ROUNDING in env.txt: 1 lets the DFG inline Math.floor, ceil, trunc and round with
    // roundToIntegral below, unset or anything else sends them to the C library. Read once, on the
    // first compile that asks.
    static bool supportsFloatingPointRounding()
    {
        int8_t s = roundingSwitch().load(std::memory_order_relaxed);
        return s < 0 ? readRoundingSwitch() : s;
    }
    static bool supportsCountPopulation() { return false; }
    static bool supportsFloatingPointToInt32() { return false; }

    // Integer arithmetic.

    void add32(RegisterID src, RegisterID dest)
    {
        m_assembler.add(dest, dest, src);
    }

    void add32(RegisterID left, RegisterID right, RegisterID dest)
    {
        m_assembler.add(dest, left, right);
    }

    void add32(TrustedImm32 imm, RegisterID dest)
    {
        add32(imm, dest, dest);
    }

    void add32(TrustedImm32 imm, RegisterID src, RegisterID dest)
    {
        if (!imm.m_value) {
            move(src, dest);
            return;
        }
        if (isInt16(imm.m_value) && src != PPCRegisters::r0) {
            m_assembler.addi(dest, src, imm.m_value);
            return;
        }
        move(imm, immTempRegister);
        m_assembler.add(dest, src, immTempRegister);
    }

    void add32(RegisterID src, TrustedImm32 imm, RegisterID dest)
    {
        add32(imm, src, dest);
    }

    void add32(Address src, RegisterID dest)
    {
        load32(src, dataTempRegister);
        add32(dataTempRegister, dest);
    }

    void add32(TrustedImm32 imm, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.lwz(dataTempRegister, slot.base, slot.offset);
        add32(imm, dataTempRegister);
        m_assembler.stw(dataTempRegister, slot.base, slot.offset);
    }

    void sub32(RegisterID src, RegisterID dest)
    {
        m_assembler.subf(dest, src, dest);
    }

    void sub32(RegisterID left, RegisterID right, RegisterID dest)
    {
        m_assembler.subf(dest, right, left);
    }

    void sub32(TrustedImm32 imm, RegisterID dest)
    {
        sub32(dest, imm, dest);
    }

    void sub32(RegisterID left, TrustedImm32 right, RegisterID dest)
    {
        if (right.m_value != INT32_MIN) {
            add32(TrustedImm32(-right.m_value), left, dest);
            return;
        }
        move(right, immTempRegister);
        m_assembler.subf(dest, immTempRegister, left);
    }

    void sub32(Address src, RegisterID dest)
    {
        load32(src, dataTempRegister);
        sub32(dataTempRegister, dest);
    }

    void sub32(TrustedImm32 imm, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.lwz(dataTempRegister, slot.base, slot.offset);
        sub32(imm, dataTempRegister);
        m_assembler.stw(dataTempRegister, slot.base, slot.offset);
    }

    void add32(TrustedImm32 imm, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lwz(dataTempRegister, addressTempRegister, 0);
        add32(imm, dataTempRegister);
        m_assembler.stw(dataTempRegister, addressTempRegister, 0);
    }

    void add32(AbsoluteAddress address, RegisterID dest)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lwz(dataTempRegister, addressTempRegister, 0);
        add32(dataTempRegister, dest);
    }

    void sub32(TrustedImm32 imm, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lwz(dataTempRegister, addressTempRegister, 0);
        sub32(imm, dataTempRegister);
        m_assembler.stw(dataTempRegister, addressTempRegister, 0);
    }

    void and32(RegisterID src, RegisterID dest)
    {
        m_assembler.andInsn(dest, dest, src);
    }

    void and32(RegisterID op1, RegisterID op2, RegisterID dest)
    {
        m_assembler.andInsn(dest, op1, op2);
    }

    void and32(TrustedImm32 imm, RegisterID dest)
    {
        and32(imm, dest, dest);
    }

    void and32(TrustedImm32 imm, RegisterID src, RegisterID dest)
    {
        uint32_t mask = static_cast<uint32_t>(imm.m_value);
        if (mask == 0xffffffffu) {
            move(src, dest);
            return;
        }
        if (!(mask & 0xffff0000u)) {
            m_assembler.andi(dest, src, mask);
            return;
        }
        if (!(mask & 0xffffu)) {
            m_assembler.andis(dest, src, mask >> 16);
            return;
        }
        int mb;
        int me;
        if (isRotatedMask(mask, mb, me)) {
            m_assembler.rlwinm(dest, src, 0, mb, me);
            return;
        }
        move(imm, immTempRegister);
        m_assembler.andInsn(dest, src, immTempRegister);
    }

    void and32(Address src, RegisterID dest)
    {
        load32(src, dataTempRegister);
        and32(dataTempRegister, dest);
    }

    void or32(RegisterID src, RegisterID dest)
    {
        m_assembler.orInsn(dest, dest, src);
    }

    void or32(RegisterID op1, RegisterID op2, RegisterID dest)
    {
        m_assembler.orInsn(dest, op1, op2);
    }

    void or32(TrustedImm32 imm, RegisterID dest)
    {
        or32(imm, dest, dest);
    }

    void or32(TrustedImm32 imm, RegisterID src, RegisterID dest)
    {
        uint32_t bits = static_cast<uint32_t>(imm.m_value);
        if (!bits) {
            move(src, dest);
            return;
        }
        RegisterID from = src;
        if (bits >> 16) {
            m_assembler.oris(dest, from, bits >> 16);
            from = dest;
        }
        if (bits & 0xffff)
            m_assembler.ori(dest, from, bits & 0xffff);
    }

    void or32(RegisterID src, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lwz(dataTempRegister, addressTempRegister, 0);
        or32(src, dataTempRegister);
        m_assembler.stw(dataTempRegister, addressTempRegister, 0);
    }

    void or32(TrustedImm32 imm, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lwz(dataTempRegister, addressTempRegister, 0);
        or32(imm, dataTempRegister);
        m_assembler.stw(dataTempRegister, addressTempRegister, 0);
    }

    void or32(TrustedImm32 imm, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.lwz(dataTempRegister, slot.base, slot.offset);
        or32(imm, dataTempRegister);
        m_assembler.stw(dataTempRegister, slot.base, slot.offset);
    }

    void xor32(RegisterID src, RegisterID dest)
    {
        m_assembler.xorInsn(dest, dest, src);
    }

    void xor32(RegisterID op1, RegisterID op2, RegisterID dest)
    {
        m_assembler.xorInsn(dest, op1, op2);
    }

    void xor32(TrustedImm32 imm, RegisterID dest)
    {
        xor32(imm, dest, dest);
    }

    // xoris and xori flip each half on its own, so any constant takes at most two.
    void xor32(TrustedImm32 imm, RegisterID src, RegisterID dest)
    {
        uint32_t bits = static_cast<uint32_t>(imm.m_value);
        if (bits == 0xffffffff) {
            m_assembler.nor(dest, src, src);
            return;
        }
        if (!bits) {
            move(src, dest);
            return;
        }
        RegisterID from = src;
        if (bits >> 16) {
            m_assembler.xoris(dest, from, bits >> 16);
            from = dest;
        }
        if (bits & 0xffff)
            m_assembler.xori(dest, from, bits & 0xffff);
    }

    void xor32(Address src, RegisterID dest)
    {
        load32(src, dataTempRegister);
        xor32(dataTempRegister, dest);
    }

    // Register shift amounts count mod 32, as in JavaScript. slw and srw read six bits.
    void lshift32(RegisterID src, RegisterID shiftAmount, RegisterID dest)
    {
        m_assembler.andi(immTempRegister, shiftAmount, 0x1f);
        m_assembler.slw(dest, src, immTempRegister);
    }

    void lshift32(RegisterID shiftAmount, RegisterID dest)
    {
        lshift32(dest, shiftAmount, dest);
    }

    void lshift32(RegisterID src, TrustedImm32 imm, RegisterID dest)
    {
        int shift = imm.m_value & 0x1f;
        if (!shift) {
            move(src, dest);
            return;
        }
        m_assembler.slwi(dest, src, shift);
    }

    void lshift32(TrustedImm32 imm, RegisterID dest)
    {
        lshift32(dest, imm, dest);
    }

    // The constant shifted by a register: dest = imm << (shiftAmount & 31).
    void lshift32(TrustedImm32 imm, RegisterID shiftAmount, RegisterID dest)
    {
        m_assembler.andi(immTempRegister, shiftAmount, 0x1f);
        move(imm, dataTempRegister);
        m_assembler.slw(dest, dataTempRegister, immTempRegister);
    }

    void urshift32(RegisterID src, RegisterID shiftAmount, RegisterID dest)
    {
        m_assembler.andi(immTempRegister, shiftAmount, 0x1f);
        m_assembler.srw(dest, src, immTempRegister);
    }

    void urshift32(RegisterID shiftAmount, RegisterID dest)
    {
        urshift32(dest, shiftAmount, dest);
    }

    void urshift32(RegisterID src, TrustedImm32 imm, RegisterID dest)
    {
        int shift = imm.m_value & 0x1f;
        if (!shift) {
            move(src, dest);
            return;
        }
        m_assembler.srwi(dest, src, shift);
    }

    void urshift32(TrustedImm32 imm, RegisterID dest)
    {
        urshift32(dest, imm, dest);
    }

    // dest = imm >> (shiftAmount & 31), unsigned.
    void urshift32(TrustedImm32 imm, RegisterID shiftAmount, RegisterID dest)
    {
        m_assembler.andi(immTempRegister, shiftAmount, 0x1f);
        move(imm, dataTempRegister);
        m_assembler.srw(dest, dataTempRegister, immTempRegister);
    }

    void getEffectiveAddress(BaseIndex address, RegisterID dest)
    {
        ASSERT(address.base != PPCRegisters::r0);
        if (address.scale == TimesOne)
            m_assembler.add(dest, address.base, address.index);
        else {
            m_assembler.slwi(addressTempRegister, address.index, address.scale);
            m_assembler.add(dest, address.base, addressTempRegister);
        }
        add32(TrustedImm32(address.offset), dest);
    }

    // Loads and stores.

    void load8(Address address, RegisterID dest)
    {
        Address slot = materializeAddress(address);
        m_assembler.lbz(dest, slot.base, slot.offset);
    }

    void load8(BaseIndex address, RegisterID dest)
    {
        if (!address.offset) {
            m_assembler.lbzx(dest, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.lbz(dest, slot.base, slot.offset);
    }

    void load8(const void* address, RegisterID dest)
    {
        move(TrustedImmPtr(address), addressTempRegister);
        m_assembler.lbz(dest, addressTempRegister, 0);
    }

    void load16(Address address, RegisterID dest)
    {
        Address slot = materializeAddress(address);
        m_assembler.lhz(dest, slot.base, slot.offset);
    }

    void load16(BaseIndex address, RegisterID dest)
    {
        if (!address.offset) {
            m_assembler.lhzx(dest, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.lhz(dest, slot.base, slot.offset);
    }

    void load16(const void* address, RegisterID dest)
    {
        move(TrustedImmPtr(address), addressTempRegister);
        m_assembler.lhz(dest, addressTempRegister, 0);
    }

    // The 750 does unaligned integer loads in hardware, so these are the plain loads.
    void load16Unaligned(Address address, RegisterID dest)
    {
        load16(address, dest);
    }

    void load16Unaligned(BaseIndex address, RegisterID dest)
    {
        load16(address, dest);
    }

    void load32WithUnalignedHalfWords(BaseIndex address, RegisterID dest)
    {
        load32(address, dest);
    }

    void load32(Address address, RegisterID dest)
    {
        Address slot = materializeAddress(address);
        m_assembler.lwz(dest, slot.base, slot.offset);
    }

    void load32(BaseIndex address, RegisterID dest)
    {
        if (!address.offset) {
            m_assembler.lwzx(dest, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.lwz(dest, slot.base, slot.offset);
    }

    void load32(const void* address, RegisterID dest)
    {
        move(TrustedImmPtr(address), addressTempRegister);
        m_assembler.lwz(dest, addressTempRegister, 0);
    }

    void loadPair32(RegisterID src, RegisterID dest1, RegisterID dest2)
    {
        loadPair32(src, TrustedImm32(0), dest1, dest2);
    }

    // dest1 gets the word at the lower address.
    void loadPair32(RegisterID src, TrustedImm32 offset, RegisterID dest1, RegisterID dest2)
    {
        ASSERT(dest1 != dest2);
        Address slot = materializeAddress(Address(src, offset.m_value), sizeof(uint32_t));
        if (slot.base == dest1) {
            m_assembler.lwz(dest2, slot.base, slot.offset + 4);
            m_assembler.lwz(dest1, slot.base, slot.offset);
        } else {
            m_assembler.lwz(dest1, slot.base, slot.offset);
            m_assembler.lwz(dest2, slot.base, slot.offset + 4);
        }
    }

    void loadPair32(Address address, RegisterID dest1, RegisterID dest2)
    {
        loadPair32(address.base, TrustedImm32(address.offset), dest1, dest2);
    }

    void loadPair32(BaseIndex address, RegisterID dest1, RegisterID dest2)
    {
        getEffectiveAddress(address, addressTempRegister);
        loadPair32(addressTempRegister, dest1, dest2);
    }

    void store8(RegisterID src, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.stb(src, slot.base, slot.offset);
    }

    void store16(RegisterID src, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.sth(src, slot.base, slot.offset);
    }

    void store32(RegisterID src, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.stw(src, slot.base, slot.offset);
    }

    void store32(RegisterID src, BaseIndex address)
    {
        if (!address.offset) {
            m_assembler.stwx(src, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.stw(src, slot.base, slot.offset);
    }

    void store32(TrustedImm32 imm, Address address)
    {
        move(imm, dataTempRegister);
        store32(dataTempRegister, address);
    }

    void store32(TrustedImm32 imm, BaseIndex address)
    {
        move(imm, dataTempRegister);
        store32(dataTempRegister, address);
    }

    void store32(RegisterID src, const void* address)
    {
        move(TrustedImmPtr(address), addressTempRegister);
        m_assembler.stw(src, addressTempRegister, 0);
    }

    void store32(TrustedImm32 imm, const void* address)
    {
        move(imm, dataTempRegister);
        store32(dataTempRegister, address);
    }

    // src1 goes to the lower address.
    void storePair32(RegisterID src1, RegisterID src2, RegisterID dest)
    {
        storePair32(src1, src2, dest, TrustedImm32(0));
    }

    void storePair32(RegisterID src1, RegisterID src2, RegisterID dest, TrustedImm32 offset)
    {
        Address slot = materializeAddress(Address(dest, offset.m_value), sizeof(uint32_t));
        m_assembler.stw(src1, slot.base, slot.offset);
        m_assembler.stw(src2, slot.base, slot.offset + 4);
    }

    void storePair32(RegisterID src1, RegisterID src2, Address address)
    {
        storePair32(src1, src2, address.base, TrustedImm32(address.offset));
    }

    void storePair32(RegisterID src1, RegisterID src2, BaseIndex address)
    {
        getEffectiveAddress(address, addressTempRegister);
        storePair32(src1, src2, addressTempRegister);
    }

    // Stack. push and pop move r1 by four and don't keep the back chain, so they're only for
    // short spills between calls. A frame that calls out is made with pushStackFrame or
    // setStackPointerWithBackChain.

    void push(RegisterID src)
    {
        m_assembler.stwu(src, stackPointerRegister, -4);
    }

    void pop(RegisterID dest)
    {
        m_assembler.lwz(dest, stackPointerRegister, 0);
        m_assembler.addi(stackPointerRegister, stackPointerRegister, 4);
    }

    void push(TrustedImm32 imm)
    {
        move(imm, dataTempRegister);
        push(dataTempRegister);
    }

    void push(Address address)
    {
        load32(address, dataTempRegister);
        push(dataTempRegister);
    }

    // src1 ends up at the lower address, as with ARM64's stp.
    void pushPair(RegisterID src1, RegisterID src2)
    {
        m_assembler.stwu(src1, stackPointerRegister, -8);
        m_assembler.stw(src2, stackPointerRegister, 4);
    }

    void popPair(RegisterID dest1, RegisterID dest2)
    {
        m_assembler.lwz(dest1, stackPointerRegister, 0);
        m_assembler.lwz(dest2, stackPointerRegister, 4);
        m_assembler.addi(stackPointerRegister, stackPointerRegister, 8);
    }

    // stwu r1, -size(r1): allocates a frame and writes the back chain in one instruction.
    void pushStackFrame(TrustedImm32 size)
    {
        ASSERT(size.m_value > 0 && !(size.m_value & 15));
        if (isInt16(-size.m_value)) {
            m_assembler.stwu(stackPointerRegister, stackPointerRegister, -size.m_value);
            return;
        }
        move(TrustedImm32(-size.m_value), immTempRegister);
        m_assembler.stwux(stackPointerRegister, stackPointerRegister, immTempRegister);
    }

    // r1 = newStackPointer, with the old r1 stored at the new one: stwux does both at once.
    void setStackPointerWithBackChain(RegisterID newStackPointer)
    {
        m_assembler.subf(immTempRegister, stackPointerRegister, newStackPointer);
        m_assembler.stwux(stackPointerRegister, stackPointerRegister, immTempRegister);
    }

    // Undoes either of the two above through the back chain.
    void popStackFrame()
    {
        m_assembler.lwz(stackPointerRegister, stackPointerRegister, 0);
    }

    void preserveReturnAddressAfterCall(RegisterID dest)
    {
        m_assembler.mflr(dest);
    }

    void restoreReturnAddressBeforeReturn(RegisterID src)
    {
        m_assembler.mtlr(src);
    }

    // Moves.

    void move(TrustedImm32 imm, RegisterID dest)
    {
        moveImmediate(static_cast<uint32_t>(imm.m_value), dest);
    }

    void move(TrustedImmPtr imm, RegisterID dest)
    {
        ASSERT(static_cast<uint64_t>(imm.asIntptr()) <= 0xffffffffu || imm.asIntptr() >= INT32_MIN);
        moveImmediate(static_cast<uint32_t>(imm.asIntptr()), dest);
    }

    void move(RegisterID src, RegisterID dest)
    {
        if (src != dest)
            m_assembler.move(dest, src);
    }

    void swap(RegisterID reg1, RegisterID reg2)
    {
        move(reg1, dataTempRegister);
        move(reg2, reg1);
        move(dataTempRegister, reg2);
    }

    void signExtend32ToPtr(RegisterID src, RegisterID dest)
    {
        move(src, dest);
    }

    void zeroExtend32ToWord(RegisterID src, RegisterID dest)
    {
        move(src, dest);
    }

    // Compares and branches.

    Jump branch32(RelationalCondition cond, RegisterID left, RegisterID right)
    {
        if (isUnsignedCondition(cond))
            m_assembler.cmpl(PPCAssembler::CR0, left, right);
        else
            m_assembler.cmp(PPCAssembler::CR0, left, right);
        return makeBranch(cond);
    }

    Jump branch32(RelationalCondition cond, RegisterID left, TrustedImm32 right)
    {
        compareImmediate(cond, left, right);
        return makeBranch(cond);
    }

    Jump branch32(RelationalCondition cond, RegisterID left, Imm32 right)
    {
        return branch32(cond, left, right.asTrustedImm32());
    }

    Jump branch32(RelationalCondition cond, RegisterID left, Address right)
    {
        load32(right, dataTempRegister);
        return branch32(cond, left, dataTempRegister);
    }

    Jump branch32(RelationalCondition cond, Address left, RegisterID right)
    {
        load32(left, dataTempRegister);
        return branch32(cond, dataTempRegister, right);
    }

    Jump branch32(RelationalCondition cond, Address left, TrustedImm32 right)
    {
        load32(left, dataTempRegister);
        return branch32(cond, dataTempRegister, right);
    }

    Jump branch32(RelationalCondition cond, BaseIndex left, TrustedImm32 right)
    {
        load32(left, dataTempRegister);
        return branch32(cond, dataTempRegister, right);
    }

    Jump branch32(RelationalCondition cond, BaseIndex left, RegisterID right)
    {
        load32(left, dataTempRegister);
        return branch32(cond, dataTempRegister, right);
    }

    Jump branchPtr(RelationalCondition cond, BaseIndex left, RegisterID right)
    {
        return branch32(cond, left, right);
    }

    Jump branch32(RelationalCondition cond, AbsoluteAddress left, RegisterID right)
    {
        load32(left.m_ptr, dataTempRegister);
        return branch32(cond, dataTempRegister, right);
    }

    Jump branch32(RelationalCondition cond, AbsoluteAddress left, TrustedImm32 right)
    {
        load32(left.m_ptr, dataTempRegister);
        return branch32(cond, dataTempRegister, right);
    }

    Jump branchTest32(ResultCondition cond, RegisterID reg, RegisterID mask)
    {
        ASSERT(isTestCondition(cond));
        setTestFlags(reg, mask);
        return makeBranch(cond);
    }

    Jump branchTest32(ResultCondition cond, RegisterID reg, TrustedImm32 mask = TrustedImm32(-1))
    {
        ASSERT(isTestCondition(cond));
        setTestFlags(reg, mask);
        return makeBranch(cond);
    }

    Jump branchTest32(ResultCondition cond, Address address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load32(address, dataTempRegister);
        return branchTest32(cond, dataTempRegister, mask);
    }

    Jump branchTest32(ResultCondition cond, BaseIndex address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load32(address, dataTempRegister);
        return branchTest32(cond, dataTempRegister, mask);
    }

    Jump branchTest32(ResultCondition cond, AbsoluteAddress address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load32(address.m_ptr, dataTempRegister);
        return branchTest32(cond, dataTempRegister, mask);
    }

    // Signed and PositiveOrZero test the byte as signed, the others only the mask's low 8 bits.
    Jump branchTest8(ResultCondition cond, Address address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load8(address, dataTempRegister);
        return branchTest8OnRegister(cond, mask);
    }

    Jump branchTest8(ResultCondition cond, BaseIndex address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load8(address, dataTempRegister);
        return branchTest8OnRegister(cond, mask);
    }

    Jump branchTest8(ResultCondition cond, AbsoluteAddress address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load8(address.m_ptr, dataTempRegister);
        return branchTest8OnRegister(cond, mask);
    }

    // Jumps.

    Jump jump()
    {
        return branchOn(PPCAssembler::ConditionAlways);
    }

    void farJump(RegisterID target, PtrTag)
    {
        m_assembler.mtctr(target);
        m_assembler.bctr();
    }

    void farJump(Address address, PtrTag)
    {
        Address slot = materializeAddress(address);
        m_assembler.lwz(immTempRegister, slot.base, slot.offset);
        m_assembler.mtctr(immTempRegister);
        m_assembler.bctr();
    }

    void farJump(TrustedImmPtr target, PtrTag)
    {
        move(target, immTempRegister);
        m_assembler.mtctr(immTempRegister);
        m_assembler.bctr();
    }

    void farJump(AbsoluteAddress address, PtrTag)
    {
        load32(address.m_ptr, immTempRegister);
        m_assembler.mtctr(immTempRegister);
        m_assembler.bctr();
    }

    ALWAYS_INLINE void farJump(RegisterID target, RegisterID) { farJump(target, NoPtrTag); }
    ALWAYS_INLINE void farJump(Address address, RegisterID) { farJump(address, NoPtrTag); }
    ALWAYS_INLINE void farJump(AbsoluteAddress address, RegisterID) { farJump(address, NoPtrTag); }

    // Calls. A near call is bl, grown to lis/ori/mtlr/blrl when the target is out of reach; a
    // linkable call always has the long shape, with the target in r0.

    Call nearCall()
    {
        invalidateAllTempRegisters();
        return Call(m_assembler.nearCallBlock(), Call::LinkableNear);
    }

    Call call(PtrTag)
    {
        invalidateAllTempRegisters();
        return Call(m_assembler.callBlock(), Call::Linkable);
    }

    Call call(RegisterID target, PtrTag)
    {
        invalidateAllTempRegisters();
        m_assembler.mtctr(target);
        m_assembler.bctrl();
        return Call(m_assembler.labelIgnoringWatchpoints(), Call::None);
    }

    ALWAYS_INLINE Call call(RegisterID) { return call(NoPtrTag); }
    ALWAYS_INLINE Call call(RegisterID target, RegisterID) { return call(target, NoPtrTag); }

    void ret()
    {
        m_assembler.blr();
    }

    void nop()
    {
        m_assembler.nop();
    }

    void breakpoint(uint8_t = 0)
    {
        m_assembler.bkpt();
    }

    // Patching. The patchable value is a lis/ori pair, and the DataLabel points at the lis.

    DataLabel32 moveWithPatch(TrustedImm32 imm, RegisterID dest)
    {
        padBeforePatch();
        DataLabel32 label(this);
        m_assembler.movePatchable(dest, static_cast<uint32_t>(imm.m_value));
        return label;
    }

    DataLabelPtr moveWithPatch(TrustedImmPtr imm, RegisterID dest)
    {
        padBeforePatch();
        DataLabelPtr label(this);
        m_assembler.movePatchable(dest, static_cast<uint32_t>(imm.asIntptr()));
        return label;
    }

    DataLabelPtr storePtrWithPatch(TrustedImmPtr initialValue, Address address)
    {
        DataLabelPtr label = moveWithPatch(initialValue, dataTempRegister);
        store32(dataTempRegister, address);
        return label;
    }

    DataLabelPtr storePtrWithPatch(Address address)
    {
        return storePtrWithPatch(TrustedImmPtr(nullptr), address);
    }

    template<PtrTag resultTag, PtrTag locationTag>
    static CodePtr<resultTag> readCallTarget(CodeLocationCall<locationTag> call)
    {
        return CodePtr<resultTag>(reinterpret_cast<void(*)()>(PPCAssembler::readCallTarget(call.dataLocation())));
    }

    template<PtrTag startTag, PtrTag destTag>
    static void replaceWithJump(CodeLocationLabel<startTag> instructionStart, CodeLocationLabel<destTag> destination)
    {
        PPCAssembler::replaceWithJump(instructionStart.dataLocation(), destination.dataLocation());
    }

    static ptrdiff_t maxJumpReplacementSize() { return PPCAssembler::maxJumpReplacementSize(); }
    static ptrdiff_t patchableJumpSize() { return PPCAssembler::patchableJumpSize(); }

    static bool canJumpReplacePatchableBranchPtrWithPatch() { return false; }
    static bool canJumpReplacePatchableBranch32WithPatch() { return false; }

    // More integer arithmetic.

    void add8(TrustedImm32 imm, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.lbz(dataTempRegister, slot.base, slot.offset);
        add32(TrustedImm32(static_cast<int8_t>(imm.m_value)), dataTempRegister);
        m_assembler.stb(dataTempRegister, slot.base, slot.offset);
    }

    void or8(TrustedImm32 imm, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lbz(dataTempRegister, addressTempRegister, 0);
        or32(TrustedImm32(imm.m_value & 0xff), dataTempRegister);
        m_assembler.stb(dataTempRegister, addressTempRegister, 0);
    }

    void or16(TrustedImm32 imm, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lhz(dataTempRegister, addressTempRegister, 0);
        or32(TrustedImm32(imm.m_value & 0xffff), dataTempRegister);
        m_assembler.sth(dataTempRegister, addressTempRegister, 0);
    }

    void or16(RegisterID mask, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lhz(dataTempRegister, addressTempRegister, 0);
        or32(mask, dataTempRegister);
        m_assembler.sth(dataTempRegister, addressTempRegister, 0);
    }

    void and16(Address src, RegisterID dest)
    {
        load16(src, dataTempRegister);
        and32(dataTempRegister, dest);
    }

    void not32(RegisterID srcDest)
    {
        m_assembler.nor(srcDest, srcDest, srcDest);
    }

    void not32(RegisterID src, RegisterID dest)
    {
        m_assembler.nor(dest, src, src);
    }

    void neg32(RegisterID srcDest)
    {
        m_assembler.neg(srcDest, srcDest);
    }

    void neg32(RegisterID src, RegisterID dest)
    {
        m_assembler.neg(dest, src);
    }

    void mul32(RegisterID src, RegisterID dest)
    {
        m_assembler.mullw(dest, dest, src);
    }

    void mul32(RegisterID left, RegisterID right, RegisterID dest)
    {
        m_assembler.mullw(dest, left, right);
    }

    void mul32(TrustedImm32 imm, RegisterID src, RegisterID dest)
    {
        if (isInt16(imm.m_value)) {
            m_assembler.mulli(dest, src, imm.m_value);
            return;
        }
        move(imm, immTempRegister);
        m_assembler.mullw(dest, src, immTempRegister);
    }

    // divw: dest = left / right, truncated toward zero. Undefined for a zero divisor and for
    // INT_MIN / -1, so callers rule both out.
    void div32(RegisterID left, RegisterID right, RegisterID dest)
    {
        m_assembler.divw(dest, left, right);
    }

    void countLeadingZeros32(RegisterID src, RegisterID dest)
    {
        m_assembler.cntlzw(dest, src);
    }

    void rshift32(RegisterID src, RegisterID shiftAmount, RegisterID dest)
    {
        m_assembler.andi(immTempRegister, shiftAmount, 0x1f);
        m_assembler.sraw(dest, src, immTempRegister);
    }

    void rshift32(RegisterID shiftAmount, RegisterID dest)
    {
        rshift32(dest, shiftAmount, dest);
    }

    void rshift32(RegisterID src, TrustedImm32 imm, RegisterID dest)
    {
        int shift = imm.m_value & 0x1f;
        if (!shift) {
            move(src, dest);
            return;
        }
        m_assembler.srawi(dest, src, shift);
    }

    void rshift32(TrustedImm32 imm, RegisterID dest)
    {
        rshift32(dest, imm, dest);
    }

    // dest = imm >> (shiftAmount & 31), signed.
    void rshift32(TrustedImm32 imm, RegisterID shiftAmount, RegisterID dest)
    {
        m_assembler.andi(immTempRegister, shiftAmount, 0x1f);
        move(imm, dataTempRegister);
        m_assembler.sraw(dest, dataTempRegister, immTempRegister);
    }

    void rotateRight32(RegisterID src, TrustedImm32 imm, RegisterID dest)
    {
        m_assembler.rlwinm(dest, src, (32 - (imm.m_value & 0x1f)) & 0x1f, 0, 31);
    }

    void rotateRight32(TrustedImm32 imm, RegisterID srcDest)
    {
        rotateRight32(srcDest, imm, srcDest);
    }

    // rlwnm reads the low five bits of 32 - shiftAmount, which is the left rotate that matches.
    void rotateRight32(RegisterID src, RegisterID shiftAmount, RegisterID dest)
    {
        m_assembler.subfic(immTempRegister, shiftAmount, 32);
        m_assembler.rlwnm(dest, src, immTempRegister, 0, 31);
    }

    // 64-bit counter in memory, high word first since the target is big-endian.
    void add64(TrustedImm32 imm, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        m_assembler.lwz(dataTempRegister, addressTempRegister, 4);
        move(imm, immTempRegister);
        m_assembler.addc(dataTempRegister, dataTempRegister, immTempRegister);
        m_assembler.stw(dataTempRegister, addressTempRegister, 4);
        m_assembler.lwz(dataTempRegister, addressTempRegister, 0);
        if (imm.m_value < 0)
            m_assembler.addme(dataTempRegister, dataTempRegister);
        else
            m_assembler.addze(dataTempRegister, dataTempRegister);
        m_assembler.stw(dataTempRegister, addressTempRegister, 0);
    }

    // More loads and stores.

    void load8SignedExtendTo32(Address address, RegisterID dest)
    {
        load8(address, dest);
        m_assembler.extsb(dest, dest);
    }

    void load8SignedExtendTo32(BaseIndex address, RegisterID dest)
    {
        load8(address, dest);
        m_assembler.extsb(dest, dest);
    }

    void load16SignedExtendTo32(Address address, RegisterID dest)
    {
        Address slot = materializeAddress(address);
        m_assembler.lha(dest, slot.base, slot.offset);
    }

    void load16SignedExtendTo32(BaseIndex address, RegisterID dest)
    {
        if (!address.offset) {
            m_assembler.lhax(dest, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.lha(dest, slot.base, slot.offset);
    }

    void loadPair32(AbsoluteAddress address, RegisterID dest1, RegisterID dest2)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        loadPair32(addressTempRegister, dest1, dest2);
    }

    void store8(TrustedImm32 imm, Address address)
    {
        move(TrustedImm32(static_cast<int8_t>(imm.m_value)), dataTempRegister);
        store8(dataTempRegister, address);
    }

    void store8(RegisterID src, BaseIndex address)
    {
        if (!address.offset) {
            m_assembler.stbx(src, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.stb(src, slot.base, slot.offset);
    }

    void store8(RegisterID src, const void* address)
    {
        move(TrustedImmPtr(address), addressTempRegister);
        m_assembler.stb(src, addressTempRegister, 0);
    }

    void store8(TrustedImm32 imm, const void* address)
    {
        move(TrustedImm32(static_cast<int8_t>(imm.m_value)), dataTempRegister);
        store8(dataTempRegister, address);
    }

    void store16(RegisterID src, BaseIndex address)
    {
        if (!address.offset) {
            m_assembler.sthx(src, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.sth(src, slot.base, slot.offset);
    }

    // Byte-reversed loads and stores, for typed array elements kept little-endian. lhbrx and
    // friends only have the X form, so an offset goes in r0 or the address gets added up in r11.
    // A source register can't be r0 or r11.
    void load16Reversed(Address address, RegisterID dest)
    {
        IndexedForm form = indexedForm(address);
        m_assembler.lhbrx(dest, form.base, form.index);
    }

    void load16Reversed(BaseIndex address, RegisterID dest)
    {
        IndexedForm form = indexedForm(address);
        m_assembler.lhbrx(dest, form.base, form.index);
    }

    void load16ReversedSignExtend(Address address, RegisterID dest)
    {
        load16Reversed(address, dest);
        m_assembler.extsh(dest, dest);
    }

    void load16ReversedSignExtend(BaseIndex address, RegisterID dest)
    {
        load16Reversed(address, dest);
        m_assembler.extsh(dest, dest);
    }

    void load32Reversed(Address address, RegisterID dest)
    {
        IndexedForm form = indexedForm(address);
        m_assembler.lwbrx(dest, form.base, form.index);
    }

    void load32Reversed(BaseIndex address, RegisterID dest)
    {
        IndexedForm form = indexedForm(address);
        m_assembler.lwbrx(dest, form.base, form.index);
    }

    void store16Reversed(RegisterID src, Address address)
    {
        ASSERT(src != immTempRegister && src != addressTempRegister);
        IndexedForm form = indexedForm(address);
        m_assembler.sthbrx(src, form.base, form.index);
    }

    void store16Reversed(RegisterID src, BaseIndex address)
    {
        ASSERT(src != immTempRegister && src != addressTempRegister);
        IndexedForm form = indexedForm(address);
        m_assembler.sthbrx(src, form.base, form.index);
    }

    void store32Reversed(RegisterID src, Address address)
    {
        ASSERT(src != immTempRegister && src != addressTempRegister);
        IndexedForm form = indexedForm(address);
        m_assembler.stwbrx(src, form.base, form.index);
    }

    void store32Reversed(RegisterID src, BaseIndex address)
    {
        ASSERT(src != immTempRegister && src != addressTempRegister);
        IndexedForm form = indexedForm(address);
        m_assembler.stwbrx(src, form.base, form.index);
    }

    // The float forms move the word through the conversion frame, as move32ToFloat does.
    void loadFloatReversed(Address address, FPRegisterID dest)
    {
        load32Reversed(address, dataTempRegister);
        move32ToFloat(dataTempRegister, dest);
    }

    void loadFloatReversed(BaseIndex address, FPRegisterID dest)
    {
        load32Reversed(address, dataTempRegister);
        move32ToFloat(dataTempRegister, dest);
    }

    void storeFloatReversed(FPRegisterID src, Address address)
    {
        moveFloatTo32(src, dataTempRegister);
        store32Reversed(dataTempRegister, address);
    }

    void storeFloatReversed(FPRegisterID src, BaseIndex address)
    {
        moveFloatTo32(src, dataTempRegister);
        store32Reversed(dataTempRegister, address);
    }

    // A reversed double is two reversed words with the halves trading places: the word at the
    // address is the low one.
    void loadDoubleReversed(Address address, FPRegisterID dest)
    {
        add32(TrustedImm32(address.offset), address.base, addressTempRegister);
        loadDoubleReversedAtAddressTemp(dest);
    }

    void loadDoubleReversed(BaseIndex address, FPRegisterID dest)
    {
        getEffectiveAddress(address, addressTempRegister);
        loadDoubleReversedAtAddressTemp(dest);
    }

    void storeDoubleReversed(FPRegisterID src, Address address)
    {
        add32(TrustedImm32(address.offset), address.base, addressTempRegister);
        storeDoubleReversedAtAddressTemp(src);
    }

    void storeDoubleReversed(FPRegisterID src, BaseIndex address)
    {
        getEffectiveAddress(address, addressTempRegister);
        storeDoubleReversedAtAddressTemp(src);
    }

    void transfer32(Address src, Address dest)
    {
        load32(src, dataTempRegister);
        store32(dataTempRegister, dest);
    }

    void transfer32(BaseIndex src, BaseIndex dest)
    {
        load32(src, dataTempRegister);
        store32(dataTempRegister, dest);
    }

    void transferPtr(Address src, Address dest)
    {
        transfer32(src, dest);
    }

    void transferPtr(BaseIndex src, BaseIndex dest)
    {
        transfer32(src, dest);
    }

    // More compares and branches. Byte and halfword compares load signed for the signed
    // conditions and unsigned for the rest, and cut the immediate to match.

    void compare32(RelationalCondition cond, RegisterID left, RegisterID right, RegisterID dest)
    {
        if (isUnsignedCondition(cond))
            m_assembler.cmpl(PPCAssembler::CR0, left, right);
        else
            m_assembler.cmp(PPCAssembler::CR0, left, right);
        setFromCondition(ppcCondition(cond), dest);
    }

    void compare32(RelationalCondition cond, RegisterID left, TrustedImm32 right, RegisterID dest)
    {
        compareImmediate(cond, left, right);
        setFromCondition(ppcCondition(cond), dest);
    }

    void compare32(RelationalCondition cond, Address left, RegisterID right, RegisterID dest)
    {
        load32(left, dataTempRegister);
        compare32(cond, dataTempRegister, right, dest);
    }

    void compare8(RelationalCondition cond, Address left, TrustedImm32 right, RegisterID dest)
    {
        loadSmallOnCondition(cond, left, 1);
        compareImmediate(cond, dataTempRegister, maskOnCondition(cond, right, 1));
        setFromCondition(ppcCondition(cond), dest);
    }

    void test32(ResultCondition cond, RegisterID reg, TrustedImm32 mask, RegisterID dest)
    {
        setTestFlags(reg, mask);
        setFromCondition(ppcCondition(cond), dest);
    }

    void test32(ResultCondition cond, Address address, TrustedImm32 mask, RegisterID dest)
    {
        load32(address, dataTempRegister);
        test32(cond, dataTempRegister, mask, dest);
    }

    void test8(ResultCondition cond, Address address, TrustedImm32 mask, RegisterID dest)
    {
        load8(address, dataTempRegister);
        setFromCondition(setSmallTestFlags(cond, mask, 1), dest);
    }

    Jump branch8(RelationalCondition cond, Address left, TrustedImm32 right)
    {
        loadSmallOnCondition(cond, left, 1);
        return branch32(cond, dataTempRegister, maskOnCondition(cond, right, 1));
    }

    Jump branch8(RelationalCondition cond, BaseIndex left, TrustedImm32 right)
    {
        loadSmallOnCondition(cond, left, 1);
        return branch32(cond, dataTempRegister, maskOnCondition(cond, right, 1));
    }

    Jump branch8(RelationalCondition cond, AbsoluteAddress left, TrustedImm32 right)
    {
        move(TrustedImmPtr(left.m_ptr), addressTempRegister);
        loadSmallOnCondition(cond, Address(addressTempRegister, 0), 1);
        return branch32(cond, dataTempRegister, maskOnCondition(cond, right, 1));
    }

    Jump branch16(RelationalCondition cond, Address left, TrustedImm32 right)
    {
        loadSmallOnCondition(cond, left, 2);
        return branch32(cond, dataTempRegister, maskOnCondition(cond, right, 2));
    }

    Jump branch16(RelationalCondition cond, BaseIndex left, TrustedImm32 right)
    {
        loadSmallOnCondition(cond, left, 2);
        return branch32(cond, dataTempRegister, maskOnCondition(cond, right, 2));
    }

    Jump branch16(RelationalCondition cond, BaseIndex left, RegisterID right)
    {
        loadSmallOnCondition(cond, left, 2);
        return branch32(cond, dataTempRegister, right);
    }

    Jump branchTest16(ResultCondition cond, Address address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load16(address, dataTempRegister);
        return branchOn(setSmallTestFlags(cond, mask, 2));
    }

    Jump branchTest16(ResultCondition cond, BaseIndex address, TrustedImm32 mask = TrustedImm32(-1))
    {
        load16(address, dataTempRegister);
        return branchOn(setSmallTestFlags(cond, mask, 2));
    }

    // Overflow is OV and Carry is CA, both read from XER through mcrxr, which also clears them.
    // The other conditions come from the record form.

    Jump branchAdd32(ResultCondition cond, RegisterID op1, RegisterID op2, RegisterID dest)
    {
        return branchOn(addWithFlags(cond, op1, op2, dest));
    }

    Jump branchAdd32(ResultCondition cond, RegisterID src, RegisterID dest)
    {
        return branchAdd32(cond, dest, src, dest);
    }

    Jump branchAdd32(ResultCondition cond, RegisterID op1, TrustedImm32 imm, RegisterID dest)
    {
        ASSERT(op1 != immTempRegister);
        move(imm, immTempRegister);
        return branchAdd32(cond, op1, immTempRegister, dest);
    }

    Jump branchAdd32(ResultCondition cond, TrustedImm32 imm, RegisterID dest)
    {
        return branchAdd32(cond, dest, imm, dest);
    }

    Jump branchAdd32(ResultCondition cond, Address src, RegisterID dest)
    {
        load32(src, dataTempRegister);
        return branchAdd32(cond, dest, dataTempRegister, dest);
    }

    Jump branchAdd32(ResultCondition cond, TrustedImm32 imm, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.lwz(dataTempRegister, slot.base, slot.offset);
        move(imm, immTempRegister);
        PPCAssembler::Condition condition = addWithFlags(cond, dataTempRegister, immTempRegister, dataTempRegister);
        m_assembler.stw(dataTempRegister, slot.base, slot.offset);
        return branchOn(condition);
    }

    Jump branchAdd32(ResultCondition cond, TrustedImm32 imm, AbsoluteAddress address)
    {
        move(TrustedImmPtr(address.m_ptr), addressTempRegister);
        return branchAdd32(cond, imm, Address(addressTempRegister, 0));
    }

    // dest = left - right.
    Jump branchSub32(ResultCondition cond, RegisterID left, RegisterID right, RegisterID dest)
    {
        if (cond == Overflow) {
            m_assembler.subo(dest, left, right);
            m_assembler.mcrxr(PPCAssembler::CR0);
            return branchOn(PPCAssembler::ConditionGT);
        }
        m_assembler.sub(dest, left, right, true);
        return branchOn(ppcCondition(cond));
    }

    Jump branchSub32(ResultCondition cond, RegisterID src, RegisterID dest)
    {
        return branchSub32(cond, dest, src, dest);
    }

    Jump branchSub32(ResultCondition cond, RegisterID left, TrustedImm32 imm, RegisterID dest)
    {
        ASSERT(left != immTempRegister);
        move(imm, immTempRegister);
        return branchSub32(cond, left, immTempRegister, dest);
    }

    Jump branchSub32(ResultCondition cond, TrustedImm32 imm, RegisterID dest)
    {
        return branchSub32(cond, dest, imm, dest);
    }

    Jump branchMul32(ResultCondition cond, RegisterID left, RegisterID right, RegisterID dest)
    {
        if (cond == Overflow) {
            m_assembler.mullwo(dest, left, right);
            m_assembler.mcrxr(PPCAssembler::CR0);
            return branchOn(PPCAssembler::ConditionGT);
        }
        m_assembler.mullw(dest, left, right, true);
        return branchOn(ppcCondition(cond));
    }

    Jump branchMul32(ResultCondition cond, RegisterID src, RegisterID dest)
    {
        return branchMul32(cond, dest, src, dest);
    }

    Jump branchMul32(ResultCondition cond, RegisterID src, TrustedImm32 imm, RegisterID dest)
    {
        ASSERT(src != immTempRegister);
        move(imm, immTempRegister);
        return branchMul32(cond, src, immTempRegister, dest);
    }

    Jump branchNeg32(ResultCondition cond, RegisterID srcDest)
    {
        if (cond == Overflow) {
            m_assembler.nego(srcDest, srcDest);
            m_assembler.mcrxr(PPCAssembler::CR0);
            return branchOn(PPCAssembler::ConditionGT);
        }
        m_assembler.neg(srcDest, srcDest, true);
        return branchOn(ppcCondition(cond));
    }

    // Conditional moves are a compare and a branch over a move; mr and li leave cr0 alone.

    void moveConditionally32(RelationalCondition cond, RegisterID left, RegisterID right, RegisterID src, RegisterID dest)
    {
        moveConditionally32(cond, left, right, src, dest, dest);
    }

    void moveConditionally32(RelationalCondition cond, RegisterID left, RegisterID right, RegisterID thenCase, RegisterID elseCase, RegisterID dest)
    {
        if (isUnsignedCondition(cond))
            m_assembler.cmpl(PPCAssembler::CR0, left, right);
        else
            m_assembler.cmp(PPCAssembler::CR0, left, right);
        selectOnCondition(ppcCondition(cond), thenCase, elseCase, dest);
    }

    void moveConditionally32(RelationalCondition cond, RegisterID left, TrustedImm32 right, RegisterID thenCase, RegisterID elseCase, RegisterID dest)
    {
        compareImmediate(cond, left, right);
        selectOnCondition(ppcCondition(cond), thenCase, elseCase, dest);
    }

    void moveConditionallyTest32(ResultCondition cond, RegisterID testReg, RegisterID mask, RegisterID src, RegisterID dest)
    {
        setTestFlags(testReg, mask);
        selectOnCondition(ppcCondition(cond), src, dest, dest);
    }

    void moveConditionallyTest32(ResultCondition cond, RegisterID testReg, RegisterID mask, RegisterID thenCase, RegisterID elseCase, RegisterID dest)
    {
        setTestFlags(testReg, mask);
        selectOnCondition(ppcCondition(cond), thenCase, elseCase, dest);
    }

    void moveConditionallyTest32(ResultCondition cond, RegisterID testReg, TrustedImm32 mask, RegisterID thenCase, RegisterID elseCase, RegisterID dest)
    {
        setTestFlags(testReg, mask);
        selectOnCondition(ppcCondition(cond), thenCase, elseCase, dest);
    }

    // Floating point. FPRs hold doubles, floats included, since lfs widens and frsp rounds.
    // Moves between GPRs and FPRs go through a 16-byte frame made with stwu, which keeps the
    // back chain; the EABI has no red zone below r1.

    static bool supportsFloat16() { return false; }

    void loadDouble(Address address, FPRegisterID dest)
    {
        Address slot = materializeAddress(address);
        m_assembler.lfd(dest, slot.base, slot.offset);
    }

    void loadDouble(BaseIndex address, FPRegisterID dest)
    {
        if (!address.offset) {
            m_assembler.lfdx(dest, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.lfd(dest, slot.base, slot.offset);
    }

    void loadDouble(TrustedImmPtr address, FPRegisterID dest)
    {
        move(address, addressTempRegister);
        m_assembler.lfd(dest, addressTempRegister, 0);
    }

    void loadFloat(Address address, FPRegisterID dest)
    {
        Address slot = materializeAddress(address);
        m_assembler.lfs(dest, slot.base, slot.offset);
    }

    void loadFloat(BaseIndex address, FPRegisterID dest)
    {
        if (!address.offset) {
            m_assembler.lfsx(dest, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.lfs(dest, slot.base, slot.offset);
    }

    void loadFloat(TrustedImmPtr address, FPRegisterID dest)
    {
        move(address, addressTempRegister);
        m_assembler.lfs(dest, addressTempRegister, 0);
    }

    void storeDouble(FPRegisterID src, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.stfd(src, slot.base, slot.offset);
    }

    void storeDouble(FPRegisterID src, BaseIndex address)
    {
        if (!address.offset) {
            m_assembler.stfdx(src, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.stfd(src, slot.base, slot.offset);
    }

    void storeDouble(FPRegisterID src, TrustedImmPtr address)
    {
        move(address, addressTempRegister);
        m_assembler.stfd(src, addressTempRegister, 0);
    }

    void storeFloat(FPRegisterID src, Address address)
    {
        Address slot = materializeAddress(address);
        m_assembler.stfs(src, slot.base, slot.offset);
    }

    void storeFloat(FPRegisterID src, BaseIndex address)
    {
        if (!address.offset) {
            m_assembler.stfsx(src, address.base, scaledIndex(address));
            return;
        }
        Address slot = materializeAddress(address);
        m_assembler.stfs(src, slot.base, slot.offset);
    }

    void storeFloat(FPRegisterID src, TrustedImmPtr address)
    {
        move(address, addressTempRegister);
        m_assembler.stfs(src, addressTempRegister, 0);
    }

    void moveDouble(FPRegisterID src, FPRegisterID dest)
    {
        if (src != dest)
            m_assembler.fmr(dest, src);
    }

    void moveZeroToDouble(FPRegisterID reg)
    {
        pushConversionFrame();
        m_assembler.li(immTempRegister, 0);
        m_assembler.stw(immTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.stw(immTempRegister, stackPointerRegister, conversionLow);
        m_assembler.lfd(reg, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    // dest1 gets the low word and dest2 the high word, as on the other 32-bit targets.
    void moveDoubleToInts(FPRegisterID src, RegisterID dest1, RegisterID dest2)
    {
        pushConversionFrame();
        m_assembler.stfd(src, stackPointerRegister, conversionHigh);
        m_assembler.lwz(dest1, stackPointerRegister, conversionLow);
        m_assembler.lwz(dest2, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    void moveIntsToDouble(RegisterID src1, RegisterID src2, FPRegisterID dest)
    {
        pushConversionFrame();
        m_assembler.stw(src1, stackPointerRegister, conversionLow);
        m_assembler.stw(src2, stackPointerRegister, conversionHigh);
        m_assembler.lfd(dest, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    void move64ToDouble(RegisterID srcHi, RegisterID srcLo, FPRegisterID dest)
    {
        moveIntsToDouble(srcLo, srcHi, dest);
    }

    void move64ToDouble(TrustedImm64 imm, FPRegisterID dest)
    {
        uint64_t bits = static_cast<uint64_t>(imm.m_value);
        pushConversionFrame();
        move(TrustedImm32(static_cast<int32_t>(bits >> 32)), dataTempRegister);
        m_assembler.stw(dataTempRegister, stackPointerRegister, conversionHigh);
        move(TrustedImm32(static_cast<int32_t>(bits)), dataTempRegister);
        m_assembler.stw(dataTempRegister, stackPointerRegister, conversionLow);
        m_assembler.lfd(dest, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    void moveDoubleTo64(FPRegisterID src, RegisterID destHi, RegisterID destLo)
    {
        moveDoubleToInts(src, destLo, destHi);
    }

    void move32ToFloat(RegisterID src, FPRegisterID dest)
    {
        pushConversionFrame();
        m_assembler.stw(src, stackPointerRegister, conversionHigh);
        m_assembler.lfs(dest, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    void move32ToFloat(TrustedImm32 imm, FPRegisterID dest)
    {
        move(imm, dataTempRegister);
        move32ToFloat(dataTempRegister, dest);
    }

    void moveFloatTo32(FPRegisterID src, RegisterID dest)
    {
        pushConversionFrame();
        m_assembler.stfs(src, stackPointerRegister, conversionHigh);
        m_assembler.lwz(dest, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    void addDouble(FPRegisterID src, FPRegisterID dest)
    {
        m_assembler.fadd(dest, dest, src);
    }

    void addDouble(FPRegisterID op1, FPRegisterID op2, FPRegisterID dest)
    {
        m_assembler.fadd(dest, op1, op2);
    }

    void addDouble(Address src, FPRegisterID dest)
    {
        loadDouble(src, fpTempRegister);
        m_assembler.fadd(dest, dest, fpTempRegister);
    }

    void addDouble(AbsoluteAddress address, FPRegisterID dest)
    {
        loadDouble(TrustedImmPtr(address.m_ptr), fpTempRegister);
        m_assembler.fadd(dest, dest, fpTempRegister);
    }

    void subDouble(FPRegisterID src, FPRegisterID dest)
    {
        m_assembler.fsub(dest, dest, src);
    }

    void subDouble(FPRegisterID op1, FPRegisterID op2, FPRegisterID dest)
    {
        m_assembler.fsub(dest, op1, op2);
    }

    void subDouble(Address src, FPRegisterID dest)
    {
        loadDouble(src, fpTempRegister);
        m_assembler.fsub(dest, dest, fpTempRegister);
    }

    void mulDouble(FPRegisterID src, FPRegisterID dest)
    {
        m_assembler.fmul(dest, dest, src);
    }

    void mulDouble(FPRegisterID op1, FPRegisterID op2, FPRegisterID dest)
    {
        m_assembler.fmul(dest, op1, op2);
    }

    void mulDouble(Address src, FPRegisterID dest)
    {
        loadDouble(src, fpTempRegister);
        m_assembler.fmul(dest, dest, fpTempRegister);
    }

    void divDouble(FPRegisterID src, FPRegisterID dest)
    {
        m_assembler.fdiv(dest, dest, src);
    }

    void divDouble(FPRegisterID op1, FPRegisterID op2, FPRegisterID dest)
    {
        m_assembler.fdiv(dest, op1, op2);
    }

    void absDouble(FPRegisterID src, FPRegisterID dest)
    {
        m_assembler.fabs(dest, src);
    }

    void negateDouble(FPRegisterID src, FPRegisterID dest)
    {
        m_assembler.fneg(dest, src);
    }

    // Bit for bit, so the DFG's min and max can pick -0 over +0. dest can be either operand.
    void orDouble(FPRegisterID op1, FPRegisterID op2, FPRegisterID dest)
    {
        logicDouble(&PPCAssembler::orInsn, op1, op2, dest);
    }

    void andDouble(FPRegisterID op1, FPRegisterID op2, FPRegisterID dest)
    {
        logicDouble(&PPCAssembler::andInsn, op1, op2, dest);
    }

    void convertDoubleToFloat(FPRegisterID src, FPRegisterID dest)
    {
        m_assembler.frsp(dest, src);
    }

    void convertFloatToDouble(FPRegisterID src, FPRegisterID dest)
    {
        moveDouble(src, dest);
    }

    // The 750 has no fcfid, so this is the 2^52 trick: 0x43300000 over src with its sign bit
    // flipped is 2^52 + 2^31 + src as a double, and subtracting 2^52 + 2^31 leaves src exactly.
    void convertInt32ToDouble(RegisterID src, FPRegisterID dest)
    {
        ASSERT(dest != fpTempRegister);
        pushConversionFrame();
        m_assembler.xoris(dataTempRegister, src, 0x8000);
        m_assembler.stw(dataTempRegister, stackPointerRegister, conversionLow);
        m_assembler.lis(immTempRegister, 0x4330);
        m_assembler.stw(immTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.lfd(dest, stackPointerRegister, conversionHigh);
        m_assembler.lis(immTempRegister, 0x8000);
        m_assembler.stw(immTempRegister, stackPointerRegister, conversionLow);
        m_assembler.lfd(fpTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.fsub(dest, dest, fpTempRegister);
        popConversionFrame();
    }

    // The double holds src exactly, so frsp rounds it to float once.
    void convertInt32ToFloat(RegisterID src, FPRegisterID dest)
    {
        convertInt32ToDouble(src, dest);
        m_assembler.frsp(dest, dest);
    }

    void convertInt32ToDouble(Address address, FPRegisterID dest)
    {
        load32(address, dataTempRegister);
        convertInt32ToDouble(dataTempRegister, dest);
    }

    void convertInt32ToDouble(AbsoluteAddress address, FPRegisterID dest)
    {
        load32(address.m_ptr, dataTempRegister);
        convertInt32ToDouble(dataTempRegister, dest);
    }

    void convertUInt32ToDouble(RegisterID src, FPRegisterID dest)
    {
        ASSERT(dest != fpTempRegister);
        pushConversionFrame();
        m_assembler.stw(src, stackPointerRegister, conversionLow);
        m_assembler.lis(immTempRegister, 0x4330);
        m_assembler.stw(immTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.lfd(dest, stackPointerRegister, conversionHigh);
        m_assembler.li(immTempRegister, 0);
        m_assembler.stw(immTempRegister, stackPointerRegister, conversionLow);
        m_assembler.lfd(fpTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.fsub(dest, dest, fpTempRegister);
        popConversionFrame();
    }

    // fctiwz saturates: too big gives 0x7fffffff, too small and NaN give 0x80000000.
    void truncateDoubleToInt32(FPRegisterID src, RegisterID dest)
    {
        pushConversionFrame();
        m_assembler.fctiwz(fpTempRegister, src);
        m_assembler.stfd(fpTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.lwz(dest, stackPointerRegister, conversionLow);
        popConversionFrame();
    }

    // fctiw rounds by FPSCR[RN], round to nearest even as long as nothing changes it: 2.5 gives 2
    // and -0.5 gives +0. NI doesn't change that for normal doubles, and fctiw rounds denormals to
    // 0 either way. Only for doubles that round into int32: past that fctiw saturates to
    // 0x7fffffff or 0x80000000, and NaN gives 0x80000000, so the answer is 2147483647.0 or
    // -2147483648.0. Uint8ClampedArray stores clamp to 0..255 before they get here.
    void roundTowardNearestIntDouble(FPRegisterID src, FPRegisterID dest)
    {
        pushConversionFrame();
        m_assembler.fctiw(fpTempRegister, src);
        m_assembler.stfd(fpTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.lwz(dataTempRegister, stackPointerRegister, conversionLow);
        popConversionFrame();
        convertInt32ToDouble(dataTempRegister, dest);
    }

    enum BranchTruncateType { BranchIfTruncateFailed, BranchIfTruncateSuccessful };

    // Fails on either saturated value: dest ^ 0x80000000 plus one is 0 or 1 only for those.
    Jump branchTruncateDoubleToInt32(FPRegisterID src, RegisterID dest, BranchTruncateType branchType = BranchIfTruncateFailed)
    {
        truncateDoubleToInt32(src, dest);
        m_assembler.xoris(dataTempRegister, dest, 0x8000);
        m_assembler.addi(dataTempRegister, dataTempRegister, 1);
        m_assembler.cmpli(PPCAssembler::CR0, dataTempRegister, 1);
        return branchOn(branchType == BranchIfTruncateFailed ? PPCAssembler::ConditionLE : PPCAssembler::ConditionGT);
    }

    // Fails unless src is exactly an int32, and for -0 when negZeroCheck is set.
    void branchConvertDoubleToInt32(FPRegisterID src, RegisterID dest, JumpList& failureCases, FPRegisterID fpTemp, bool negZeroCheck = true)
    {
        truncateDoubleToInt32(src, dest);
        convertInt32ToDouble(dest, fpTemp);
        failureCases.append(branchDouble(DoubleNotEqualOrUnordered, src, fpTemp));
        if (negZeroCheck) {
            Jump valueIsNonZero = branchTest32(NonZero, dest);
            pushConversionFrame();
            m_assembler.stfd(src, stackPointerRegister, conversionHigh);
            m_assembler.lwz(dataTempRegister, stackPointerRegister, conversionHigh);
            popConversionFrame();
            failureCases.append(branch32(LessThan, dataTempRegister, TrustedImm32(0)));
            valueIsNonZero.link(this);
        }
    }

    Jump branchDouble(DoubleCondition cond, FPRegisterID left, FPRegisterID right)
    {
        m_assembler.fcmpu(PPCAssembler::CR0, left, right);
        return branchOn(doubleCondition(cond));
    }

    void compareDouble(DoubleCondition cond, FPRegisterID left, FPRegisterID right, RegisterID dest)
    {
        m_assembler.fcmpu(PPCAssembler::CR0, left, right);
        setFromCondition(doubleCondition(cond), dest);
    }

    Jump branchDoubleNonZero(FPRegisterID reg, FPRegisterID scratch)
    {
        moveZeroToDouble(scratch);
        return branchDouble(DoubleNotEqualAndOrdered, reg, scratch);
    }

    Jump branchDoubleZeroOrNaN(FPRegisterID reg, FPRegisterID scratch)
    {
        moveZeroToDouble(scratch);
        return branchDouble(DoubleEqualOrUnordered, reg, scratch);
    }

    // More calls and patching.

    Call call(Address address, PtrTag)
    {
        invalidateAllTempRegisters();
        Address slot = materializeAddress(address);
        m_assembler.lwz(immTempRegister, slot.base, slot.offset);
        m_assembler.mtctr(immTempRegister);
        m_assembler.bctrl();
        return Call(m_assembler.labelIgnoringWatchpoints(), Call::None);
    }

    ALWAYS_INLINE Call call(Address address, RegisterID) { return call(address, NoPtrTag); }

    template<PtrTag tag>
    ALWAYS_INLINE void callOperation(const CodePtr<tag> operation)
    {
        move(TrustedImmPtr(operation.taggedPtr()), dataTempRegister);
        call(dataTempRegister, tag);
    }

    // A tail call is a jump block, linked and relinked as a jump.
    Call nearTailCall()
    {
        invalidateAllTempRegisters();
        return Call(m_assembler.jumpBlock(), Call::LinkableNearTail);
    }

    // Code lives in one 32 MiB area, so a near call links as bl after three nops and a relink
    // only rewrites the bl.
    Call threadSafePatchableNearCall()
    {
        return nearCall();
    }

    Call threadSafePatchableNearTailCall()
    {
        return nearTailCall();
    }

    template<PtrTag callTag, PtrTag destTag>
    static void repatchCall(CodeLocationCall<callTag> call, CodeLocationLabel<destTag> destination)
    {
        PPCAssembler::relinkCall(call.dataLocation(), destination.taggedPtr());
    }

    template<PtrTag callTag, PtrTag destTag>
    static void repatchCall(CodeLocationCall<callTag> call, CodePtr<destTag> destination)
    {
        PPCAssembler::relinkCall(call.dataLocation(), destination.taggedPtr());
    }

    template<PtrTag startTag>
    static void replaceWithNops(CodeLocationLabel<startTag> instructionStart, size_t memoryToFillWithNopsInBytes)
    {
        PPCAssembler::replaceWithNops(instructionStart.dataLocation(), memoryToFillWithNopsInBytes);
    }

    static bool isBreakpoint(void* address)
    {
        return *static_cast<PPCWord*>(address) == PPCAssembler::PPC_TRAP;
    }

    // The patchable value is the lis/ori pair moveWithPatch emits. Wrapping a jump in
    // PatchableJump keeps its block at full size.

    Jump branchPtrWithPatch(RelationalCondition cond, RegisterID left, DataLabelPtr& dataLabel, TrustedImmPtr initialRightValue = TrustedImmPtr(nullptr))
    {
        dataLabel = moveWithPatch(initialRightValue, dataTempRegister);
        return branch32(cond, left, dataTempRegister);
    }

    Jump branchPtrWithPatch(RelationalCondition cond, Address left, DataLabelPtr& dataLabel, TrustedImmPtr initialRightValue = TrustedImmPtr(nullptr))
    {
        load32(left, addressTempRegister);
        dataLabel = moveWithPatch(initialRightValue, dataTempRegister);
        return branch32(cond, addressTempRegister, dataTempRegister);
    }

    Jump branch32WithPatch(RelationalCondition cond, Address left, DataLabel32& dataLabel, TrustedImm32 initialRightValue = TrustedImm32(0))
    {
        load32(left, addressTempRegister);
        dataLabel = moveWithPatch(initialRightValue, dataTempRegister);
        return branch32(cond, addressTempRegister, dataTempRegister);
    }

    PatchableJump patchableJump()
    {
        return PatchableJump(jump());
    }

    PatchableJump patchableBranch32(RelationalCondition cond, RegisterID left, TrustedImm32 right)
    {
        return PatchableJump(branch32(cond, left, right));
    }

    PatchableJump patchableBranch8(RelationalCondition cond, Address left, TrustedImm32 right)
    {
        return PatchableJump(branch8(cond, left, right));
    }

    PatchableJump patchableBranchPtrWithPatch(RelationalCondition cond, Address left, DataLabelPtr& dataLabel, TrustedImmPtr initialRightValue = TrustedImmPtr(nullptr))
    {
        return PatchableJump(branchPtrWithPatch(cond, left, dataLabel, initialRightValue));
    }

    // The 750 has no lwsync, so every fence is sync.
    void memoryFence() { m_assembler.sync(); }
    void storeFence() { m_assembler.sync(); }
    void loadFence() { m_assembler.sync(); }

    // Leaves the reason in r12, and misc in r11, for the crash log.
    void abortWithReason(AbortReason reason)
    {
        move(TrustedImm32(static_cast<int32_t>(reason)), dataTempRegister);
        breakpoint();
    }

    void abortWithReason(AbortReason reason, intptr_t misc)
    {
        move(TrustedImm32(static_cast<int32_t>(misc)), addressTempRegister);
        abortWithReason(reason);
    }

    // Rounding to integral. The 750 has no frin, friz, frip or frim, so these round with the
    // 2^52 trick in a directed FPSCR rounding mode. dest can be src.
    void floorDouble(FPRegisterID src, FPRegisterID dest) { roundToIntegral(src, dest, roundTowardMinusInfinity); }
    void ceilDouble(FPRegisterID src, FPRegisterID dest) { roundToIntegral(src, dest, roundTowardPlusInfinity); }
    void roundTowardZeroDouble(FPRegisterID src, FPRegisterID dest) { roundToIntegral(src, dest, roundTowardZero); }
    void truncDouble(FPRegisterID src, FPRegisterID dest) { roundToIntegral(src, dest, roundTowardZero); }

    // Not implemented, and the supports functions say so: supportsFloatingPointSqrt keeps the DFG's
    // ArithSqrt on the C library and the baseline sqrt thunk unbuilt, supportsFloat16 keeps
    // Float16Array and DataView's Float16 accesses off the DFG and the inline caches, and nothing
    // on 32 bits moves 128-bit vectors. 2.50's MacroAssembler.h and the JIT need them to compile.

    void sqrtDouble(FPRegisterID, FPRegisterID) { crashUnimplemented("sqrtDouble"); }
    void loadFloat16(Address, FPRegisterID) { crashUnimplemented("loadFloat16"); }
    void loadFloat16(BaseIndex, FPRegisterID) { crashUnimplemented("loadFloat16"); }
    void loadFloat16(TrustedImmPtr, FPRegisterID) { crashUnimplemented("loadFloat16"); }
    void storeFloat16(FPRegisterID, Address) { crashUnimplemented("storeFloat16"); }
    void storeFloat16(FPRegisterID, BaseIndex) { crashUnimplemented("storeFloat16"); }
    void convertFloat16ToDouble(FPRegisterID, FPRegisterID) { crashUnimplemented("convertFloat16ToDouble"); }
    void convertDoubleToFloat16(FPRegisterID, FPRegisterID) { crashUnimplemented("convertDoubleToFloat16"); }
    void moveVector(FPRegisterID, FPRegisterID) { crashUnimplemented("moveVector"); }
    void loadVector(Address, FPRegisterID) { crashUnimplemented("loadVector"); }
    void storeVector(FPRegisterID, Address) { crashUnimplemented("storeVector"); }

    // Not implemented either. canJumpReplace* are false and nothing in 2.50 outside the assemblers
    // calls these, so nothing reverts a jump replacement.

    template<PtrTag tag>
    static CodeLocationLabel<tag> startOfBranchPtrWithPatchOnRegister(CodeLocationDataLabelPtr<tag>) { crashUnimplemented("startOfBranchPtrWithPatchOnRegister"); }
    template<PtrTag tag>
    static CodeLocationLabel<tag> startOfPatchableBranchPtrWithPatchOnAddress(CodeLocationDataLabelPtr<tag>) { crashUnimplemented("startOfPatchableBranchPtrWithPatchOnAddress"); }
    template<PtrTag tag>
    static CodeLocationLabel<tag> startOfPatchableBranch32WithPatchOnAddress(CodeLocationDataLabel32<tag>) { crashUnimplemented("startOfPatchableBranch32WithPatchOnAddress"); }
    template<PtrTag tag>
    static void revertJumpReplacementToBranchPtrWithPatch(CodeLocationLabel<tag>, RegisterID, void*) { crashUnimplemented("revertJumpReplacementToBranchPtrWithPatch"); }
    template<PtrTag tag>
    static void revertJumpReplacementToPatchableBranchPtrWithPatch(CodeLocationLabel<tag>, Address, void*) { crashUnimplemented("revertJumpReplacementToPatchableBranchPtrWithPatch"); }
    template<PtrTag tag>
    static void revertJumpReplacementToPatchableBranch32WithPatch(CodeLocationLabel<tag>, Address, int32_t) { crashUnimplemented("revertJumpReplacementToPatchableBranch32WithPatch"); }

protected:
    static bool isInt16(intptr_t value) { return value >= -32768 && value <= 32767; }

private:
    friend class LinkBuffer;

    [[noreturn]] static void crashUnimplemented(const char* name)
    {
        WTFLogAlwaysAndCrash("MacroAssemblerPPC::%s isn't implemented", name);
    }

    static bool isUnsignedCondition(RelationalCondition cond)
    {
        return cond == Above || cond == AboveOrEqual || cond == Below || cond == BelowOrEqual;
    }

    static bool isTestCondition(ResultCondition cond)
    {
        return cond == Zero || cond == NonZero || cond == Signed || cond == PositiveOrZero;
    }

    // One cr0 bit per condition: after cmp/cmpl the LT and GT bits hold below/above too, and
    // after a record form they hold the sign of the result.
    static PPCAssembler::Condition ppcCondition(RelationalCondition cond)
    {
        switch (cond) {
        case Equal:
            return PPCAssembler::ConditionEQ;
        case NotEqual:
            return PPCAssembler::ConditionNE;
        case Above:
        case GreaterThan:
            return PPCAssembler::ConditionGT;
        case AboveOrEqual:
        case GreaterThanOrEqual:
            return PPCAssembler::ConditionGE;
        case Below:
        case LessThan:
            return PPCAssembler::ConditionLT;
        case BelowOrEqual:
        case LessThanOrEqual:
            return PPCAssembler::ConditionLE;
        }
        RELEASE_ASSERT_NOT_REACHED();
        return PPCAssembler::ConditionInvalid;
    }

    static PPCAssembler::Condition ppcCondition(ResultCondition cond)
    {
        switch (cond) {
        case Zero:
            return PPCAssembler::ConditionEQ;
        case NonZero:
            return PPCAssembler::ConditionNE;
        case Signed:
            return PPCAssembler::ConditionLT;
        case PositiveOrZero:
            return PPCAssembler::ConditionGE;
        default:
            RELEASE_ASSERT_NOT_REACHED();
            return PPCAssembler::ConditionInvalid;
        }
    }

    Jump makeBranch(RelationalCondition cond)
    {
        return branchOn(ppcCondition(cond));
    }

    Jump makeBranch(ResultCondition cond)
    {
        return branchOn(ppcCondition(cond));
    }

    // cmpwi sign-extends its immediate and cmplwi zero-extends it. Equality works with either.
    void compareImmediate(RelationalCondition cond, RegisterID left, TrustedImm32 right)
    {
        int32_t value = right.m_value;
        bool fitsSigned = isInt16(value);
        bool fitsUnsigned = !(static_cast<uint32_t>(value) & 0xffff0000u);
        if (isUnsignedCondition(cond)) {
            if (fitsUnsigned) {
                m_assembler.cmpli(PPCAssembler::CR0, left, value);
                return;
            }
        } else if (fitsSigned) {
            m_assembler.cmpi(PPCAssembler::CR0, left, value);
            return;
        } else if ((cond == Equal || cond == NotEqual) && fitsUnsigned) {
            m_assembler.cmpli(PPCAssembler::CR0, left, value);
            return;
        }
        move(right, immTempRegister);
        if (isUnsignedCondition(cond))
            m_assembler.cmpl(PPCAssembler::CR0, left, immTempRegister);
        else
            m_assembler.cmp(PPCAssembler::CR0, left, immTempRegister);
    }

    // The byte is in dataTempRegister.
    Jump branchTest8OnRegister(ResultCondition cond, TrustedImm32 mask)
    {
        return branchOn(setSmallTestFlags(cond, mask, 1));
    }

    // cr0 for reg & mask, through r0 when the mask needs a register.
    void setTestFlags(RegisterID reg, RegisterID mask)
    {
        if (reg == mask)
            m_assembler.cmpi(PPCAssembler::CR0, reg, 0);
        else
            m_assembler.andInsn(immTempRegister, reg, mask, true);
    }

    void setTestFlags(RegisterID reg, TrustedImm32 mask)
    {
        uint32_t bits = static_cast<uint32_t>(mask.m_value);
        if (bits == 0xffffffffu)
            m_assembler.cmpi(PPCAssembler::CR0, reg, 0);
        else if (!(bits & 0xffff0000u))
            m_assembler.andi(immTempRegister, reg, bits);
        else if (!(bits & 0xffffu))
            m_assembler.andis(immTempRegister, reg, bits >> 16);
        else {
            move(mask, immTempRegister);
            m_assembler.andInsn(immTempRegister, reg, immTempRegister, true);
        }
    }

    // cr0 for a test of the byte (size 1) or halfword (size 2) in dataTempRegister. Signed and
    // PositiveOrZero test it as signed, the others only the mask's low bits.
    PPCAssembler::Condition setSmallTestFlags(ResultCondition cond, TrustedImm32 mask, int size)
    {
        ASSERT(isTestCondition(cond));
        if (cond == Signed || cond == PositiveOrZero) {
            if (size == 1)
                m_assembler.extsb(dataTempRegister, dataTempRegister);
            else
                m_assembler.extsh(dataTempRegister, dataTempRegister);
            int32_t value = size == 1 ? static_cast<int8_t>(mask.m_value) : static_cast<int16_t>(mask.m_value);
            setTestFlags(dataTempRegister, TrustedImm32(value));
        } else
            setTestFlags(dataTempRegister, TrustedImm32(mask.m_value & (size == 1 ? 0xff : 0xffff)));
        return ppcCondition(cond);
    }

    static bool isSignedCondition(RelationalCondition cond)
    {
        return cond == GreaterThan || cond == GreaterThanOrEqual || cond == LessThan || cond == LessThanOrEqual;
    }

    // The byte or halfword at address in dataTempRegister, sign-extended for signed conditions.
    template<typename AddressType>
    void loadSmallOnCondition(RelationalCondition cond, AddressType address, int size)
    {
        if (size == 1) {
            if (isSignedCondition(cond))
                load8SignedExtendTo32(address, dataTempRegister);
            else
                load8(address, dataTempRegister);
        } else if (isSignedCondition(cond))
            load16SignedExtendTo32(address, dataTempRegister);
        else
            load16(address, dataTempRegister);
    }

    static TrustedImm32 maskOnCondition(RelationalCondition cond, TrustedImm32 value, int size)
    {
        if (isSignedCondition(cond))
            return TrustedImm32(size == 1 ? static_cast<int8_t>(value.m_value) : static_cast<int16_t>(value.m_value));
        return TrustedImm32(size == 1 ? static_cast<uint8_t>(value.m_value) : static_cast<uint16_t>(value.m_value));
    }

    // Every jump comes from here. One that starts in a watchpoint's tail stays fixed; PatchableJump
    // makes the patchable ones fixed.
    Jump branchOn(PPCAssembler::Condition condition)
    {
        PPCAssembler::JumpType type = PPCAssembler::JumpFixed;
        if (!m_assembler.inWatchpointTail())
            type = condition == PPCAssembler::ConditionAlways ? PPCAssembler::JumpNoCondition : PPCAssembler::JumpCondition;
        return Jump(m_assembler.jumpBlock(condition, PPCAssembler::CR0), type, condition);
    }

    // dest = 1 when condition holds in cr0: mfcr, then rotate its bit down to bit 31.
    void setFromCondition(PPCAssembler::Condition condition, RegisterID dest)
    {
        int bit = static_cast<int>(condition) >> 1;
        m_assembler.mfcr(dest);
        m_assembler.rlwinm(dest, dest, bit + 1, 31, 31);
        if (static_cast<int>(condition) & 1)
            m_assembler.xori(dest, dest, 1);
    }

    // dest = condition ? thenCase : elseCase, once cr0 is set.
    void selectOnCondition(PPCAssembler::Condition condition, RegisterID thenCase, RegisterID elseCase, RegisterID dest)
    {
        if (thenCase == dest) {
            Jump done = branchOn(condition);
            move(elseCase, dest);
            done.link(this);
            return;
        }
        move(elseCase, dest);
        Jump done = branchOn(PPCAssembler::invert(condition));
        move(thenCase, dest);
        done.link(this);
    }

    PPCAssembler::Condition addWithFlags(ResultCondition cond, RegisterID op1, RegisterID op2, RegisterID dest)
    {
        switch (cond) {
        case Overflow:
            m_assembler.addo(dest, op1, op2);
            m_assembler.mcrxr(PPCAssembler::CR0);
            return PPCAssembler::ConditionGT;
        case Carry:
            m_assembler.addc(dest, op1, op2);
            m_assembler.mcrxr(PPCAssembler::CR0);
            return PPCAssembler::ConditionEQ;
        default:
            m_assembler.add(dest, op1, op2, true);
            return ppcCondition(cond);
        }
    }

    // After fcmpu cr0 has LT, GT, EQ and unordered in bits 0 to 3. A condition that needs two of
    // them gets them ORed into EQ first.
    PPCAssembler::Condition doubleCondition(DoubleCondition cond)
    {
        switch (cond) {
        case DoubleEqualAndOrdered:
            return PPCAssembler::ConditionEQ;
        case DoubleNotEqualAndOrdered:
            m_assembler.cror(2, 0, 1);
            return PPCAssembler::ConditionEQ;
        case DoubleGreaterThanAndOrdered:
            return PPCAssembler::ConditionGT;
        case DoubleGreaterThanOrEqualAndOrdered:
            m_assembler.cror(2, 1, 2);
            return PPCAssembler::ConditionEQ;
        case DoubleLessThanAndOrdered:
            return PPCAssembler::ConditionLT;
        case DoubleLessThanOrEqualAndOrdered:
            m_assembler.cror(2, 0, 2);
            return PPCAssembler::ConditionEQ;
        case DoubleEqualOrUnordered:
            m_assembler.cror(2, 2, 3);
            return PPCAssembler::ConditionEQ;
        case DoubleNotEqualOrUnordered:
            return PPCAssembler::ConditionNE;
        case DoubleGreaterThanOrUnordered:
            m_assembler.cror(2, 0, 2);
            return PPCAssembler::ConditionNE;
        case DoubleGreaterThanOrEqualOrUnordered:
            return PPCAssembler::ConditionGE;
        case DoubleLessThanOrUnordered:
            m_assembler.cror(2, 1, 2);
            return PPCAssembler::ConditionNE;
        case DoubleLessThanOrEqualOrUnordered:
            return PPCAssembler::ConditionLE;
        }
        RELEASE_ASSERT_NOT_REACHED();
        return PPCAssembler::ConditionInvalid;
    }

    // A 16-byte frame for moves between GPRs and FPRs, the double at 8(r1), high word first.
    static constexpr int conversionHigh = 8;
    static constexpr int conversionLow = 12;

    void pushConversionFrame()
    {
        m_assembler.stwu(stackPointerRegister, stackPointerRegister, -16);
    }

    void popConversionFrame()
    {
        m_assembler.addi(stackPointerRegister, stackPointerRegister, 16);
    }

    // FPSCR[RN] values for roundToIntegral. RN is bits 30 and 31, and everything else here leaves
    // it at 0, round to nearest even.
    static constexpr int roundTowardZero = 1;
    static constexpr int roundTowardPlusInfinity = 2;
    static constexpr int roundTowardMinusInfinity = 3;

    // Temporaries for roundToIntegral. The JIT's FPRInfo never hands out f12 or f13.
    static constexpr FPRegisterID roundingMagicRegister = PPCRegisters::f12;
    static constexpr FPRegisterID roundingTempRegister = PPCRegisters::f13;

    static std::atomic<int8_t>& roundingSwitch()
    {
        static std::atomic<int8_t> s { -1 };
        return s;
    }

    NEVER_INLINE static bool readRoundingSwitch()
    {
        const char* v = getenv("WEBKIT_JIT_ROUNDING");
        bool on = v && !strcmp(v, "1");
        roundingSwitch().store(on, std::memory_order_relaxed);
#if OS(WIIU)
        OSReport("dfg jit: Math.floor, ceil, trunc and round %s, WEBKIT_JIT_ROUNDING=%s\n",
            on ? "inline" : "call the C library", v ? v : "(unset)");
#endif
        return on;
    }

    // For src not zero and |src| under 2^52, adding 2^52 with src's sign rounds src to an integer
    // in the mode RN is set to, and taking it off again is exact. A zero that comes out can have
    // the wrong sign, so the result takes src's sign, which is right for every result. NaN, the
    // infinities, the zeros and |src| from 2^52 up are integral already and come back as they are.
    NEVER_INLINE void roundToIntegral(FPRegisterID src, FPRegisterID dest, int mode)
    {
        ASSERT(src != fpTempRegister && src != roundingMagicRegister && src != roundingTempRegister);
        ASSERT(dest != fpTempRegister && dest != roundingMagicRegister && dest != roundingTempRegister);
        move64ToDouble(TrustedImm64(static_cast<int64_t>(0x4330000000000000ull)), roundingMagicRegister);
        m_assembler.fabs(roundingTempRegister, src);
        Jump integral = branchDouble(DoubleGreaterThanOrEqualOrUnordered, roundingTempRegister, roundingMagicRegister);
        m_assembler.fsub(fpTempRegister, roundingMagicRegister, roundingMagicRegister);
        Jump zero = branchDouble(DoubleEqualAndOrdered, src, fpTempRegister);
        m_assembler.fneg(fpTempRegister, roundingMagicRegister);
        m_assembler.fsel(roundingTempRegister, src, roundingMagicRegister, fpTempRegister);
        setRoundingBits(mode, true);
        m_assembler.fadd(fpTempRegister, src, roundingTempRegister);
        m_assembler.fsub(fpTempRegister, fpTempRegister, roundingTempRegister);
        setRoundingBits(mode, false);
        m_assembler.fabs(fpTempRegister, fpTempRegister);
        m_assembler.fnabs(roundingTempRegister, fpTempRegister);
        m_assembler.fsel(dest, src, fpTempRegister, roundingTempRegister);
        if (src == dest) {
            integral.link(this);
            zero.link(this);
            return;
        }
        Jump done = jump();
        integral.link(this);
        zero.link(this);
        m_assembler.fmr(dest, src);
        done.link(this);
    }

    void setRoundingBits(int mode, bool on)
    {
        if (mode & 2)
            on ? m_assembler.mtfsb1(30) : m_assembler.mtfsb0(30);
        if (mode & 1)
            on ? m_assembler.mtfsb1(31) : m_assembler.mtfsb0(31);
    }

    // The 750 has no logic ops on FPRs, so both doubles go through the conversion frame a word
    // at a time, op1 in r12 and r11.
    void logicDouble(void (PPCAssembler::*op)(RegisterID, RegisterID, RegisterID, bool), FPRegisterID op1, FPRegisterID op2, FPRegisterID dest)
    {
        pushConversionFrame();
        m_assembler.stfd(op1, stackPointerRegister, conversionHigh);
        m_assembler.lwz(dataTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.lwz(addressTempRegister, stackPointerRegister, conversionLow);
        m_assembler.stfd(op2, stackPointerRegister, conversionHigh);
        m_assembler.lwz(immTempRegister, stackPointerRegister, conversionHigh);
        (m_assembler.*op)(dataTempRegister, dataTempRegister, immTempRegister, false);
        m_assembler.lwz(immTempRegister, stackPointerRegister, conversionLow);
        (m_assembler.*op)(addressTempRegister, addressTempRegister, immTempRegister, false);
        m_assembler.stw(dataTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.stw(addressTempRegister, stackPointerRegister, conversionLow);
        m_assembler.lfd(dest, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    void moveImmediate(uint32_t value, RegisterID dest)
    {
        int32_t signedValue = static_cast<int32_t>(value);
        if (isInt16(signedValue)) {
            m_assembler.li(dest, signedValue);
            return;
        }
        m_assembler.lis(dest, value >> 16);
        if (value & 0xffff)
            m_assembler.ori(dest, dest, value & 0xffff);
    }

    // index << scale in r11, for the indexed forms.
    RegisterID scaledIndex(BaseIndex address)
    {
        ASSERT(address.base != PPCRegisters::r0);
        if (address.scale == TimesOne)
            return address.index;
        m_assembler.slwi(addressTempRegister, address.index, address.scale);
        return addressTempRegister;
    }

    // The two registers of an X-form access. r0 as the base reads as zero.
    struct IndexedForm {
        RegisterID base;
        RegisterID index;
    };

    IndexedForm indexedForm(Address address)
    {
        ASSERT(address.base != PPCRegisters::r0);
        if (!address.offset)
            return { PPCRegisters::r0, address.base };
        move(TrustedImm32(address.offset), immTempRegister);
        return { address.base, immTempRegister };
    }

    IndexedForm indexedForm(BaseIndex address)
    {
        if (!address.offset)
            return { address.base, scaledIndex(address) };
        getEffectiveAddress(address, addressTempRegister);
        return { PPCRegisters::r0, addressTempRegister };
    }

    void loadDoubleReversedAtAddressTemp(FPRegisterID dest)
    {
        pushConversionFrame();
        m_assembler.lwbrx(dataTempRegister, PPCRegisters::r0, addressTempRegister);
        m_assembler.stw(dataTempRegister, stackPointerRegister, conversionLow);
        m_assembler.addi(addressTempRegister, addressTempRegister, 4);
        m_assembler.lwbrx(dataTempRegister, PPCRegisters::r0, addressTempRegister);
        m_assembler.stw(dataTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.lfd(dest, stackPointerRegister, conversionHigh);
        popConversionFrame();
    }

    void storeDoubleReversedAtAddressTemp(FPRegisterID src)
    {
        pushConversionFrame();
        m_assembler.stfd(src, stackPointerRegister, conversionHigh);
        m_assembler.lwz(dataTempRegister, stackPointerRegister, conversionLow);
        m_assembler.stwbrx(dataTempRegister, PPCRegisters::r0, addressTempRegister);
        m_assembler.lwz(dataTempRegister, stackPointerRegister, conversionHigh);
        m_assembler.addi(addressTempRegister, addressTempRegister, 4);
        m_assembler.stwbrx(dataTempRegister, PPCRegisters::r0, addressTempRegister);
        popConversionFrame();
    }

    // An Address whose offset (and offset + extra, for pair accesses) fits a D-form field,
    // going through r11 when it doesn't: addis takes the high half, rounded so the low half
    // sign-extends back to the right value.
    Address materializeAddress(Address address, int32_t extra = 0)
    {
        ASSERT(address.base != PPCRegisters::r0);
        if (isInt16(address.offset) && isInt16(static_cast<intptr_t>(address.offset) + extra))
            return address;
        int32_t low = static_cast<int16_t>(address.offset & 0xffff);
        int32_t high = static_cast<int32_t>((static_cast<uint32_t>(address.offset) - static_cast<uint32_t>(low)) >> 16);
        m_assembler.addis(addressTempRegister, address.base, high);
        if (!isInt16(static_cast<intptr_t>(low) + extra)) {
            m_assembler.addi(addressTempRegister, addressTempRegister, low);
            return Address(addressTempRegister, 0);
        }
        return Address(addressTempRegister, low);
    }

    Address materializeAddress(BaseIndex address)
    {
        getEffectiveAddress(BaseIndex(address.base, address.index, address.scale), addressTempRegister);
        return materializeAddress(Address(addressTempRegister, address.offset));
    }

    // True when mask is one run of ones, possibly wrapping around, as rlwinm's MB..ME takes it.
    static bool isRotatedMask(uint32_t mask, int& mb, int& me)
    {
        if (!mask || mask == 0xffffffffu)
            return false;
        uint32_t inverted = ~mask;
        bool wraps = (mask & 1) && (mask & 0x80000000u);
        uint32_t run = wraps ? inverted : mask;
        uint32_t lowest = run & -run;
        if ((run + lowest) & run)
            return false;
        int first = __builtin_clz(run);
        int last = 31 - __builtin_ctz(run);
        if (wraps) {
            mb = last + 1;
            me = first - 1;
        } else {
            mb = first;
            me = last;
        }
        return true;
    }

    template<PtrTag tag>
    static void linkCall(void* code, Call call, CodePtr<tag> function)
    {
        if (!call.isFlagSet(Call::Near))
            PPCAssembler::linkPointer(code, call.m_label.labelAtOffset(-4 * static_cast<int>(sizeof(PPCWord))), function.taggedPtr());
        else if (call.isFlagSet(Call::Tail))
            PPCAssembler::linkTailCall(code, call.m_label, function.taggedPtr());
        else
            PPCAssembler::linkCall(code, call.m_label, function.taggedPtr());
    }
};

} // namespace JSC

#endif // ENABLE(ASSEMBLER) && CPU(PPC)
