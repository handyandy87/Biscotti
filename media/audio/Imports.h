// Prototypes for avm.rpl and sndcore2.rpl calls libwut imports but wut's headers don't declare.

#pragma once

#include <cstdint>

extern "C" {

// avm.rpl. The TV audio setting in effect: 0 mono, 1 or 2 stereo, 3 surround. Nonzero on success.
int32_t AVMGetTVAudioMode(uint32_t* mode);

// sndcore2.rpl. Every voice change between Begin and End lands in the same AX frame. Begin and
// End return -2 while a frame is being mixed, and End the sections the thread still has open.
// IsProtected says whether any thread has one open.
int32_t AXUserBegin(void);
int32_t AXUserEnd(void);
int32_t AXUserIsProtected(void);

}
