#pragma once

#define OS(name) (WTF_OS_##name)
#define CPU(name) (WTF_CPU_##name)
#define ENABLE(name) (ENABLE_##name)
#define WTF_OS_WIIU 1
#define WTF_CPU_PPC 1
#define ENABLE_YARR_JIT 1
// codegen-pool-jit-test builds the JIT flavor with -DENABLE_JIT=1.
#ifndef ENABLE_JIT
#define ENABLE_JIT 0
#endif
// codegen-pool-jit-test builds the DFG flavor with -DENABLE_DFG_JIT=1 as well.
#ifndef ENABLE_DFG_JIT
#define ENABLE_DFG_JIT 0
#endif
// codegen-pool-test builds the CLoop flavor with -DENABLE_C_LOOP=1, and the asm LLInt without it.
#ifndef ENABLE_C_LOOP
#define ENABLE_C_LOOP 0
#endif
