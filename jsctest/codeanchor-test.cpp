// codeanchor.h on the code jsctest-jit's link gives __syscall_malloc_lock and WTF::Thread::resume,
// and on shapes it has to turn down.

#include "codeanchor.h"

#include <cstdio>

namespace {

unsigned failures;

void expect(const char* name, const uint32_t* code, unsigned count, uint32_t want)
{
    uint32_t got = jsctest::decodeAnchor(code, count);
    if (got != want) {
        std::printf("FAIL %s: got %08x, want %08x\n", name, static_cast<unsigned>(got), static_cast<unsigned>(want));
        ++failures;
    } else
        std::printf("ok %s\n", name);
}

} // namespace

int main()
{
    // lis r3,0x103f; addi r3,r3,-4096; b: sMallocSpinLock at 0x103ef000
    const uint32_t mallocLock[] = { 0x3c60103f, 0x3863f000, 0x48000004 };
    expect("malloc lock", mallocLock, 3, 0x103ef000);

    // Thread::resume: the m_suspendCount check first, then lis r7,0x1040; lwz r8,-24476(r7) for
    // stoppedThreadCount at 0x103fa064.
    const uint32_t resume[] = { 0x81430024, 0x7c691b78, 0x280a0001, 0x41820010, 0x394affff, 0x91490024, 0x4e800020,
        0x3ce01040, 0x8107a064, 0x3908ffff };
    expect("stoppedThreadCount", resume, 10, 0x103fa064);

    // A D-form on another register than the lis's doesn't count, and nothing past count is read.
    const uint32_t otherBase[] = { 0x3ce01040, 0x8108a064, 0x8107a064 };
    expect("other base", otherBase, 2, 0);
    expect("other base, then the right one", otherBase, 3, 0x103fa064);

    // A later lis replaces the first.
    const uint32_t twoHighs[] = { 0x3c60103f, 0x3ce01040, 0x8107a064 };
    expect("second lis", twoHighs, 3, 0x103fa064);

    // addis with a base register isn't a lis.
    const uint32_t addis[] = { 0x3c63103f, 0x3863f000 };
    expect("addis", addis, 2, 0);

    expect("nothing", resume, 7, 0);
    return failures ? 1 : 0;
}
