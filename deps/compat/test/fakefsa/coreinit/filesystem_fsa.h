// What fileops.c takes from coreinit's FSA header, with calls the Mac test answers.
#pragma once

#include <stdint.h>

#define FS_MAX_PATH 0x27F

typedef int32_t FSAClientHandle;
typedef int32_t FSError;
#define FS_ERROR_OK 0
#define FS_ERROR_NOT_FOUND (-0x30006)
#define FS_ERROR_MEDIA_ERROR (-0x30014)

typedef struct {
    uint8_t unknown0[8];
    uint64_t deviceSizeInSectors;
    uint32_t deviceSectorSize;
    uint8_t unknown14[0x14];
} FSADeviceInfo;

FSError FSAGetFreeSpaceSize(FSAClientHandle client, const char* path, uint64_t* freeSpace);
FSError FSAGetDeviceInfo(FSAClientHandle client, const char* path, FSADeviceInfo* info);
