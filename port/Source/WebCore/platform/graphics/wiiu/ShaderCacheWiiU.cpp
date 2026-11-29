// The GL layer's shader cache (GLESWiiU.h), built by glshaders/build.py and pulled in whole at the
// path WIIU_SHADER_CACHE gives.

#ifndef WIIU_SHADER_CACHE
#error "WIIU_SHADER_CACHE has to name the shader cache glshaders/build.py wrote"
#endif

asm(".section .rodata.wiiuShaderCache,\"a\"\n"
    ".balign 64\n"
    ".global wiiuShaderCache\n"
    "wiiuShaderCache:\n"
    ".incbin \"" WIIU_SHADER_CACHE "\"\n"
    ".previous\n");
