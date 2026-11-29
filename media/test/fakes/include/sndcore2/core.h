// AX's start and quit for the Mac checks, onto the stand-in in ax.cpp.

#pragma once

#include <sndcore2/voice.h>

enum { AX_INIT_RENDERER_48KHZ = 1 };
enum { AX_INIT_PIPELINE_SINGLE = 0 };

typedef struct AXInitParams {
    uint32_t renderer;
    uint32_t unk1;
    uint32_t pipeline;
} AXInitParams;

void AXInitWithParams(AXInitParams*);
void AXQuit(void);
BOOL AXIsInit(void);
uint32_t AXGetInputSamplesPerSec(void);
uint32_t AXGetInputSamplesPerFrame(void);

enum { AX_RESULT_SUCCESS = 0 };

typedef void (*AXFrameCallback)(void);
int32_t AXRegisterAppFrameCallback(AXFrameCallback);
int32_t AXDeregisterAppFrameCallback(AXFrameCallback);
