/* For make native-wasm: IPInt's asm names these tier-up functions, and only a build with the BBQ JIT
   defines them. Nothing calls them there, since the Wasm LLInt runs instead of IPInt. */
void ipint_extern_prologue_osr(void) { __builtin_trap(); }
void ipint_extern_loop_osr(void) { __builtin_trap(); }
void ipint_extern_epilogue_osr(void) { __builtin_trap(); }
