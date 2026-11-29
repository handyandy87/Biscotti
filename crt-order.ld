/* For the linker's --section-ordering-file, which espresso.cmake passes to every app's link. The
 * linker takes only one such file, so every ordering rule goes here.
 *
 * .init and .fini are each one function pieced together from crti, crtbegin, crtend and crtn, and
 * each calls its runner, which walks the constructor or destructor table, with a bl. A bl only
 * reaches 32 MiB. In an app over 32 MiB of code, the linker puts a long-branch stub straight after
 * the bl, which is where the runner returns to, so the runner starts over every time it finishes.
 * These put both runners and .fini at the start of .text, next to .init.
 *
 * A prologue GCC builds for size copies CR into r12, calls libgcc's _savegpr_N or _savefpr_N and
 * stores r12 after the call. The helpers leave r12 alone, but a long-branch stub to them loads its
 * target address into r12, and the function then restores cr2-cr4 from that address. So the
 * helpers go straight after WebCore, the middle of the app's code, where every caller reaches
 * them with a plain bl. check-savres-calls.py fails the link if one ever needs a stub. */
.text : {
    *(.text.__do_global_ctors_aux)
    *(.text.__do_global_dtors_aux)
    KEEP (*(SORT_NONE(.fini)))
    *libWebKitLegacy.a:*(.text .text.*)
    *libWebCore.a:*(.text .text.*)
    *libgcc.a:crtsavgpr.o(.text)
    *libgcc.a:crtsavfpr.o(.text)
    *libgcc.a:crtresgpr.o(.text)
    *libgcc.a:crtresfpr.o(.text)
    *libgcc.a:crtresxgpr.o(.text)
    *libgcc.a:crtresxfpr.o(.text)
}

/* Every malloc and free on every core takes wut's sMallocSpinLock, 16 bytes in its own
 * .bss.sMallocSpinLock section. A store from another core anywhere in the lock's 32-byte granule
 * breaks its reservation, so the lock starts a granule and the rest of that granule is padding.
 * check-malloc-lock.py fails the link if the lock doesn't start one, which is what a renamed section
 * would look like. */
.bss : {
    . = ALIGN(32);
    *(.bss.sMallocSpinLock)
    . = ALIGN(32);
}
