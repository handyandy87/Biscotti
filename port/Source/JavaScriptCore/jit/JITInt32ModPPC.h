#pragma once

#if ENABLE(JIT) && CPU(PPC)

#include "CCallHelpers.h"

namespace JSC {

// x % y for two int32 JSValues, boxed into result, with divw, mullw and subf. The remainder takes
// the dividend's sign, since divw truncates toward zero. Everything else goes to slowCases: an
// operand that isn't an int32, a divisor of 0 or -1 (divw is undefined for INT_MIN / -1), and a
// zero remainder of a negative dividend, which is -0. result may share registers with left or
// right; scratch can't share with either.
inline void emitInt32ModFastPath(CCallHelpers& jit, JSValueRegs left, JSValueRegs right, JSValueRegs result, GPRReg scratch, CCallHelpers::JumpList& slowCases)
{
    GPRReg dividend = left.payloadGPR();
    GPRReg divisor = right.payloadGPR();
    slowCases.append(jit.branchIfNotInt32(left));
    slowCases.append(jit.branchIfNotInt32(right));
    slowCases.append(jit.branchTest32(CCallHelpers::Zero, divisor));
    slowCases.append(jit.branch32(CCallHelpers::Equal, divisor, CCallHelpers::TrustedImm32(-1)));
    jit.div32(dividend, divisor, scratch);
    jit.mul32(divisor, scratch);
    jit.sub32(dividend, scratch, scratch);
    auto nonZero = jit.branchTest32(CCallHelpers::NonZero, scratch);
    slowCases.append(jit.branch32(CCallHelpers::LessThan, dividend, CCallHelpers::TrustedImm32(0)));
    nonZero.link(&jit);
    jit.boxInt32(scratch, result);
}

} // namespace JSC

#endif // ENABLE(JIT) && CPU(PPC)
