// OpenGL ES 2 over GX2: the part of it TextureMapper draws with, declared in GLES2/gl2.h. There's
// no GLSL compiler on the console, so programs come from a cache built ahead of time
// (glshaders/build.py), found by the hash of their two sources.
//
// All GL calls come from one thread, on the core that set GX2 up. GX2 takes commands from that one
// core, and the app's own frames go out from another thread there, so the layer holds the app's GPU
// lock around every command it sends and keeps a GX2 context state of its own.
//
// GL draws with a framebuffer's first row at the bottom of clip space, and GX2 at the top. The
// cache's vertex shaders flip y, so a texture's first row is the first row in memory either way,
// and viewport and scissor rows are memory rows.

#pragma once

#include <stddef.h>

struct GX2Texture;

namespace WebCore::GLESWiiU {

// The app's side of sharing GX2. lock takes the GPU lock and says whether something else sent
// commands since the GL layer last held it, which means the layer's context state has to go in
// again. available is asked while holding it: false while the HOME menu has the GPU, when the
// layer leaves out what it would have sent.
struct GPU {
    bool (*lock)(void* context) { nullptr };
    void (*unlock)(void* context) { nullptr };
    bool (*available)(void* context) { nullptr };
    void* context { nullptr };
};

// Before any GL call, from the thread that makes them. False when the shader cache won't read or
// there's no room.
bool initialize(const GPU&);
void shutdown();

// The GX2 texture behind a GL texture name, for other code on the GPU to sample what GL drew, in
// RGBA order like every texture here. Null for a name with no memory yet. After a glFlush,
// everything GL drew into it has left the color cache.
const GX2Texture* texture(unsigned name);

// A texture's own memory for the CPU to paint into, for a GL texture name that has a size: linear,
// 32 bits a pixel in the order the bytes get written, pitch bytes from one row to the next. It waits
// for the GPU to be done with the texture, gives it memory if it has none and copies a tiled one
// into linear memory first. What the memory held before stays, and new memory holds garbage. Null
// when there's no room. The pointer holds until the texture's next glTexImage2D, glTexSubImage2D,
// draw into it or delete.
unsigned char* textureMemory(unsigned name, unsigned& pitch);

// After the CPU wrote a rect of what textureMemory gave: flushes the span from its first row to its
// last out of the data cache in one range, and has the GPU's texture cache dropped before the texture
// gets sampled again. It counts as an upload of the rect's pixels, with no copy. Without flush the
// writers flushed their rows.
void textureWritten(unsigned name, int x, int y, int width, int height, bool flush = true);

// Counts since initialize, for tests and profiling: draws sent, glClear's and copies' included,
// programs the cache didn't have, and draws left out because the GPU wasn't available or the
// program or framebuffer wasn't usable. Uploads are
// CPU writes into textures, with their pixels, and gpuWaits the ones that had to wait for the GPU
// to be done with the texture or copy it out of tiled memory first. The uploads' time goes in
// three parts, in milliseconds: waiting for the GPU or untiling, copying the rows and flushing them
// out of the cache. inPlaceUploads are the uploads painted straight into textureMemory, with no
// copy. memory is the GPU memory the layer holds, in bytes, for texture images, depth and stencil
// buffers, vertex data, shader programs and its own state, and peakMemory the most it has held.
// contextStates are the times the layer set its context state again after something else had the
// GPU.
struct Counts {
    unsigned draws { 0 };
    unsigned skippedDraws { 0 };
    unsigned cacheMisses { 0 };
    unsigned uploads { 0 };
    unsigned long long uploadedPixels { 0 };
    unsigned gpuWaits { 0 };
    double uploadWait { 0 };
    double uploadCopy { 0 };
    double uploadFlush { 0 };
    unsigned inPlaceUploads { 0 };
    size_t memory { 0 };
    size_t peakMemory { 0 };
    unsigned contextStates { 0 };
};
Counts counts();

} // namespace WebCore::GLESWiiU
