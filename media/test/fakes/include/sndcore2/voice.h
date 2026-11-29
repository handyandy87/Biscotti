// AX's voices for the Mac checks: the calls audio/ makes, with wut's names and types, onto the
// stand-in in ax.cpp. FakeAx.h drives it.

#pragma once

#include <stdint.h>

typedef int BOOL;

typedef struct AXVoice {
    uint32_t index;
    uint32_t state;
    uint32_t priority;
    uint32_t renderer;
    uint32_t syncBits;
} AXVoice;

typedef void (*AXVoiceCallbackFn)(void*);

typedef uint16_t AXVoiceFormat;
typedef uint16_t AXVoiceLoop;
typedef uint32_t AXVoiceSrcType;
typedef uint32_t AXVoiceState;
typedef uint32_t AXVoiceType;

enum { AX_VOICE_FORMAT_LPCM16 = 10 };
enum { AX_VOICE_LOOP_DISABLED = 0, AX_VOICE_LOOP_ENABLED = 1 };
enum { AX_VOICE_SRC_TYPE_NONE = 0, AX_VOICE_SRC_TYPE_LINEAR = 1, AX_VOICE_SRC_TYPE_UNK0 = 2, AX_VOICE_SRC_TYPE_UNK1 = 3, AX_VOICE_SRC_TYPE_UNK2 = 4 };
enum { AX_VOICE_STATE_STOPPED = 0, AX_VOICE_STATE_PLAYING = 1 };
enum { AX_VOICE_TYPE_UNKNOWN = 0 };

typedef struct AXVoiceOffsets {
    AXVoiceFormat dataType;
    AXVoiceLoop loopingEnabled;
    uint32_t loopOffset;
    uint32_t endOffset;
    uint32_t currentOffset;
    const void* data;
} AXVoiceOffsets;

typedef struct AXVoiceVeData {
    uint16_t volume;
    int16_t delta;
} AXVoiceVeData;

typedef struct AXVoiceDeviceBusMixData {
    uint16_t volume;
    int16_t delta;
} AXVoiceDeviceBusMixData;

typedef struct AXVoiceDeviceMixData {
    AXVoiceDeviceBusMixData bus[4];
} AXVoiceDeviceMixData;

int32_t AXVoiceBegin(AXVoice*);
int32_t AXVoiceEnd(AXVoice*);
AXVoice* AXAcquireVoice(uint32_t priority, AXVoiceCallbackFn, void* userContext);
void AXFreeVoice(AXVoice*);
uint32_t AXGetVoiceLoopCount(AXVoice*);
void AXGetVoiceOffsets(AXVoice*, AXVoiceOffsets*);
BOOL AXIsVoiceRunning(AXVoice*);
void AXSetVoiceOffsets(AXVoice*, AXVoiceOffsets*);
int32_t AXSetVoiceSrcRatio(AXVoice*, float ratio);
void AXSetVoiceSrcType(AXVoice*, AXVoiceSrcType);
void AXSetVoiceState(AXVoice*, AXVoiceState);
void AXSetVoiceType(AXVoice*, AXVoiceType);
void AXSetVoiceVe(AXVoice*, AXVoiceVeData*);
void AXSetVoiceRmtOn(AXVoice*, uint16_t on);
