/*
 * FreeType's system layer for the Wii U, built in place of its stdio one. FreeType seeks and reads
 * a font file a few bytes at a time for every glyph it loads, and on the SD card each of those is
 * a round trip to IOSU. Here a file gets read into memory whole the first time it's opened and
 * stays there, and an app can hand over files that are in memory already, the console's own fonts
 * for one, so those never touch the card.
 */

#include <ft2build.h>
#include FT_CONFIG_CONFIG_H
#include <freetype/internal/ftdebug.h>
#include <freetype/ftsystem.h>
#include <freetype/fterrors.h>
#include <freetype/fttypes.h>

#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void* ftAlloc(FT_Memory memory, long size)
{
    (void)memory;
    return malloc(size);
}

static void* ftRealloc(FT_Memory memory, long currentSize, long newSize, void* block)
{
    (void)memory;
    (void)currentSize;
    return realloc(block, newSize);
}

static void ftFree(FT_Memory memory, void* block)
{
    (void)memory;
    free(block);
}

FT_BASE_DEF(FT_Memory) FT_New_Memory(void)
{
    FT_Memory memory = (FT_Memory)malloc(sizeof(*memory));
    if (memory) {
        memory->user = NULL;
        memory->alloc = ftAlloc;
        memory->realloc = ftRealloc;
        memory->free = ftFree;
    }
    return memory;
}

FT_BASE_DEF(void) FT_Done_Memory(FT_Memory memory)
{
    free(memory);
}

struct MemoryFile {
    char* path;
    const unsigned char* data;
    unsigned long size;
};

// Fonts, so a handful at most. Nothing leaves the table, since a face can outlive the stream
// that opened it and FreeType only reads a memory stream through its base pointer.
#define FILE_CAPACITY 16
static struct MemoryFile files[FILE_CAPACITY];
static int fileCount;
static pthread_mutex_t filesLock = PTHREAD_MUTEX_INITIALIZER;

static const struct MemoryFile* addFile(const char* path, const void* data, unsigned long size)
{
    if (fileCount == FILE_CAPACITY)
        return NULL;
    char* copy = strdup(path);
    if (!copy)
        return NULL;
    files[fileCount].path = copy;
    files[fileCount].data = (const unsigned char*)data;
    files[fileCount].size = size;
    return &files[fileCount++];
}

static const struct MemoryFile* findFile(const char* path)
{
    for (int index = 0; index < fileCount; ++index) {
        if (!strcmp(files[index].path, path))
            return &files[index];
    }
    return NULL;
}

// The whole file in one read, into memory aligned the way the file system reads straight into.
static const struct MemoryFile* readFile(const char* path)
{
    if (fileCount == FILE_CAPACITY)
        return NULL;
    FILE* file = fopen(path, "rb");
    if (!file)
        return NULL;
    const struct MemoryFile* result = NULL;
    long size = -1;
    if (!fseek(file, 0, SEEK_END))
        size = ftell(file);
    if (size > 0 && !fseek(file, 0, SEEK_SET)) {
        void* data = memalign(64, size);
        if (data && fread(data, 1, size, file) == (size_t)size)
            result = addFile(path, data, size);
        if (!result)
            free(data);
    }
    fclose(file);
    return result;
}

// For the app: path opens data instead of the file, which needn't exist. data has to last as long
// as the app does.
void wiiu_ft_add_memory_file(const char* path, const void* data, unsigned long size)
{
    pthread_mutex_lock(&filesLock);
    if (!findFile(path))
        addFile(path, data, size);
    pthread_mutex_unlock(&filesLock);
}

FT_BASE_DEF(FT_Error) FT_Stream_Open(FT_Stream stream, const char* filepathname)
{
    if (!stream)
        return FT_THROW(Invalid_Stream_Handle);
    stream->descriptor.pointer = NULL;
    stream->pathname.pointer = (char*)filepathname;
    stream->base = NULL;
    stream->size = 0;
    stream->pos = 0;
    stream->read = NULL;
    stream->close = NULL;

    pthread_mutex_lock(&filesLock);
    const struct MemoryFile* file = findFile(filepathname);
    if (!file)
        file = readFile(filepathname);
    pthread_mutex_unlock(&filesLock);
    if (!file)
        return FT_THROW(Cannot_Open_Resource);

    // No read function makes it a memory stream.
    stream->base = (unsigned char*)file->data;
    stream->size = file->size;
    return FT_Err_Ok;
}
