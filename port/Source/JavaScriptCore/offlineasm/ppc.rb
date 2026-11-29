=begin
Copyright (C) 2026 HandyAndy87.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS ``AS IS''
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR CONTRIBUTORS
BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
THE POSSIBILITY OF SUCH DAMAGE.
=end

require "config"
require "ast"
require "opt"
require "risc"

# 32-bit PowerPC as the Wii U's Espresso (a 750CL) runs it, EABI as devkitPPC builds it. Plain
# 750 instructions only: no fcfid, fsqrt, isel or lwsync.
#
# GPR conventions
#
#  r0 => backend scratch, never an address base (it reads as 0 there)
#  r1 => sp
#  r2, r13 => never touched, they anchor the EABI small data areas
#  r3 => t0, a0, r0, wa0
#  r4 => t1, a1, r1, wa1
#  r5 => t2, a2, wa2
#  r6 => t3, a3, wa3
#  r7 => t4 (LLInt PC)
#  r8 => t5, ws0
#  r9 => t6, ws1
# r10 => t7
# r11, r12, r28 => temporaries of the lowering passes
# r26 => csr2 (the opcode map)
# r29 => csr0 (metadataTable)
# r30 => csr1 (PB)
# r31 => cfr
#  lr => lr, only through mflr and mtlr
#
# r3:r4 is a C function's 64-bit return with the high word in r3. That makes r0 the high word of a
# UGPRPair but the tag of an EncodedJSValue, so the .asm swaps r0 and r1 wherever a JSValue crosses
# between C and the LLInt.
#
# FPR conventions
#
#  f0, f13 => backend scratch
#  f1-f8 => ft0-ft7, fa0-fa3, wfa0-wfa7; f1 is also fr
# f12 => temporary of the lowering passes
# f14-f19 => csfr0-csfr5
#
# 8(sp) to 15(sp) is the transfer slot for moves between GPRs and FPRs. The LLInt keeps at least 16
# bytes under its locals for slow path calls and a C callee only writes its LR save word at 4(sp),
# so the slot is free wherever sp sits at the frame bottom, which is everywhere an opcode runs.

PPC_EXTRA_GPRS = [SpecialRegister.new("%r28"), SpecialRegister.new("%r12"), SpecialRegister.new("%r11")]
PPC_EXTRA_FPRS = [SpecialRegister.new("%f12")]
PPC_SLOT_HIGH = "8(%r1)"
PPC_SLOT_LOW = "12(%r1)"

class Node
    def ppcLR?
        false
    end
end

class SpecialRegister
    def ppcOperand
        @name
    end
end

class RegisterID
    def ppcOperand
        case name
        when "t0", "a0", "wa0", "r0"
            "%r3"
        when "t1", "a1", "wa1", "r1"
            "%r4"
        when "t2", "a2", "wa2"
            "%r5"
        when "t3", "a3", "wa3"
            "%r6"
        when "t4"
            "%r7"
        when "t5", "ws0"
            "%r8"
        when "t6", "ws1"
            "%r9"
        when "t7"
            "%r10"
        when "csr0"
            "%r29"
        when "csr2"
            "%r26"
        when "csr1"
            "%r30"
        when "cfr"
            "%r31"
        when "sp"
            "%r1"
        when "lr"
            raise "lr only moves through mflr and mtlr at #{codeOriginString}"
        else
            raise "Bad register #{name} for PPC at #{codeOriginString}"
        end
    end

    def ppcLR?
        name == "lr"
    end
end

class FPRegisterID
    def ppcOperand
        case name
        when "ft0", "fr", "fa0", "wfa0"
            "%f1"
        when "ft1", "fa1", "wfa1"
            "%f2"
        when "ft2", "fa2", "wfa2"
            "%f3"
        when "ft3", "fa3", "wfa3"
            "%f4"
        when "ft4", "wfa4"
            "%f5"
        when "ft5", "wfa5"
            "%f6"
        when "ft6", "wfa6"
            "%f7"
        when "ft7", "wfa7"
            "%f8"
        when "csfr0"
            "%f14"
        when "csfr1"
            "%f15"
        when "csfr2"
            "%f16"
        when "csfr3"
            "%f17"
        when "csfr4"
            "%f18"
        when "csfr5"
            "%f19"
        else
            raise "Bad register #{name} for PPC at #{codeOriginString}"
        end
    end
end

class Immediate
    def ppcOperand
        "#{ppcWord(value)}"
    end
end

class Address
    def ppcOperand
        raise "Bad offset #{offset.value} at #{codeOriginString}" unless ppcSigned16?(offset.value)
        "#{offset.value}(#{base.ppcOperand})"
    end
end

class BaseIndex
    def ppcOperand
        raise "BaseIndex has no single PPC operand at #{codeOriginString}"
    end
end

class AbsoluteAddress
    def ppcOperand
        raise "Unconverted absolute address at #{codeOriginString}"
    end
end

class LabelReference
    def ppcExpression
        offset == 0 ? asmLabel : "(#{asmLabel}+#{offset})"
    end
end

class LocalLabelReference
    def ppcExpression
        asmLabel
    end
end

# Immediates as the 32-bit signed value the instruction sees.
def ppcWord(value)
    raise "Immediate #{value} isn't a number" unless value.is_a? Integer
    word = value & 0xffffffff
    word >= 0x80000000 ? word - 0x100000000 : word
end

def ppcSigned16?(value)
    value.is_a? Integer and value == ppcWord(value) and (-0x8000..0x7fff).include? value
end

def ppcHalf(value)
    value >= 0x8000 ? value - 0x10000 : value
end

def ppcLoadImmediate(register, value)
    word = ppcWord(value)
    if (-0x8000..0x7fff).include? word
        $asm.puts "li #{register}, #{word}"
    else
        bits = word & 0xffffffff
        $asm.puts "lis #{register}, #{ppcHalf(bits >> 16)}"
        $asm.puts "ori #{register}, #{register}, #{bits & 0xffff}" if (bits & 0xffff) != 0
    end
end

# rD = rA + value. rA can't be r0, which addi reads as 0.
def ppcAddImmediate(destination, source, value)
    raise "r0 as an addi base" if source == "%r0"
    word = ppcWord(value)
    if word == 0
        $asm.puts "mr #{destination}, #{source}" unless destination == source
    elsif (-0x8000..0x7fff).include? word
        $asm.puts "addi #{destination}, #{source}, #{word}"
    else
        low = ppcHalf(word & 0xffff)
        high = ppcHalf(((word - low) >> 16) & 0xffff)
        $asm.puts "addis #{destination}, #{source}, #{high}"
        $asm.puts "addi #{destination}, #{destination}, #{low}" if low != 0
    end
end

# The mb and me of an rlwinm mask equal to value, or nil when the ones don't form one run.
def ppcMaskBounds(value)
    bits = value & 0xffffffff
    return nil if bits == 0 or bits == 0xffffffff
    (0..31).each {
        | mb |
        (0..31).each {
            | me |
            mask = 0
            bit = mb
            loop {
                mask |= 1 << (31 - bit)
                break if bit == me
                bit = (bit + 1) % 32
            }
            return [mb, me] if mask == bits
        }
    }
    nil
end

def ppcMove(source, destination)
    $asm.puts "mr #{destination}, #{source}" unless source == destination
end

#
# Branches. bc reaches 32 KB and GNU as doesn't relax it, so it only goes straight to local
# labels, which stay inside one opcode. Anything else hops over a b, which reaches 32 MB, or over
# an absolute jump through CTR for a C function.
#

PPC_BRANCH_IF_SET = ["blt", "bgt", "beq", "bso"]
PPC_BRANCH_IF_CLEAR = ["bge", "ble", "bne", "bns"]

def ppcJumpLength(target)
    target.is_a?(LabelReference) && target.extern? ? 4 : 1
end

def ppcEmitJump(target, link)
    if target.is_a?(LabelReference) && target.extern?
        $asm.puts "lis %r0, #{target.ppcExpression}@h"
        $asm.puts "ori %r0, %r0, #{target.ppcExpression}@l"
        $asm.puts "mtctr %r0"
        $asm.puts(link ? "bctrl" : "bctr")
    else
        $asm.puts "#{link ? "bl" : "b"} #{target.ppcExpression}"
    end
end

# Branches to target when bit (0 lt, 1 gt, 2 eq, 3 so) of cr0 is set, or clear if set is false.
def ppcBranchOnBit(bit, set, target)
    if target.is_a? LocalLabelReference
        $asm.puts "#{(set ? PPC_BRANCH_IF_SET : PPC_BRANCH_IF_CLEAR)[bit]} #{target.asmLabel}"
    else
        $asm.puts "#{(set ? PPC_BRANCH_IF_CLEAR : PPC_BRANCH_IF_SET)[bit]} .+#{4 + 4 * ppcJumpLength(target)}"
        ppcEmitJump(target, false)
    end
end

# Integer conditions as [cr0 bit, branch when set, unsigned compare].
PPC_INT_CONDITIONS = {
    "eq" => [2, true, nil],
    "neq" => [2, false, nil],
    "a" => [1, true, true],
    "aeq" => [0, false, true],
    "b" => [0, true, true],
    "beq" => [1, false, true],
    "gt" => [1, true, false],
    "gteq" => [0, false, false],
    "lt" => [0, true, false],
    "lteq" => [1, false, false],
}

PPC_SWAPPED_CONDITIONS = {
    "eq" => "eq", "neq" => "neq", "a" => "b", "aeq" => "beq", "b" => "a", "beq" => "aeq",
    "gt" => "lt", "gteq" => "lteq", "lt" => "gt", "lteq" => "gteq",
}

# Sets cr0 from lhs against rhs and returns the condition to test, swapped when an immediate on the
# left made the operands trade places.
def ppcCompare(lhs, rhs, condition)
    if lhs.immediate? and not rhs.immediate?
        lhs, rhs = rhs, lhs
        condition = PPC_SWAPPED_CONDITIONS[condition]
    end
    raise "Compare of two immediates at #{lhs.codeOriginString}" if lhs.immediate?
    unsigned = PPC_INT_CONDITIONS[condition][2]
    if rhs.immediate?
        word = ppcWord(rhs.value)
        if unsigned != false and (0..0xffff).include? word
            $asm.puts "cmplwi #{lhs.ppcOperand}, #{word}"
        elsif unsigned != true and (-0x8000..0x7fff).include? word
            $asm.puts "cmpwi #{lhs.ppcOperand}, #{word}"
        else
            ppcLoadImmediate("%r0", word)
            $asm.puts "#{unsigned ? "cmplw" : "cmpw"} #{lhs.ppcOperand}, %r0"
        end
    else
        $asm.puts "#{unsigned ? "cmplw" : "cmpw"} #{lhs.ppcOperand}, #{rhs.ppcOperand}"
    end
    condition
end

def ppcCompareAndBranch(operands, condition)
    condition = ppcCompare(operands[0], operands[1], condition)
    bit, set, _ = PPC_INT_CONDITIONS[condition]
    ppcBranchOnBit(bit, set, operands[2])
end

# Sets cr0 from value & mask compared with 0. A missing mask or a mask of -1 tests the value.
def ppcTest(value, mask)
    if value.immediate? and mask and not mask.immediate?
        value, mask = mask, value
    end
    if mask.nil? or (mask.immediate? and ppcWord(mask.value) == -1)
        $asm.puts "cmpwi #{value.ppcOperand}, 0"
    elsif mask.immediate?
        bits = mask.value & 0xffffffff
        if bits <= 0xffff
            $asm.puts "andi. %r0, #{value.ppcOperand}, #{bits}"
        elsif (bits & 0xffff) == 0
            $asm.puts "andis. %r0, #{value.ppcOperand}, #{bits >> 16}"
        else
            ppcLoadImmediate("%r0", bits)
            $asm.puts "and. %r0, #{value.ppcOperand}, %r0"
        end
    else
        $asm.puts "and. %r0, #{value.ppcOperand}, #{mask.ppcOperand}"
    end
end

def ppcTestAndBranch(operands, bit, set)
    ppcTest(operands[0], operands.size == 3 ? operands[1] : nil)
    ppcBranchOnBit(bit, set, operands[-1])
end

# dest = 1 when cr0's bit matches set, else 0. The 750 has no isel.
def ppcSetFromBit(destination, bit, set)
    $asm.puts "mfcr %r0"
    $asm.puts "rlwinm #{destination}, %r0, #{bit + 1}, 31, 31"
    $asm.puts "xori #{destination}, #{destination}, 1" unless set
end

# Leaves a register that is 0 exactly when lhs == rhs and returns its name.
def ppcDifference(lhs, rhs, destination)
    lhs, rhs = rhs, lhs if lhs.immediate?
    raise "Compare of two immediates at #{lhs.codeOriginString}" if lhs.immediate?
    if rhs.immediate?
        bits = rhs.value & 0xffffffff
        return lhs.ppcOperand if bits == 0
        source = lhs.ppcOperand
        if (bits & 0xffff) != 0
            $asm.puts "xori #{destination}, #{source}, #{bits & 0xffff}"
            source = destination
        end
        $asm.puts "xoris #{destination}, #{source}, #{bits >> 16}" if (bits >> 16) != 0
    else
        $asm.puts "xor #{destination}, #{lhs.ppcOperand}, #{rhs.ppcOperand}"
    end
    destination
end

def ppcCompareAndSet(operands, condition)
    lhs, rhs, destination = operands
    d = destination.ppcOperand
    case condition
    when "eq"
        $asm.puts "cntlzw #{d}, #{ppcDifference(lhs, rhs, d)}"
        $asm.puts "srwi #{d}, #{d}, 5"
    when "neq"
        difference = ppcDifference(lhs, rhs, d)
        $asm.puts "addic %r0, #{difference}, -1"
        $asm.puts "subfe #{d}, %r0, #{difference}"
    else
        condition = ppcCompare(lhs, rhs, condition)
        bit, set, _ = PPC_INT_CONDITIONS[condition]
        ppcSetFromBit(d, bit, set)
    end
end

def ppcTestAndSet(operands, bit, set)
    ppcTest(operands[0], operands.size == 3 ? operands[1] : nil)
    ppcSetFromBit(operands[-1].ppcOperand, bit, set)
end

# Double conditions after fcmpu as [cr0 bit, branch when set, cror that builds the bit]. An
# unordered compare sets only bit 3, so the plain lt, gt and eq tests are already false for NaN.
PPC_DOUBLE_CONDITIONS = {
    "eq" => [2, true, nil],
    "neq" => [2, true, "cror 2, 0, 1"],
    "gt" => [1, true, nil],
    "gteq" => [2, true, "cror 2, 1, 2"],
    "lt" => [0, true, nil],
    "lteq" => [2, true, "cror 2, 0, 2"],
    "equn" => [2, true, "cror 2, 2, 3"],
    "nequn" => [2, false, nil],
    "gtun" => [1, true, "cror 1, 1, 3"],
    "gtequn" => [0, false, nil],
    "ltun" => [0, true, "cror 0, 0, 3"],
    "ltequn" => [1, false, nil],
}

def ppcDoubleCompare(lhs, rhs, condition)
    $asm.puts "fcmpu 0, #{lhs.ppcOperand}, #{rhs.ppcOperand}"
    bit, set, cror = PPC_DOUBLE_CONDITIONS[condition]
    $asm.puts cror if cror
    [bit, set]
end

#
# Conversions and moves between the register files, all through the transfer slot.
#

# destination = (double)source, with 0x43300000:(source ^ 0x80000000) - 2^52 - 2^31 for signed
# and 0x43300000:source - 2^52 for unsigned. Both constants get built in the slot, so only r0 and
# f13 get clobbered and nothing needs a constant pool.
def ppcIntToDouble(source, destination, signed)
    raise "r0 as the source of an int to double" if source == "%r0"
    $asm.puts "lis %r0, 17200"
    $asm.puts "stw %r0, #{PPC_SLOT_HIGH}"
    if signed
        $asm.puts "lis %r0, -32768"
    else
        $asm.puts "li %r0, 0"
    end
    $asm.puts "stw %r0, #{PPC_SLOT_LOW}"
    $asm.puts "lfd %f13, #{PPC_SLOT_HIGH}"
    if signed
        $asm.puts "xoris %r0, #{source}, 32768"
        $asm.puts "stw %r0, #{PPC_SLOT_LOW}"
    else
        $asm.puts "stw #{source}, #{PPC_SLOT_LOW}"
    end
    $asm.puts "lfd #{destination}, #{PPC_SLOT_HIGH}"
    $asm.puts "fsub #{destination}, #{destination}, %f13"
end

# destination = source truncated toward zero and saturated to the int32 range, 0x80000000 for NaN.
def ppcDoubleToInt(source, destination)
    $asm.puts "fctiwz %f0, #{source}"
    $asm.puts "stfd %f0, #{PPC_SLOT_HIGH}"
    $asm.puts "lwz #{destination}, #{PPC_SLOT_LOW}"
end

#
# Memory operands.
#

def ppcMemory(dForm, xForm, register, address)
    case address
    when Address
        $asm.puts "#{dForm} #{register}, #{address.ppcOperand}"
    when BaseIndex
        raise "BaseIndex with an offset at #{address.codeOriginString}" unless address.offset.value == 0
        if address.scaleShift == 0
            $asm.puts "#{xForm} #{register}, #{address.base.ppcOperand}, #{address.index.ppcOperand}"
        else
            raise "r0 can't hold both the data and the index at #{address.codeOriginString}" if register == "%r0"
            $asm.puts "slwi %r0, #{address.index.ppcOperand}, #{address.scaleShift}"
            $asm.puts "#{xForm} #{register}, #{address.base.ppcOperand}, %r0"
        end
    else
        raise "Bad address #{address.dump} at #{address.codeOriginString}"
    end
end

# Byte-reversed accesses only have the indexed form, so an Address's offset goes through r0.
def ppcReversedMemory(xForm, register, address)
    unless address.is_a? Address
        ppcMemory(nil, xForm, register, address)
        return
    end
    if address.offset.value == 0
        $asm.puts "#{xForm} #{register}, 0, #{address.base.ppcOperand}"
    else
        raise "r0 can't hold both the data and the offset at #{address.codeOriginString}" if register == "%r0"
        ppcLoadImmediate("%r0", address.offset.value)
        $asm.puts "#{xForm} #{register}, #{address.base.ppcOperand}, %r0"
    end
end

def ppcLoad(dForm, xForm, operands)
    if operands[1].ppcLR?
        ppcMemory(dForm, xForm, "%r0", operands[0])
        $asm.puts "mtlr %r0"
    else
        ppcMemory(dForm, xForm, operands[1].ppcOperand, operands[0])
    end
end

def ppcStore(dForm, xForm, operands)
    if operands[0].ppcLR?
        $asm.puts "mflr %r0"
        ppcMemory(dForm, xForm, "%r0", operands[1])
    else
        ppcMemory(dForm, xForm, operands[0].ppcOperand, operands[1])
    end
end

def ppcLea(address, destination)
    case address
    when Address
        ppcAddImmediate(destination, address.base.ppcOperand, address.offset.value)
    when BaseIndex
        if address.scaleShift == 0
            $asm.puts "add #{destination}, #{address.base.ppcOperand}, #{address.index.ppcOperand}"
        else
            $asm.puts "slwi %r0, #{address.index.ppcOperand}, #{address.scaleShift}"
            $asm.puts "add #{destination}, #{address.base.ppcOperand}, %r0"
        end
        ppcAddImmediate(destination, destination, address.offset.value)
    when LabelReference
        $asm.puts "lis #{destination}, #{address.ppcExpression}@ha"
        $asm.puts "addi #{destination}, #{destination}, #{address.ppcExpression}@l"
    else
        raise "Bad lea operand #{address.dump} at #{address.codeOriginString}"
    end
end

def ppcAddressIsValid?(node, address)
    case address
    when Address
        if node.opcode == "load2ia" or node.opcode == "store2ia"
            (-0x8000..0x7ffb).include? address.offset.value
        else
            (-0x8000..0x7fff).include? address.offset.value
        end
    when BaseIndex
        case node.opcode
        when "leai", "leap"
            (-0x8000..0x7fff).include? address.offset.value
        when "load2ia", "store2ia", "transferi", "transferp"
            false
        else
            address.offset.value == 0
        end
    else
        false
    end
end

#
# Integer arithmetic. Two operands mean "b = b op a", three mean "c = a op b".
#

def ppcOperandsOf(operands)
    if operands.size == 3
        operands
    else
        raise "Wrong number of operands" unless operands.size == 2
        [operands[1], operands[0], operands[1]]
    end
end

def ppcAdd(operands)
    lhs, rhs, destination = ppcOperandsOf(operands)
    lhs, rhs = rhs, lhs if lhs.immediate?
    if rhs.immediate?
        ppcAddImmediate(destination.ppcOperand, lhs.ppcOperand, rhs.value)
    else
        $asm.puts "add #{destination.ppcOperand}, #{lhs.ppcOperand}, #{rhs.ppcOperand}"
    end
end

def ppcSub(operands)
    lhs, rhs, destination = ppcOperandsOf(operands)
    d = destination.ppcOperand
    if rhs.immediate?
        ppcAddImmediate(d, lhs.ppcOperand, -ppcWord(rhs.value))
    elsif lhs.immediate?
        word = ppcWord(lhs.value)
        if (-0x8000..0x7fff).include? word
            $asm.puts "subfic #{d}, #{rhs.ppcOperand}, #{word}"
        else
            ppcLoadImmediate("%r0", word)
            $asm.puts "subf #{d}, #{rhs.ppcOperand}, %r0"
        end
    else
        $asm.puts "subf #{d}, #{rhs.ppcOperand}, #{lhs.ppcOperand}"
    end
end

def ppcLogical(kind, operands)
    lhs, rhs, destination = ppcOperandsOf(operands)
    lhs, rhs = rhs, lhs if lhs.immediate?
    d = destination.ppcOperand
    unless rhs.immediate?
        $asm.puts "#{kind} #{d}, #{lhs.ppcOperand}, #{rhs.ppcOperand}"
        return
    end
    bits = rhs.value & 0xffffffff
    source = lhs.ppcOperand
    if kind == "and"
        if bits <= 0xffff
            $asm.puts "andi. #{d}, #{source}, #{bits}"
        elsif (bits & 0xffff) == 0
            $asm.puts "andis. #{d}, #{source}, #{bits >> 16}"
        elsif bits == 0xffffffff
            ppcMove(source, d)
        elsif (bounds = ppcMaskBounds(bits))
            $asm.puts "rlwinm #{d}, #{source}, 0, #{bounds[0]}, #{bounds[1]}"
        else
            ppcLoadImmediate("%r0", bits)
            $asm.puts "and #{d}, #{source}, %r0"
        end
    else
        if (bits & 0xffff) != 0 or bits == 0
            $asm.puts "#{kind}i #{d}, #{source}, #{bits & 0xffff}"
            source = d
        end
        $asm.puts "#{kind}is #{d}, #{source}, #{bits >> 16}" if (bits >> 16) != 0
    end
end

def ppcShift(kind, operands)
    value, amount, destination = operands.size == 3 ? operands : [operands[1], operands[0], operands[1]]
    d = destination.ppcOperand
    if value.immediate?
        ppcLoadImmediate("%r0", value.value)
        source = "%r0"
    else
        source = value.ppcOperand
    end
    if amount.immediate?
        count = amount.value & 31
        if count == 0
            ppcMove(source, d)
        else
            $asm.puts "#{kind}i #{d}, #{source}, #{count}"
        end
    else
        $asm.puts "#{kind} #{d}, #{source}, #{amount.ppcOperand}"
    end
end

def ppcMultiply(operands)
    lhs, rhs, destination = ppcOperandsOf(operands)
    lhs, rhs = rhs, lhs if lhs.immediate?
    d = destination.ppcOperand
    if rhs.immediate?
        word = ppcWord(rhs.value)
        if (-0x8000..0x7fff).include? word
            $asm.puts "mulli #{d}, #{lhs.ppcOperand}, #{word}"
        else
            ppcLoadImmediate("%r0", word)
            $asm.puts "mullw #{d}, #{lhs.ppcOperand}, %r0"
        end
    else
        $asm.puts "mullw #{d}, #{lhs.ppcOperand}, #{rhs.ppcOperand}"
    end
end

def ppcThreeAddress(opcode, operands)
    lhs, rhs, destination = ppcOperandsOf(operands)
    $asm.puts "#{opcode} #{destination.ppcOperand}, #{lhs.ppcOperand}, #{rhs.ppcOperand}"
end

#
# Branching arithmetic. PPC has no flags to hand from an add to a later branch, so every
# b<op><cond> becomes its own sequence here, before the risc passes split it. Overflow uses the
# sign bits rather than XER[OV], since XER[SO] is sticky and mcrxr serializes the 750.
#

def ppcOverflowSequence(codeOrigin, op, lhs, rhs, destination, target, annotation)
    list = []
    lhs, rhs = rhs, lhs if (op == "add" or op == "mul") and lhs.immediate?
    if op == "sub" and rhs.immediate? and ppcWord(rhs.value) != -0x80000000
        op = "add"
        rhs = Immediate.new(codeOrigin, -ppcWord(rhs.value))
    end
    if lhs.immediate?
        tmp = Tmp.new(codeOrigin, :gpr)
        list << Instruction.new(codeOrigin, "move", [lhs, tmp], annotation)
        lhs = tmp
    end
    if rhs.immediate? and op != "add"
        tmp = Tmp.new(codeOrigin, :gpr)
        list << Instruction.new(codeOrigin, "move", [rhs, tmp], annotation)
        rhs = tmp
    end
    if rhs.immediate?
        result = destination == lhs ? Tmp.new(codeOrigin, :gpr) : destination
        list << Instruction.new(codeOrigin, "ppcaddoi", [lhs, rhs, destination, result, target], annotation)
    else
        # The sign tests read the sources before the op writes, so the result goes straight into
        # the destination. Only x + x into x needs a temporary, since x is both sources.
        sameSources = (op == "add" and ppcSameRegister?(lhs, rhs) and ppcSameRegister?(destination, lhs))
        result = sameSources ? Tmp.new(codeOrigin, :gpr) : destination
        list << Instruction.new(codeOrigin, "ppc#{op}o", [lhs, rhs, destination, result, Tmp.new(codeOrigin, :gpr), target], annotation)
    end
    list
end

# True when a and b are the same machine register. Different offlineasm names can share one (t2
# and a2 are both r5), so registers compare by what they lower to.
def ppcSameRegister?(a, b)
    return a.equal?(b) if a.is_a? Tmp or b.is_a? Tmp
    return false unless a.is_a? RegisterID and b.is_a? RegisterID
    return a.name == b.name if a.ppcLR? or b.ppcLR?
    a.ppcOperand == b.ppcOperand
end

#
# Word accesses at one scaled index. A slot's tag and payload are two loads or two stores at
# [cfr, index, 8] with offsets 0 and 4, and each alone costs a shift and an indexed access or a
# shift, an add and a D-form access. A pair in a row shares one leap into a temporary instead and
# reads both words at their offsets from it.
#

PPC_WORD_ACCESSES = ["loadi", "loadis", "loadp", "storei", "storep"]

def ppcScaledWordAddress(node)
    return nil unless node.is_a? Instruction and PPC_WORD_ACCESSES.include? node.opcode
    address = node.opcode.start_with?("store") ? node.operands[1] : node.operands[0]
    address.is_a? BaseIndex and address.scaleShift != 0 ? address : nil
end

# The first of the pair can't load into the base or the index, which the second still reads.
def ppcPairsWithNext?(node, following)
    first, second = ppcScaledWordAddress(node), ppcScaledWordAddress(following)
    return false unless first and second
    return false unless ppcSameRegister?(first.base, second.base) and ppcSameRegister?(first.index, second.index)
    return false unless first.scaleShift == second.scaleShift
    return true if node.opcode.start_with?("store")
    not (ppcSameRegister?(node.operands[1], first.base) or ppcSameRegister?(node.operands[1], first.index))
end

def ppcLowerScaledPairs(list)
    newList = []
    index = 0
    while index < list.size
        node = list[index]
        following = list[index + 1]
        unless following and ppcPairsWithNext?(node, following)
            newList << node
            index += 1
            next
        end
        address = ppcScaledWordAddress(node)
        tmp = Tmp.new(node.codeOrigin, :gpr)
        newList << Instruction.new(node.codeOrigin, "leap",
                                   [BaseIndex.new(node.codeOrigin, address.base, address.index, address.scale,
                                                  Immediate.new(node.codeOrigin, 0)), tmp])
        [node, following].each {
            | access |
            offset = ppcScaledWordAddress(access).offset
            rebased = Address.new(access.codeOrigin, tmp, offset)
            operands = access.opcode.start_with?("store") ? [access.operands[0], rebased] : [rebased, access.operands[1]]
            newList << Instruction.new(access.codeOrigin, access.opcode, operands, access.annotation)
        }
        index += 2
    end
    newList
end

#
# A move into an overflow branch's destination right before its two-operand form, as in
# move x, d; bmulio y, d, slow, is the three-operand form bmulio x, y, d, slow. That one lowers
# straight into d. It doesn't fold when y is d, since the move changes y too.
#

PPC_OVERFLOW_BRANCHES = ["baddio", "baddpo", "bsubio", "bmulio"]

def ppcFoldsMove?(node, following)
    return false unless node.is_a? Instruction and node.opcode == "move"
    return false unless following.is_a? Instruction and PPC_OVERFLOW_BRANCHES.include? following.opcode
    return false unless following.operands.size == 3
    source, destination = node.operands
    return false unless ppcSameRegister?(following.operands[1], destination)
    not (ppcSameRegister?(following.operands[0], destination) or ppcSameRegister?(source, destination))
end

def ppcFoldMovesIntoOverflow(list)
    newList = []
    index = 0
    while index < list.size
        node, following = list[index], list[index + 1]
        if ppcFoldsMove?(node, following)
            operands = [node.operands[0], following.operands[0], following.operands[1], following.operands[2]]
            newList << Instruction.new(following.codeOrigin, following.opcode, operands, following.annotation)
            index += 2
        else
            newList << node
            index += 1
        end
    end
    newList
end

def ppcLowerArithmeticBranches(list)
    newList = []
    list.each {
        | node |
        if node.is_a? Instruction and node.opcode =~ /\Ab(add|sub|mul|or)([ipq])(o|s|z|nz)\z/
            op, suffix, condition = $1, $2, $3
            raise "No 64-bit ops on PPC at #{node.codeOriginString}" if suffix == "q"
            operands = node.operands
            if operands.size == 3
                lhs, rhs, destination = operands[1], operands[0], operands[1]
            else
                raise "Wrong number of operands at #{node.codeOriginString}" unless operands.size == 4
                lhs, rhs, destination = operands[0], operands[1], operands[2]
            end
            branch = { "s" => "bilt", "z" => "bieq", "nz" => "bineq" }[condition]
            if [lhs, rhs, destination].any? { | operand | operand.address? }
                # Memory goes through a temporary: load, operate, store back, branch on the
                # temporary.
                raise "Memory operand in #{node.opcode} at #{node.codeOriginString}" if condition == "o"
                loaded = {}
                registers = operands[0..-2].map {
                    | operand |
                    next operand unless operand.address?
                    loaded[operand] ||= begin
                        tmp = Tmp.new(node.codeOrigin, :gpr)
                        newList << Instruction.new(node.codeOrigin, suffix == "p" ? "loadp" : "loadi", [operand, tmp])
                        tmp
                    end
                }
                result = registers[operands.size == 3 ? 1 : 2]
                newList << Instruction.new(node.codeOrigin, op + suffix, registers, node.annotation)
                if destination.address?
                    newList << Instruction.new(node.codeOrigin, suffix == "p" ? "storep" : "storei", [result, destination])
                end
                newList << Instruction.new(node.codeOrigin, branch, [result, Immediate.new(node.codeOrigin, 0), operands[-1]])
                next
            end
            if condition == "o"
                raise "No overflow form of or at #{node.codeOriginString}" if op == "or"
                newList.concat ppcOverflowSequence(node.codeOrigin, op, lhs, rhs, destination, operands[-1], node.annotation)
            else
                newList << Instruction.new(node.codeOrigin, op + suffix, operands[0..-2], node.annotation)
                newList << Instruction.new(node.codeOrigin, branch, [destination, Immediate.new(node.codeOrigin, 0), operands[-1]])
            end
        else
            newList << node
        end
    }
    newList
end

#
# PB+PC, the address of the current bytecode, kept in a register across a basic block. Each operand
# read lowers to an add of PB and PC into a temporary and a D-form load from it, so a handler that
# reads three operands adds three times. Once a register holds PB+PC, a later add into it is dropped
# until something can change it: a label, since another path can reach it with anything there, a
# call or an emit, or an instruction that names PB, PC or that register as an operand.
#

def ppcNamesRegister?(node, name)
    node.operands.any? {
        | operand |
        (operand.is_a? RegisterID or operand.is_a? SpecialRegister) and not operand.ppcLR? and operand.ppcOperand == name
    }
end

def ppcIsPBPlusPC?(node)
    return false unless ["leai", "leap"].include? node.opcode
    address = node.operands[0]
    return false unless address.is_a? BaseIndex and address.scaleShift == 0 and address.offset.value == 0
    return false if ["%r7", "%r30"].include? node.operands[1].ppcOperand
    [address.base.ppcOperand, address.index.ppcOperand].sort == ["%r30", "%r7"]
end

def ppcKeepPBPlusPC(list)
    newList = []
    holders = []
    list.each {
        | node |
        unless node.is_a? Instruction
            holders = []
            newList << node
            next
        end
        if ppcIsPBPlusPC?(node)
            next if holders.include? node.operands[1].ppcOperand
            holders << node.operands[1].ppcOperand
        elsif ["call", "emit"].include? node.opcode
            holders = []
        elsif ppcNamesRegister?(node, "%r7") or ppcNamesRegister?(node, "%r30")
            holders = []
        else
            holders.reject! { | holder | ppcNamesRegister?(node, holder) }
        end
        newList << node
    }
    newList
end

class Sequence
    def getModifiedListPPC
        raise unless $activeBackend == "PPC"
        result = @list
        result = riscDropTags(result)
        result = ppcFoldMovesIntoOverflow(result)
        result = ppcLowerArithmeticBranches(result)
        result = ppcLowerScaledPairs(result)
        result = riscLowerShiftOps(result)
        result = riscLowerMalformedAddresses(result) {
            | node, address |
            ppcAddressIsValid?(node, address)
        }
        result = riscLowerMisplacedImmediates(result, ["storeb", "storeh", "storei", "storep", "store2ia", "storehbr", "storeibr"])
        result = riscLowerMisplacedAddresses(result)
        result = riscLowerRegisterReuse(result)
        result = assignRegistersToTemporaries(result, :gpr, PPC_EXTRA_GPRS)
        result = assignRegistersToTemporaries(result, :fpr, PPC_EXTRA_FPRS)
        result = ppcKeepPBPlusPC(result)
        return result
    end
end

class Instruction
    def lowerPPC
        raise unless $activeBackend == "PPC"
        case opcode
        when "addi", "addp"
            ppcAdd(operands)
        when "subi", "subp"
            ppcSub(operands)
        when "andi", "andp"
            ppcLogical("and", operands)
        when "ori", "orp", "orh"
            ppcLogical("or", operands)
        when "xori", "xorp"
            ppcLogical("xor", operands)
        when "lshifti", "lshiftp"
            ppcShift("slw", operands)
        when "rshifti", "rshiftp"
            ppcShift("sraw", operands)
        when "urshifti", "urshiftp"
            ppcShift("srw", operands)
        when "muli", "mulp"
            ppcMultiply(operands)
        when "divis"
            ppcThreeAddress("divw", operands)
        when "divi"
            ppcThreeAddress("divwu", operands)
        when "negi", "negp"
            if operands.size == 1
                $asm.puts "neg #{operands[0].ppcOperand}, #{operands[0].ppcOperand}"
            else
                $asm.puts "neg #{operands[1].ppcOperand}, #{operands[0].ppcOperand}"
            end
        when "noti"
            $asm.puts "nor #{operands[0].ppcOperand}, #{operands[0].ppcOperand}, #{operands[0].ppcOperand}"
        when "clrbp"
            if operands[1].immediate?
                ppcLogical("and", [operands[0], Immediate.new(codeOrigin, ~operands[1].value), operands[2]])
            else
                $asm.puts "andc #{operands[2].ppcOperand}, #{operands[0].ppcOperand}, #{operands[1].ppcOperand}"
            end
        when "lzcnti"
            $asm.puts "cntlzw #{operands[1].ppcOperand}, #{operands[0].ppcOperand}"
        when "tzcnti"
            # 32 - clz(~x & (x - 1)), which gives 32 for 0.
            source = operands[0].ppcOperand
            $asm.puts "addi %r0, #{source}, -1"
            $asm.puts "andc %r0, %r0, #{source}"
            $asm.puts "cntlzw %r0, %r0"
            $asm.puts "subfic #{operands[1].ppcOperand}, %r0, 32"
        when "lrotatei", "rrotatei"
            # Two operands rotate the second in place; three put the first rotated by the second
            # into the third. rotlw takes the amount's low 5 bits, so a right rotate is a left one
            # by 32 - n.
            if operands.size == 3
                value, amount, dest = operands[0], operands[1], operands[2]
            else
                value, amount, dest = operands[1], operands[0], operands[1]
            end
            if amount.immediate?
                bits = amount.value & 31
                bits = (32 - bits) & 31 if opcode == "rrotatei"
                $asm.puts "rotlwi #{dest.ppcOperand}, #{value.ppcOperand}, #{bits}"
            elsif opcode == "rrotatei"
                $asm.puts "subfic %r0, #{amount.ppcOperand}, 32"
                $asm.puts "rotlw #{dest.ppcOperand}, #{value.ppcOperand}, %r0"
            else
                $asm.puts "rotlw #{dest.ppcOperand}, #{value.ppcOperand}, #{amount.ppcOperand}"
            end
        when "sxb2i"
            $asm.puts "extsb #{operands[1].ppcOperand}, #{operands[0].ppcOperand}"
        when "sxh2i"
            $asm.puts "extsh #{operands[1].ppcOperand}, #{operands[0].ppcOperand}"
        when "smulli", "umulli"
            raise "Wrong number of operands at #{codeOriginString}" unless operands.size == 4
            high = opcode == "smulli" ? "mulhw" : "mulhwu"
            $asm.puts "#{high} %r0, #{operands[0].ppcOperand}, #{operands[1].ppcOperand}"
            $asm.puts "mullw #{operands[2].ppcOperand}, #{operands[0].ppcOperand}, #{operands[1].ppcOperand}"
            $asm.puts "mr #{operands[3].ppcOperand}, %r0"
        when "ppcaddo", "ppcsubo"
            lhs, rhs, destination, result, scratch = operands[0..4].map { | operand | operand.ppcOperand }
            # Overflow is same-sign sources for add, or different-sign for sub, and a result whose
            # sign differs from lhs. The result may overwrite one source, so the test reads the other.
            if opcode == "ppcaddo"
                $asm.puts "eqv %r0, #{lhs}, #{rhs}"
                $asm.puts "add #{result}, #{lhs}, #{rhs}"
                $asm.puts "xor #{scratch}, #{result}, #{result == rhs ? lhs : rhs}"
            else
                $asm.puts "xor %r0, #{lhs}, #{rhs}"
                $asm.puts "subf #{result}, #{rhs}, #{lhs}"
                if result == lhs
                    $asm.puts "eqv #{scratch}, #{result}, #{rhs}"
                else
                    $asm.puts "xor #{scratch}, #{result}, #{lhs}"
                end
            end
            $asm.puts "and. %r0, %r0, #{scratch}"
            ppcMove(result, destination)
            ppcBranchOnBit(0, true, operands[5])
        when "ppcaddoi"
            lhs, destination, result = operands[0].ppcOperand, operands[2].ppcOperand, operands[3].ppcOperand
            word = ppcWord(operands[1].value)
            if word == 0
                ppcMove(lhs, destination)
            else
                ppcAddImmediate(result, lhs, word)
                if word > 0
                    $asm.puts "andc. %r0, #{result}, #{lhs}"
                else
                    $asm.puts "andc. %r0, #{lhs}, #{result}"
                end
                ppcMove(result, destination)
                ppcBranchOnBit(0, true, operands[4])
            end
        when "ppcmulo"
            lhs, rhs, destination, result, scratch = operands[0..4].map { | operand | operand.ppcOperand }
            $asm.puts "mulhw %r0, #{lhs}, #{rhs}"
            $asm.puts "mullw #{result}, #{lhs}, #{rhs}"
            $asm.puts "srawi #{scratch}, #{result}, 31"
            $asm.puts "cmpw %r0, #{scratch}"
            ppcMove(result, destination)
            ppcBranchOnBit(2, false, operands[5])
        when "loadi", "loadis", "loadp"
            ppcLoad("lwz", "lwzx", operands)
        when "storei", "storep"
            ppcStore("stw", "stwx", operands)
        when "loadb"
            ppcLoad("lbz", "lbzx", operands)
        when "loadbsi"
            ppcLoad("lbz", "lbzx", operands)
            $asm.puts "extsb #{operands[1].ppcOperand}, #{operands[1].ppcOperand}"
        when "storeb"
            ppcStore("stb", "stbx", operands)
        when "loadh"
            ppcLoad("lhz", "lhzx", operands)
        when "loadhsi"
            ppcLoad("lha", "lhax", operands)
        when "storeh"
            ppcStore("sth", "sthx", operands)
        when "loadhbr"
            ppcReversedMemory("lhbrx", operands[1].ppcOperand, operands[0])
        when "loadhsibr"
            ppcReversedMemory("lhbrx", operands[1].ppcOperand, operands[0])
            $asm.puts "extsh #{operands[1].ppcOperand}, #{operands[1].ppcOperand}"
        when "loadibr"
            ppcReversedMemory("lwbrx", operands[1].ppcOperand, operands[0])
        when "storehbr"
            ppcReversedMemory("sthbrx", operands[0].ppcOperand, operands[1])
        when "storeibr"
            ppcReversedMemory("stwbrx", operands[0].ppcOperand, operands[1])
        when "load2ia"
            address = operands[0]
            first, second = operands[1].ppcOperand, operands[2].ppcOperand
            base = address.base.ppcOperand
            if first == base
                $asm.puts "lwz #{second}, #{address.offset.value + 4}(#{base})"
                $asm.puts "lwz #{first}, #{address.offset.value}(#{base})"
            else
                $asm.puts "lwz #{first}, #{address.offset.value}(#{base})"
                $asm.puts "lwz #{second}, #{address.offset.value + 4}(#{base})"
            end
        when "store2ia"
            address = operands[2]
            $asm.puts "stw #{operands[0].ppcOperand}, #{address.offset.value}(#{address.base.ppcOperand})"
            $asm.puts "stw #{operands[1].ppcOperand}, #{address.offset.value + 4}(#{address.base.ppcOperand})"
        when "transferi", "transferp"
            ppcMemory("lwz", "lwzx", "%r0", operands[0])
            ppcMemory("stw", "stwx", "%r0", operands[1])
        when "loadd"
            ppcMemory("lfd", "lfdx", operands[1].ppcOperand, operands[0])
        when "stored"
            ppcMemory("stfd", "stfdx", operands[0].ppcOperand, operands[1])
        when "loadf"
            ppcMemory("lfs", "lfsx", operands[1].ppcOperand, operands[0])
        when "storef"
            ppcMemory("stfs", "stfsx", operands[0].ppcOperand, operands[1])
        when "addd"
            ppcThreeAddress("fadd", operands)
        when "subd"
            ppcThreeAddress("fsub", operands)
        when "muld"
            ppcThreeAddress("fmul", operands)
        when "divd"
            ppcThreeAddress("fdiv", operands)
        when "addf"
            ppcThreeAddress("fadds", operands)
        when "subf"
            ppcThreeAddress("fsubs", operands)
        when "mulf"
            ppcThreeAddress("fmuls", operands)
        when "divf"
            ppcThreeAddress("fdivs", operands)
        when "sqrtd", "sqrtf"
            raise "The 750 has no fsqrt at #{codeOriginString}"
        when "negd", "negf"
            $asm.puts "fneg #{operands[1].ppcOperand}, #{operands[0].ppcOperand}"
        when "absd", "absf"
            $asm.puts "fabs #{operands[1].ppcOperand}, #{operands[0].ppcOperand}"
        when "moved", "cf2d"
            $asm.puts "fmr #{operands[1].ppcOperand}, #{operands[0].ppcOperand}" unless operands[0] == operands[1]
        when "cd2f"
            $asm.puts "frsp #{operands[1].ppcOperand}, #{operands[0].ppcOperand}"
        when "ci2ds", "ci2d"
            ppcIntToDouble(operands[0].ppcOperand, operands[1].ppcOperand, opcode == "ci2ds")
        when "ci2fs", "ci2f"
            ppcIntToDouble(operands[0].ppcOperand, operands[1].ppcOperand, opcode == "ci2fs")
            $asm.puts "frsp #{operands[1].ppcOperand}, #{operands[1].ppcOperand}"
        when "truncated2is", "td2i", "truncatef2is"
            ppcDoubleToInt(operands[0].ppcOperand, operands[1].ppcOperand)
        when "bcd2i"
            # Converts, converts back and takes the slow path when the two differ (fractions,
            # NaN, out of range) or the result is 0, which may have been -0.
            source, destination = operands[0].ppcOperand, operands[1].ppcOperand
            ppcDoubleToInt(source, destination)
            ppcIntToDouble(destination, "%f0", true)
            $asm.puts "fcmpu 0, %f0, #{source}"
            ppcBranchOnBit(2, false, operands[2])
            $asm.puts "cmpwi #{destination}, 0"
            ppcBranchOnBit(2, true, operands[2])
        when "fii2d"
            $asm.puts "stw #{operands[1].ppcOperand}, #{PPC_SLOT_HIGH}"
            $asm.puts "stw #{operands[0].ppcOperand}, #{PPC_SLOT_LOW}"
            $asm.puts "lfd #{operands[2].ppcOperand}, #{PPC_SLOT_HIGH}"
        when "fd2ii"
            $asm.puts "stfd #{operands[0].ppcOperand}, #{PPC_SLOT_HIGH}"
            $asm.puts "lwz #{operands[1].ppcOperand}, #{PPC_SLOT_LOW}"
            $asm.puts "lwz #{operands[2].ppcOperand}, #{PPC_SLOT_HIGH}"
        when "fi2f"
            $asm.puts "stw #{operands[0].ppcOperand}, #{PPC_SLOT_HIGH}"
            $asm.puts "lfs #{operands[1].ppcOperand}, #{PPC_SLOT_HIGH}"
        when "ff2i"
            $asm.puts "stfs #{operands[0].ppcOperand}, #{PPC_SLOT_HIGH}"
            $asm.puts "lwz #{operands[1].ppcOperand}, #{PPC_SLOT_HIGH}"
        when /\Abd(eq|neq|gt|gteq|lt|lteq|equn|nequn|gtun|gtequn|ltun|ltequn)\z/
            bit, set = ppcDoubleCompare(operands[0], operands[1], $1)
            ppcBranchOnBit(bit, set, operands[2])
        when /\Acd(eq|neq|gt|gteq|lt|lteq|equn|nequn|gtun|gtequn|ltun|ltequn)\z/
            bit, set = ppcDoubleCompare(operands[0], operands[1], $1)
            ppcSetFromBit(operands[2].ppcOperand, bit, set)
        when /\Ab[ipb](eq|neq|a|aeq|b|beq|gt|gteq|lt|lteq)\z/
            ppcCompareAndBranch(operands, $1)
        when /\Ac[ipb](eq|neq|a|aeq|b|beq|gt|gteq|lt|lteq)\z/
            ppcCompareAndSet(operands, $1)
        when "btiz", "btpz", "btbz"
            ppcTestAndBranch(operands, 2, true)
        when "btinz", "btpnz", "btbnz"
            ppcTestAndBranch(operands, 2, false)
        when "btis", "btps", "btbs"
            ppcTestAndBranch(operands, 0, true)
        when "tiz", "tpz", "tbz"
            ppcTestAndSet(operands, 2, true)
        when "tinz", "tpnz", "tbnz"
            ppcTestAndSet(operands, 2, false)
        when "tis", "tps", "tbs"
            ppcTestAndSet(operands, 0, true)
        when "move"
            if operands[0].immediate?
                ppcLoadImmediate(operands[1].ppcOperand, operands[0].value)
            elsif operands[0].ppcLR?
                $asm.puts "mflr #{operands[1].ppcOperand}"
            elsif operands[1].ppcLR?
                $asm.puts "mtlr #{operands[0].ppcOperand}"
            else
                ppcMove(operands[0].ppcOperand, operands[1].ppcOperand)
            end
        when "moveii"
            raise "First operand of moveii must be an immediate" unless operands[0].immediate?
            ppcLoadImmediate(operands[1].ppcOperand, (operands[0].value >> 32) & 0xffffffff)
            ppcLoadImmediate(operands[2].ppcOperand, operands[0].value & 0xffffffff)
        when "mvlbl"
            ppcLea(operands[0], operands[1].ppcOperand)
        when "leai", "leap"
            ppcLea(operands[0], operands[1].ppcOperand)
        when "push"
            operands.each {
                | operand |
                if operand.ppcLR?
                    $asm.puts "mflr %r0"
                    $asm.puts "stwu %r0, -4(%r1)"
                else
                    $asm.puts "stwu #{operand.ppcOperand}, -4(%r1)"
                end
            }
        when "pop"
            operands.each {
                | operand |
                if operand.ppcLR?
                    $asm.puts "lwz %r0, 0(%r1)"
                    $asm.puts "addi %r1, %r1, 4"
                    $asm.puts "mtlr %r0"
                else
                    $asm.puts "lwz #{operand.ppcOperand}, 0(%r1)"
                    $asm.puts "addi %r1, %r1, 4"
                end
            }
        when "peek"
            $asm.puts "lwz #{operands[1].ppcOperand}, #{operands[0].value * 4}(%r1)"
        when "poke"
            $asm.puts "stw #{operands[1].ppcOperand}, #{operands[0].value * 4}(%r1)"
        when "jmp"
            if operands[0].label?
                ppcEmitJump(operands[0], false)
            else
                $asm.puts "mtctr #{operands[0].ppcOperand}"
                $asm.puts "bctr"
            end
        when "call"
            if operands[0].label?
                ppcEmitJump(operands[0], true)
            else
                $asm.puts "mtctr #{operands[0].ppcOperand}"
                $asm.puts "bctrl"
            end
        when "ret"
            $asm.puts "blr"
        when "break"
            $asm.puts "trap"
        when "nop"
            $asm.puts "nop"
        when "memfence", "fence", "writefence"
            $asm.puts "sync"
        else
            lowerDefault
        end
    end
end
