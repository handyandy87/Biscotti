// AX's device mixes for the Mac checks, onto the stand-in in ax.cpp.

#pragma once

#include <sndcore2/voice.h>

typedef uint32_t AXDeviceType;

enum { AX_DEVICE_TYPE_TV = 0, AX_DEVICE_TYPE_DRC = 1, AX_DEVICE_TYPE_CONTROLLER = 2 };

int32_t AXSetVoiceDeviceMix(AXVoice*, AXDeviceType, uint32_t id, AXVoiceDeviceMixData*);
