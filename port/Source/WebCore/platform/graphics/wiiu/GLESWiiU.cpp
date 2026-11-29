// OpenGL ES 2 over GX2 (GLESWiiU.h). GL calls keep GL's state here, and a draw or a clear puts
// whatever of it changed into GX2, under the app's GPU lock. What the GPU still reads is kept track
// of by batch, the commands between two of this layer's flushes: a CPU write to a texture or a
// buffer in a batch that hasn't finished waits for it, and memory the GPU might still read gets
// freed once its batch is done.
//
// Textures are 32-bit RGBA. One gets its memory when something first needs it: tiled when it gets
// drawn into first, which the GPU draws faster, linear when the CPU writes it first, so an upload is
// a plain copy. A tiled one the CPU then writes gets copied into linear memory by the GPU first, and
// glReadPixels reads a tiled framebuffer through a linear copy. Depth and stencil live in GX2 depth
// buffers, 24 bits of depth and 8 of stencil whatever GL asked for. Clears are drawn as a quad,
// which keeps the scissor box and the write masks on them the way GL has it, and keeps GX2's own
// clears, which leave its state behind, out of this layer's context state.

#include "GLESWiiU.h"

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <coreinit/cache.h>
#include <coreinit/debug.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/time.h>
#include <cstdint>
#include <cstring>
#include <gfd.h>
#include <gx2/context.h>
#include <gx2/draw.h>
#include <gx2/enum.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// The shader cache, from ShaderCacheWiiU.cpp.
extern "C" const unsigned char wiiuShaderCache[];

namespace {

using WebCore::GLESWiiU::Counts;
using WebCore::GLESWiiU::GPU;

constexpr int kTextureUnits = 8;
constexpr int kAttributes = 8;
constexpr int kMaxTextureSize = 8192;
// How many batches back their submit times are kept. Anything older has long finished.
constexpr uint64_t kBatchTimes = 64;
// A uniform location is its index in the program's list times this, plus the array element.
constexpr GLint kElements = 256;

// GX2Invalidate over the 256-byte blocks that hold size bytes from start. The GPU takes the base in
// 256-byte units, so a start inside a block would leave up to 255 bytes at the end out.
void invalidate(GX2InvalidateMode mode, const void* start, uint32_t size)
{
    auto first = reinterpret_cast<uintptr_t>(start) & ~uintptr_t(0xff);
    auto end = (reinterpret_cast<uintptr_t>(start) + size + 0xff) & ~uintptr_t(0xff);
    GX2Invalidate(mode, reinterpret_cast<void*>(first), end - first);
}

// The GPU memory the layer holds, by block, since its frees don't know their sizes.
struct GPUMemory {
    std::unordered_map<void*, uint32_t> blocks;
    size_t held { 0 };
    size_t peak { 0 };
};
GPUMemory gpuMemory;

void* allocateGPU(uint32_t size, uint32_t alignment)
{
    void* block = MEMAllocFromDefaultHeapEx(size ? size : 1, std::max<uint32_t>(alignment, 4));
    if (block) {
        gpuMemory.blocks[block] = size;
        gpuMemory.held += size;
        gpuMemory.peak = std::max(gpuMemory.peak, gpuMemory.held);
    }
    return block;
}

void freeGPU(void* block)
{
    auto found = gpuMemory.blocks.find(block);
    if (found != gpuMemory.blocks.end()) {
        gpuMemory.held -= found->second;
        gpuMemory.blocks.erase(found);
    }
    MEMFreeToDefaultHeap(block);
}

uint32_t readBig32(const unsigned char* at)
{
    uint32_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

uint64_t readBig64(const unsigned char* at)
{
    uint64_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

// The same hash glshaders/build.py keys the cache with.
uint64_t fnv1a64(const char* data, size_t length)
{
    uint64_t value = 0xcbf29ce484222325ull;
    for (size_t index = 0; index < length; ++index)
        value = (value ^ static_cast<unsigned char>(data[index])) * 0x100000001b3ull;
    return value;
}

// GL objects by name. Names never come back once deleted, so a framebuffer left holding a deleted
// texture's name can't end up drawing into a new texture.
template<typename T>
class Names {
public:
    GLuint add()
    {
        GLuint name = ++m_last;
        m_objects[name] = std::make_unique<T>();
        return name;
    }

    T* get(GLuint name) const
    {
        auto found = m_objects.find(name);
        return found == m_objects.end() ? nullptr : found->second.get();
    }

    void remove(GLuint name) { m_objects.erase(name); }

    template<typename Function>
    void each(const Function& function)
    {
        for (auto& entry : m_objects)
            function(*entry.second);
    }

private:
    std::unordered_map<GLuint, std::unique_ptr<T>> m_objects;
    GLuint m_last { 0 };
};

struct Texture {
    GX2Texture texture {};
    GX2ColorBuffer colorBuffer {};
    bool colorBufferReady { false };
    // The size glTexImage2D gave it. The memory comes when something first needs it, tiled for a
    // texture that gets drawn into first, linear for one the CPU writes first.
    uint32_t width { 0 };
    uint32_t height { 0 };
    bool hasImage { false };
    bool tiled { false };
    // Bumped whenever the image moves, so the framebuffers drawing into it set it again.
    unsigned generation { 0 };
    GLenum minFilter { GL_NEAREST_MIPMAP_LINEAR };
    GLenum magFilter { GL_LINEAR };
    GLenum wrapS { GL_REPEAT };
    GLenum wrapT { GL_REPEAT };
    GX2Sampler sampler {};
    bool samplerReady { false };
    unsigned samplerGeneration { 0 };
    uint64_t usedIn { 0 };
    // Written by the CPU since the GPU last read it, which leaves the GPU's texture cache stale.
    bool written { false };
    // Drawn into since the GPU last read it, which leaves the color cache to flush.
    bool drawn { false };
};

struct Renderbuffer {
    GX2DepthBuffer buffer {};
    bool hasStorage { false };
    unsigned generation { 0 };
    uint64_t usedIn { 0 };
};

struct Framebuffer {
    GLuint color { 0 };
    GLuint depth { 0 };
    GLuint stencil { 0 };
};

struct Buffer {
    void* data { nullptr };
    uint32_t size { 0 };
    uint64_t usedIn { 0 };
    bool written { false };
};

struct Shader {
    GLenum type { 0 };
    std::string source;
    uint64_t hash { 0 };
    bool compiled { false };
};

// A program pair loaded from the cache, shared by every GL program with the same two sources.
// fresh until the GPU's shader cache has been told about its code, which a draw does, under the
// GPU lock.
struct Loaded {
    GX2VertexShader* vertex { nullptr };
    GX2PixelShader* pixel { nullptr };
    bool fresh { true };
};

struct Uniform {
    std::string name;
    int vertexOffset { -1 };
    int pixelOffset { -1 };
    uint32_t count { 1 };
    // 32-bit words from one array element to the next, and the words each element holds.
    uint32_t stride { 4 };
    uint32_t words { 1 };
    bool integer { false };
    int sampler { -1 };
};

struct SamplerSlot {
    uint32_t location { 0 };
    int unit { 0 };
};

struct Program {
    GLuint vertexShader { 0 };
    GLuint fragmentShader { 0 };
    bool linked { false };
    Loaded* loaded { nullptr };
    std::vector<Uniform> uniforms;
    std::vector<SamplerSlot> samplers;
    std::vector<uint32_t> vertexRegisters;
    std::vector<uint32_t> pixelRegisters;
    // Bumped by every uniform change, so a draw knows when to send the registers again.
    unsigned registerGeneration { 1 };
    std::string log;
};

struct Attribute {
    bool enabled { false };
    GLint size { 4 };
    GLenum type { GL_FLOAT };
    GLsizei stride { 0 };
    GLuint buffer { 0 };
    uintptr_t pointer { 0 };
};

struct FetchKey {
    uint32_t location;
    uint32_t components;
    uint32_t offset;
    bool operator==(const FetchKey&) const = default;
};

struct Fetch {
    std::vector<FetchKey> key;
    GX2FetchShader shader {};
    void* program { nullptr };
};

// What GX2 last got from this layer, to leave out what hasn't changed. GX2's context state keeps it
// all while other code has the GPU, so this stays true across the lock.
struct Applied {
    const Texture* color { nullptr };
    unsigned colorGeneration { 0 };
    const Renderbuffer* depth { nullptr };
    unsigned depthGeneration { 0 };
    GLint viewport[4] { -1, -1, -1, -1 };
    uint32_t scissor[4] { ~0u, ~0u, ~0u, ~0u };
    bool blend { false };
    GLenum blendFactors[4] { ~0u, ~0u, ~0u, ~0u };
    GX2ChannelMask channels { GX2_CHANNEL_MASK_RGBA };
    bool depthTest { false };
    bool depthWrite { false };
    GLenum depthFunc { 0 };
    bool stencilTest { false };
    GLenum stencilFunc { 0 };
    GLenum stencilOps[3] {};
    uint32_t stencilMasks[3] { ~0u, ~0u, ~0u };
    float lineWidth { 0 };
    const GX2VertexShader* vertexShader { nullptr };
    const GX2PixelShader* pixelShader { nullptr };
    const GX2FetchShader* fetchShader { nullptr };
    const void* registersOf { nullptr };
    unsigned registerGeneration { 0 };
    const GX2Texture* textures[16] {};
    unsigned samplerGenerations[16] {};
};

// A framebuffer that can take a draw: its color texture, and its depth buffer when it has one.
struct Target {
    Texture* color { nullptr };
    Renderbuffer* depth { nullptr };
    bool hasStencil { false };
    uint32_t width { 0 };
    uint32_t height { 0 };
};

struct Layer {
    bool started { false };
    GPU gpu;
    Counts counts;
    GX2ContextState* context { nullptr };
    bool contextCurrent { false };
    GLenum error { GL_NO_ERROR };

    const unsigned char* cache { nullptr };
    uint32_t cacheEntries { 0 };
    std::unordered_map<uint32_t, Loaded> loaded;
    std::vector<std::pair<uint64_t, uint64_t>> reportedMisses;

    Names<Texture> textures;
    Names<Renderbuffer> renderbuffers;
    Names<Framebuffer> framebuffers;
    Names<Buffer> buffers;
    Names<Shader> shaders;
    Names<Program> programs;
    std::vector<std::unique_ptr<Fetch>> fetches;

    uint64_t batch { 1 };
    OSTime batchTimes[kBatchTimes] {};
    std::vector<std::pair<uint64_t, void*>> retiring;

    // GL's state.
    GLuint program { 0 };
    GLuint arrayBuffer { 0 };
    GLuint framebuffer { 0 };
    GLuint renderbuffer { 0 };
    int activeUnit { 0 };
    GLuint units[kTextureUnits] {};
    Attribute attributes[kAttributes];
    bool blend { false };
    bool scissorTest { false };
    bool stencilTest { false };
    bool depthTest { false };
    GLenum blendFactors[4] { GL_ONE, GL_ZERO, GL_ONE, GL_ZERO };
    GLint viewport[4] {};
    GLint scissor[4] {};
    GLfloat clearColor[4] {};
    GLint clearStencil { 0 };
    GLfloat clearDepth { 1 };
    GLenum stencilFunc { GL_ALWAYS };
    GLint stencilRef { 0 };
    GLuint stencilValueMask { 0xff };
    GLuint stencilWriteMask { 0xff };
    GLenum stencilOps[3] { GL_KEEP, GL_KEEP, GL_KEEP };
    GLenum depthFunc { GL_LESS };
    bool depthMask { true };
    bool colorMask[4] { true, true, true, true };
    GLfloat lineWidth { 1 };
    GLint unpackAlignment { 4 };
    GLint unpackRowLength { 0 };
    GLint unpackSkipRows { 0 };
    GLint unpackSkipPixels { 0 };
    GLint packAlignment { 4 };

    Applied applied;

    // The pieces glClear draws with.
    GLuint clearProgram { 0 };
    GLint clearColorLocation { -1 };
    GLint clearDepthLocation { -1 };
    void* clearQuad { nullptr };
    // The pieces a copy from one texture into another draws with, and where glReadPixels copies a
    // tiled framebuffer to read it.
    GLuint copyProgram { 0 };
    void* copyQuad { nullptr };
    GX2Sampler copySampler {};
    Texture readback;
    // Sampled where a program's sampler has no texture: transparent black.
    Texture blank;
};

Layer* layer;

void setError(GLenum error)
{
    if (layer->error == GL_NO_ERROR)
        layer->error = error;
}

bool retired(uint64_t usedIn)
{
    if (!usedIn)
        return true;
    if (usedIn >= layer->batch)
        return false;
    if (layer->batch - usedIn > kBatchTimes)
        return true;
    return GX2GetRetiredTimeStamp() >= layer->batchTimes[usedIn % kBatchTimes];
}

void collect()
{
    auto& retiring = layer->retiring;
    retiring.erase(std::remove_if(retiring.begin(), retiring.end(), [](const std::pair<uint64_t, void*>& entry) {
        if (!retired(entry.first))
            return false;
        freeGPU(entry.second);
        return true;
    }), retiring.end());
}

// Frees GPU memory once the batch that last used it is done.
void release(void* block, uint64_t usedIn)
{
    if (!block)
        return;
    if (retired(usedIn))
        freeGPU(block);
    else
        layer->retiring.push_back({ usedIn, block });
}

bool beginGPU()
{
    bool changed = layer->gpu.lock(layer->gpu.context);
    if (!layer->gpu.available(layer->gpu.context)) {
        layer->gpu.unlock(layer->gpu.context);
        return false;
    }
    if (changed || !layer->contextCurrent) {
        GX2SetContextState(layer->context);
        layer->contextCurrent = true;
        ++layer->counts.contextStates;
    }
    return true;
}

void endGPU()
{
    layer->gpu.unlock(layer->gpu.context);
}

// Sends the batch and starts the next one. What it drew into goes out of the color cache first, so
// other code sampling it next, like the app's frames, reads it whole.
void flush()
{
    if (beginGPU()) {
        layer->textures.each([](Texture& texture) {
            if (!texture.drawn)
                return;
            invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE),
                texture.texture.surface.image, texture.texture.surface.imageSize);
            texture.drawn = false;
            texture.written = false;
        });
        GX2Flush();
        endGPU();
    }
    layer->batchTimes[layer->batch % kBatchTimes] = GX2GetLastSubmittedTimeStamp();
    ++layer->batch;
    collect();
}

// Sends everything and waits for the GPU to finish it all. GX2DrawDone rather than a timestamp,
// since that's where Cemu copies what the GPU drew into linear memory back where the CPU can see
// it.
void finishGPU()
{
    if (beginGPU()) {
        layer->textures.each([](Texture& texture) {
            if (!texture.drawn)
                return;
            invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE),
                texture.texture.surface.image, texture.texture.surface.imageSize);
            texture.drawn = false;
            texture.written = false;
        });
        GX2DrawDone();
        endGPU();
    }
    layer->batchTimes[layer->batch % kBatchTimes] = GX2GetLastSubmittedTimeStamp();
    ++layer->batch;
    collect();
}

// Waits for the GPU to be done with whatever last used something, sending it first if it's still
// in the batch being put together.
void waitFor(uint64_t usedIn)
{
    if (retired(usedIn))
        return;
    ++layer->counts.gpuWaits;
    if (usedIn >= layer->batch)
        flush();
    if (layer->batch - usedIn <= kBatchTimes)
        GX2WaitTimeStamp(layer->batchTimes[usedIn % kBatchTimes]);
}

// The cache's programs: find the entry for two hashes, and load its pair the first time.
Loaded* loadProgram(uint64_t vertexHash, uint64_t fragmentHash)
{
    uint32_t low = 0;
    uint32_t high = layer->cacheEntries;
    const unsigned char* table = layer->cache + 8;
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        const unsigned char* entry = table + middle * 24;
        uint64_t vertex = readBig64(entry);
        uint64_t fragment = readBig64(entry + 8);
        if (vertex < vertexHash || (vertex == vertexHash && fragment < fragmentHash))
            low = middle + 1;
        else
            high = middle;
    }
    if (low >= layer->cacheEntries)
        return nullptr;
    const unsigned char* entry = table + low * 24;
    if (readBig64(entry) != vertexHash || readBig64(entry + 8) != fragmentHash)
        return nullptr;

    auto found = layer->loaded.find(low);
    if (found != layer->loaded.end())
        return &found->second;

    const void* file = layer->cache + readBig32(entry + 16);
    Loaded loaded;
    uint32_t vertexHeader = GFDGetVertexShaderHeaderSize(0, file);
    uint32_t vertexProgram = GFDGetVertexShaderProgramSize(0, file);
    uint32_t pixelHeader = GFDGetPixelShaderHeaderSize(0, file);
    uint32_t pixelProgram = GFDGetPixelShaderProgramSize(0, file);
    if (!vertexHeader || !vertexProgram || !pixelHeader || !pixelProgram) {
        OSReport("GLESWiiU: cache entry %u doesn't read\n", low);
        return nullptr;
    }
    loaded.vertex = static_cast<GX2VertexShader*>(malloc(vertexHeader));
    loaded.pixel = static_cast<GX2PixelShader*>(malloc(pixelHeader));
    void* vertexCode = allocateGPU(vertexProgram, GX2_SHADER_PROGRAM_ALIGNMENT);
    void* pixelCode = allocateGPU(pixelProgram, GX2_SHADER_PROGRAM_ALIGNMENT);
    if (!loaded.vertex || !loaded.pixel || !vertexCode || !pixelCode || !GFDGetVertexShader(loaded.vertex, vertexCode, 0, file)
        || !GFDGetPixelShader(loaded.pixel, pixelCode, 0, file)) {
        OSReport("GLESWiiU: cache entry %u doesn't load\n", low);
        free(loaded.vertex);
        free(loaded.pixel);
        if (vertexCode)
            freeGPU(vertexCode);
        if (pixelCode)
            freeGPU(pixelCode);
        return nullptr;
    }
    DCFlushRange(vertexCode, vertexProgram);
    DCFlushRange(pixelCode, pixelProgram);
    return &(layer->loaded[low] = loaded);
}

uint32_t wordsOf(GX2ShaderVarType type, bool& integer, bool& supported)
{
    integer = false;
    supported = true;
    switch (type) {
    case GX2_SHADER_VAR_TYPE_BOOL:
    case GX2_SHADER_VAR_TYPE_INT:
    case GX2_SHADER_VAR_TYPE_UINT:
        integer = true;
        return 1;
    case GX2_SHADER_VAR_TYPE_INT2:
    case GX2_SHADER_VAR_TYPE_UINT2:
    case GX2_SHADER_VAR_TYPE_BOOL2:
        integer = true;
        return 2;
    case GX2_SHADER_VAR_TYPE_INT3:
    case GX2_SHADER_VAR_TYPE_UINT3:
    case GX2_SHADER_VAR_TYPE_BOOL3:
        integer = true;
        return 3;
    case GX2_SHADER_VAR_TYPE_INT4:
    case GX2_SHADER_VAR_TYPE_UINT4:
    case GX2_SHADER_VAR_TYPE_BOOL4:
        integer = true;
        return 4;
    case GX2_SHADER_VAR_TYPE_FLOAT:
        return 1;
    case GX2_SHADER_VAR_TYPE_FLOAT2:
        return 2;
    case GX2_SHADER_VAR_TYPE_FLOAT3:
        return 3;
    case GX2_SHADER_VAR_TYPE_FLOAT4:
        return 4;
    case GX2_SHADER_VAR_TYPE_FLOAT4X4:
        return 16;
    default:
        supported = false;
        return 4;
    }
}

// Uniforms by name across both shaders, since GL has one uniform where both declare it. Array
// elements come listed on their own too, as name[i], and an array's own entry covers them, with
// every element starting a register of its own.
void addUniforms(Program& program, const GX2UniformVar* vars, uint32_t count, bool vertex)
{
    for (uint32_t index = 0; index < count; ++index) {
        const GX2UniformVar& var = vars[index];
        if (!var.name || strchr(var.name, '[') || var.block != -1)
            continue;
        auto existing = std::find_if(program.uniforms.begin(), program.uniforms.end(), [&](const Uniform& uniform) {
            return uniform.name == var.name;
        });
        if (existing == program.uniforms.end()) {
            Uniform uniform;
            uniform.name = var.name;
            bool supported;
            uniform.words = wordsOf(var.type, uniform.integer, supported);
            if (!supported)
                OSReport("GLESWiiU: uniform %s has a type the layer doesn't set (%d)\n", var.name, var.type);
            uniform.stride = (uniform.words + 3) / 4 * 4;
            uniform.count = std::max<uint32_t>(var.count, 1);
            program.uniforms.push_back(uniform);
            existing = program.uniforms.end() - 1;
        }
        (vertex ? existing->vertexOffset : existing->pixelOffset) = var.offset;
        auto& registers = vertex ? program.vertexRegisters : program.pixelRegisters;
        size_t end = var.offset + existing->stride * existing->count;
        end = (end + 3) / 4 * 4;
        if (registers.size() < end)
            registers.resize(end);
    }
}

void linkProgram(Program& program)
{
    program.linked = false;
    program.loaded = nullptr;
    program.uniforms.clear();
    program.samplers.clear();
    program.vertexRegisters.clear();
    program.pixelRegisters.clear();
    program.log.clear();
    Shader* vertex = layer->shaders.get(program.vertexShader);
    Shader* fragment = layer->shaders.get(program.fragmentShader);
    if (!vertex || !fragment || !vertex->compiled || !fragment->compiled) {
        program.log = "a vertex and a fragment shader have to be attached";
        return;
    }
    program.loaded = loadProgram(vertex->hash, fragment->hash);
    if (!program.loaded) {
        program.log = "no such program in the shader cache";
        ++layer->counts.cacheMisses;
        auto key = std::make_pair(vertex->hash, fragment->hash);
        if (std::find(layer->reportedMisses.begin(), layer->reportedMisses.end(), key) == layer->reportedMisses.end()) {
            layer->reportedMisses.push_back(key);
            OSReport("GLESWiiU: no cached program for vertex %016llx and fragment %016llx; the fragment shader starts %.120s\n",
                static_cast<unsigned long long>(vertex->hash), static_cast<unsigned long long>(fragment->hash), fragment->source.c_str());
        }
        return;
    }
    const GX2VertexShader& vertexShader = *program.loaded->vertex;
    const GX2PixelShader& pixelShader = *program.loaded->pixel;
    addUniforms(program, vertexShader.uniformVars, vertexShader.uniformVarCount, true);
    addUniforms(program, pixelShader.uniformVars, pixelShader.uniformVarCount, false);
    for (uint32_t index = 0; index < pixelShader.samplerVarCount; ++index) {
        const GX2SamplerVar& var = pixelShader.samplerVars[index];
        Uniform uniform;
        uniform.name = var.name;
        uniform.integer = true;
        uniform.sampler = program.samplers.size();
        program.samplers.push_back({ var.location, 0 });
        program.uniforms.push_back(uniform);
    }
    ++program.registerGeneration;
    program.linked = true;
}

void setUniform(Program& program, GLint location, GLsizei count, const void* values, uint32_t words, bool integer)
{
    if (location == -1 || count <= 0)
        return;
    size_t index = location / kElements;
    uint32_t element = location % kElements;
    if (!program.linked || location < 0 || index >= program.uniforms.size()) {
        setError(GL_INVALID_OPERATION);
        return;
    }
    Uniform& uniform = program.uniforms[index];
    if (uniform.sampler >= 0) {
        program.samplers[uniform.sampler].unit = std::clamp(*static_cast<const GLint*>(values), 0, kTextureUnits - 1);
        return;
    }
    uint32_t elements = std::min<uint32_t>(count, uniform.count > element ? uniform.count - element : 0);
    words = std::min(words, uniform.words);
    for (uint32_t at = 0; at < elements; ++at) {
        for (uint32_t word = 0; word < words; ++word) {
            uint32_t bits;
            if (integer == uniform.integer)
                memcpy(&bits, static_cast<const uint32_t*>(values) + at * words + word, sizeof(bits));
            else if (integer) {
                float value = static_cast<const GLint*>(values)[at * words + word];
                memcpy(&bits, &value, sizeof(bits));
            } else {
                int32_t value = static_cast<const GLfloat*>(values)[at * words + word];
                memcpy(&bits, &value, sizeof(bits));
            }
            uint32_t offset = (element + at) * uniform.stride + word;
            if (uniform.vertexOffset >= 0)
                program.vertexRegisters[uniform.vertexOffset + offset] = bits;
            if (uniform.pixelOffset >= 0)
                program.pixelRegisters[uniform.pixelOffset + offset] = bits;
        }
    }
    ++program.registerGeneration;
}

// A glUniform call, on the program in use.
void setCurrentUniform(GLint location, GLsizei count, const void* values, uint32_t words, bool integer)
{
    Program* program = layer->programs.get(layer->program);
    if (!program) {
        if (location != -1)
            setError(GL_INVALID_OPERATION);
        return;
    }
    setUniform(*program, location, count, values, words, integer);
}

GX2BlendMode blendMode(GLenum factor)
{
    switch (factor) {
    case GL_ZERO:
        return GX2_BLEND_MODE_ZERO;
    case GL_ONE:
        return GX2_BLEND_MODE_ONE;
    case GL_SRC_COLOR:
        return GX2_BLEND_MODE_SRC_COLOR;
    case GL_ONE_MINUS_SRC_COLOR:
        return GX2_BLEND_MODE_INV_SRC_COLOR;
    case GL_SRC_ALPHA:
        return GX2_BLEND_MODE_SRC_ALPHA;
    case GL_ONE_MINUS_SRC_ALPHA:
        return GX2_BLEND_MODE_INV_SRC_ALPHA;
    case GL_DST_ALPHA:
        return GX2_BLEND_MODE_DST_ALPHA;
    case GL_ONE_MINUS_DST_ALPHA:
        return GX2_BLEND_MODE_INV_DST_ALPHA;
    case GL_DST_COLOR:
        return GX2_BLEND_MODE_DST_COLOR;
    case GL_ONE_MINUS_DST_COLOR:
        return GX2_BLEND_MODE_INV_DST_COLOR;
    case GL_SRC_ALPHA_SATURATE:
        return GX2_BLEND_MODE_SRC_ALPHA_SAT;
    default:
        return GX2_BLEND_MODE_ONE;
    }
}

// GL's comparisons run from GL_NEVER to GL_ALWAYS in GX2's order.
GX2CompareFunction compareFunction(GLenum function)
{
    if (function < GL_NEVER || function > GL_ALWAYS)
        return GX2_COMPARE_FUNC_ALWAYS;
    return static_cast<GX2CompareFunction>(function - GL_NEVER);
}

GX2StencilFunction stencilFunction(GLenum op)
{
    switch (op) {
    case GL_ZERO:
        return GX2_STENCIL_FUNCTION_ZERO;
    case GL_REPLACE:
        return GX2_STENCIL_FUNCTION_REPLACE;
    case GL_INCR:
        return GX2_STENCIL_FUNCTION_INCR_CLAMP;
    case GL_DECR:
        return GX2_STENCIL_FUNCTION_DECR_CLAMP;
    case GL_INVERT:
        return GX2_STENCIL_FUNCTION_INV;
    case GL_INCR_WRAP:
        return GX2_STENCIL_FUNCTION_INCR_WRAP;
    case GL_DECR_WRAP:
        return GX2_STENCIL_FUNCTION_DECR_WRAP;
    default:
        return GX2_STENCIL_FUNCTION_KEEP;
    }
}

bool primitiveMode(GLenum mode, GX2PrimitiveMode& out)
{
    switch (mode) {
    case GL_POINTS:
        out = GX2_PRIMITIVE_MODE_POINTS;
        return true;
    case GL_LINES:
        out = GX2_PRIMITIVE_MODE_LINES;
        return true;
    case GL_LINE_LOOP:
        out = GX2_PRIMITIVE_MODE_LINE_LOOP;
        return true;
    case GL_LINE_STRIP:
        out = GX2_PRIMITIVE_MODE_LINE_STRIP;
        return true;
    case GL_TRIANGLES:
        out = GX2_PRIMITIVE_MODE_TRIANGLES;
        return true;
    case GL_TRIANGLE_STRIP:
        out = GX2_PRIMITIVE_MODE_TRIANGLE_STRIP;
        return true;
    case GL_TRIANGLE_FAN:
        out = GX2_PRIMITIVE_MODE_TRIANGLE_FAN;
        return true;
    default:
        return false;
    }
}

Texture* boundTexture()
{
    return layer->textures.get(layer->units[layer->activeUnit]);
}

void prepareSampler(Texture& texture)
{
    if (texture.samplerReady)
        return;
    auto clamp = [](GLenum wrap) {
        return wrap == GL_REPEAT ? GX2_TEX_CLAMP_MODE_WRAP : wrap == GL_MIRRORED_REPEAT ? GX2_TEX_CLAMP_MODE_MIRROR : GX2_TEX_CLAMP_MODE_CLAMP;
    };
    auto filter = [](GLenum mode) {
        return mode == GL_NEAREST || mode == GL_NEAREST_MIPMAP_NEAREST || mode == GL_NEAREST_MIPMAP_LINEAR
            ? GX2_TEX_XY_FILTER_MODE_POINT : GX2_TEX_XY_FILTER_MODE_LINEAR;
    };
    GX2InitSampler(&texture.sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);
    GX2InitSamplerClamping(&texture.sampler, clamp(texture.wrapS), clamp(texture.wrapT), GX2_TEX_CLAMP_MODE_CLAMP);
    GX2InitSamplerXYFilter(&texture.sampler, filter(texture.magFilter), filter(texture.minFilter), GX2_TEX_ANISO_RATIO_NONE);
    texture.samplerReady = true;
    ++texture.samplerGeneration;
}

// Gives a texture an RGBA image of a new size, or none for a size of 0. The old image goes once the
// GPU is done with it. A tiled one is quicker for the GPU to draw into, and a linear one is what the
// CPU can write straight into.
bool allocateImage(Texture& texture, GLsizei width, GLsizei height, bool tiled)
{
    release(texture.texture.surface.image, texture.usedIn);
    texture.texture.surface.image = nullptr;
    texture.hasImage = false;
    texture.colorBufferReady = false;
    texture.usedIn = 0;
    texture.written = texture.drawn = false;
    ++texture.generation;
    if (!width || !height)
        return true;
    GX2Surface& surface = texture.texture.surface;
    memset(&texture.texture, 0, sizeof(texture.texture));
    surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    surface.width = width;
    surface.height = height;
    surface.depth = 1;
    surface.mipLevels = 1;
    surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    surface.aa = GX2_AA_MODE1X;
    surface.use = static_cast<GX2SurfaceUse>(GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER);
    surface.tileMode = tiled ? GX2_TILE_MODE_DEFAULT : GX2_TILE_MODE_LINEAR_ALIGNED;
    texture.texture.viewNumMips = 1;
    texture.texture.viewNumSlices = 1;
    texture.texture.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2CalcSurfaceSizeAndAlignment(&surface);
    GX2InitTextureRegs(&texture.texture);
    surface.image = allocateGPU(surface.imageSize, surface.alignment);
    if (!surface.image) {
        OSReport("GLESWiiU: no room for a %dx%d texture\n", width, height);
        setError(GL_OUT_OF_MEMORY);
        return false;
    }
    texture.hasImage = true;
    texture.tiled = tiled;
    return true;
}

bool ensureImage(Texture& texture, bool forDrawing)
{
    if (texture.hasImage)
        return true;
    if (!texture.width || !texture.height)
        return false;
    return allocateImage(texture, texture.width, texture.height, forDrawing);
}

double millisecondsSince(OSTime start)
{
    return OSTicksToMicroseconds(OSGetSystemTime() - start) / 1000.0;
}

// Copies rows of 4-byte pixels into a texture from pixels laid out the way GL's unpack settings
// say, B and R swapped for GL_BGRA_EXT.
void writeImage(Texture& texture, GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, const void* pixels)
{
    if (!pixels || width <= 0 || height <= 0)
        return;
    ++layer->counts.uploads;
    layer->counts.uploadedPixels += static_cast<unsigned long long>(width) * height;
    OSTime start = OSGetSystemTime();
    waitFor(texture.usedIn);
    layer->counts.uploadWait += millisecondsSince(start);
    start = OSGetSystemTime();
    GX2Surface& surface = texture.texture.surface;
    uint32_t pitch = surface.pitch * 4;
    GLint rowLength = layer->unpackRowLength ? layer->unpackRowLength : width;
    uint32_t sourcePitch = rowLength * 4;
    sourcePitch = (sourcePitch + layer->unpackAlignment - 1) / layer->unpackAlignment * layer->unpackAlignment;
    auto* source = static_cast<const uint8_t*>(pixels) + layer->unpackSkipRows * sourcePitch + layer->unpackSkipPixels * 4;
    auto* target = static_cast<uint8_t*>(surface.image) + y * pitch + x * 4;
    for (GLsizei row = 0; row < height; ++row) {
        if (format == GL_BGRA_EXT) {
            const uint8_t* from = source + row * sourcePitch;
            uint8_t* to = target + row * pitch;
            for (GLsizei column = 0; column < width; ++column) {
                to[column * 4] = from[column * 4 + 2];
                to[column * 4 + 1] = from[column * 4 + 1];
                to[column * 4 + 2] = from[column * 4];
                to[column * 4 + 3] = from[column * 4 + 3];
            }
        } else
            memcpy(target + row * pitch, source + row * sourcePitch, width * 4);
    }
    layer->counts.uploadCopy += millisecondsSince(start);
    start = OSGetSystemTime();
    DCFlushRange(target, (height - 1) * pitch + width * 4);
    layer->counts.uploadFlush += millisecondsSince(start);
    texture.written = true;
}

bool currentTarget(Target& target)
{
    Framebuffer* framebuffer = layer->framebuffers.get(layer->framebuffer);
    if (!framebuffer)
        return false;
    target.color = layer->textures.get(framebuffer->color);
    if (!target.color || !ensureImage(*target.color, true))
        return false;
    target.width = target.color->texture.surface.width;
    target.height = target.color->texture.surface.height;
    Renderbuffer* depth = layer->renderbuffers.get(framebuffer->depth ? framebuffer->depth : framebuffer->stencil);
    if (depth && depth->hasStorage && depth->buffer.surface.width >= target.width && depth->buffer.surface.height >= target.height) {
        target.depth = depth;
        target.hasStencil = framebuffer->stencil;
    }
    return true;
}

void applyTarget(const Target& target)
{
    Applied& applied = layer->applied;
    Texture& color = *target.color;
    if (!color.colorBufferReady) {
        memset(&color.colorBuffer, 0, sizeof(color.colorBuffer));
        color.colorBuffer.surface = color.texture.surface;
        color.colorBuffer.viewNumSlices = 1;
        GX2InitColorBufferRegs(&color.colorBuffer);
        color.colorBufferReady = true;
    }
    if (applied.color != &color || applied.colorGeneration != color.generation) {
        GX2SetColorBuffer(&color.colorBuffer, GX2_RENDER_TARGET_0);
        applied.color = &color;
        applied.colorGeneration = color.generation;
    }
    if (target.depth && (applied.depth != target.depth || applied.depthGeneration != target.depth->generation)) {
        GX2SetDepthBuffer(&target.depth->buffer);
        applied.depth = target.depth;
        applied.depthGeneration = target.depth->generation;
    }
}

void applyViewport(const GLint (&viewport)[4])
{
    Applied& applied = layer->applied;
    if (!memcmp(applied.viewport, viewport, sizeof(viewport)))
        return;
    GX2SetViewport(viewport[0], viewport[1], viewport[2], viewport[3], 0.0f, 1.0f);
    memcpy(applied.viewport, viewport, sizeof(viewport));
}

void applyScissor(const Target& target, bool test, const GLint (&box)[4])
{
    uint32_t scissor[4] = { 0, 0, target.width, target.height };
    if (test) {
        GLint left = std::clamp<GLint>(box[0], 0, target.width);
        GLint top = std::clamp<GLint>(box[1], 0, target.height);
        GLint right = std::clamp<GLint>(box[0] + box[2], left, target.width);
        GLint bottom = std::clamp<GLint>(box[1] + box[3], top, target.height);
        scissor[0] = left;
        scissor[1] = top;
        scissor[2] = right - left;
        scissor[3] = bottom - top;
    }
    Applied& applied = layer->applied;
    if (!memcmp(applied.scissor, scissor, sizeof(scissor)))
        return;
    GX2SetScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
    memcpy(applied.scissor, scissor, sizeof(scissor));
}

void applyBlend(bool blend, const GLenum (&factors)[4], GX2ChannelMask channels)
{
    Applied& applied = layer->applied;
    if (applied.blend != blend) {
        GX2SetColorControl(GX2_LOGIC_OP_COPY, blend ? 0x01 : 0x00, FALSE, TRUE);
        applied.blend = blend;
    }
    if (blend && memcmp(applied.blendFactors, factors, sizeof(factors))) {
        GX2SetBlendControl(GX2_RENDER_TARGET_0, blendMode(factors[0]), blendMode(factors[1]), GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            blendMode(factors[2]), blendMode(factors[3]), GX2_BLEND_COMBINE_MODE_ADD);
        memcpy(applied.blendFactors, factors, sizeof(factors));
    }
    if (applied.channels != channels) {
        GX2SetTargetChannelMasks(channels, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA,
            GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA);
        applied.channels = channels;
    }
}

void applyDepthStencil(bool depthTest, bool depthWrite, GLenum depthFunc, bool stencilTest, GLenum stencilFunc, const GLenum (&ops)[3],
    uint32_t valueMask, uint32_t writeMask, uint32_t ref)
{
    Applied& applied = layer->applied;
    if (applied.depthTest != depthTest || applied.depthWrite != depthWrite || applied.depthFunc != depthFunc
        || applied.stencilTest != stencilTest || applied.stencilFunc != stencilFunc || memcmp(applied.stencilOps, ops, sizeof(ops))) {
        GX2CompareFunction stencilCompare = compareFunction(stencilFunc);
        GX2StencilFunction fail = stencilFunction(ops[0]);
        GX2StencilFunction depthFail = stencilFunction(ops[1]);
        GX2StencilFunction pass = stencilFunction(ops[2]);
        GX2SetDepthStencilControl(depthTest, depthWrite, compareFunction(depthFunc), stencilTest, FALSE, stencilCompare, pass, depthFail,
            fail, stencilCompare, pass, depthFail, fail);
        applied.depthTest = depthTest;
        applied.depthWrite = depthWrite;
        applied.depthFunc = depthFunc;
        applied.stencilTest = stencilTest;
        applied.stencilFunc = stencilFunc;
        memcpy(applied.stencilOps, ops, sizeof(ops));
    }
    uint32_t masks[3] = { valueMask & 0xff, writeMask & 0xff, ref & 0xff };
    if (stencilTest && memcmp(applied.stencilMasks, masks, sizeof(masks))) {
        GX2SetStencilMask(masks[0], masks[1], masks[2], masks[0], masks[1], masks[2]);
        memcpy(applied.stencilMasks, masks, sizeof(masks));
    }
}

void applyShaders(Loaded& loaded, const GX2FetchShader& fetch)
{
    Applied& applied = layer->applied;
    if (loaded.fresh) {
        invalidate(GX2_INVALIDATE_MODE_SHADER, loaded.vertex->program, loaded.vertex->size);
        invalidate(GX2_INVALIDATE_MODE_SHADER, loaded.pixel->program, loaded.pixel->size);
        loaded.fresh = false;
    }
    if (applied.fetchShader != &fetch) {
        GX2SetFetchShader(&fetch);
        applied.fetchShader = &fetch;
    }
    if (applied.vertexShader != loaded.vertex) {
        GX2SetVertexShader(loaded.vertex);
        applied.vertexShader = loaded.vertex;
    }
    if (applied.pixelShader != loaded.pixel) {
        GX2SetPixelShader(loaded.pixel);
        applied.pixelShader = loaded.pixel;
    }
}

void applyRegisters(const Program& program)
{
    Applied& applied = layer->applied;
    if (applied.registersOf == &program && applied.registerGeneration == program.registerGeneration)
        return;
    if (!program.vertexRegisters.empty())
        GX2SetVertexUniformReg(0, program.vertexRegisters.size(), program.vertexRegisters.data());
    if (!program.pixelRegisters.empty())
        GX2SetPixelUniformReg(0, program.pixelRegisters.size(), program.pixelRegisters.data());
    applied.registersOf = &program;
    applied.registerGeneration = program.registerGeneration;
}

// Makes a texture ready for the GPU to sample: out of the CPU's cache and the GPU's stale texture
// cache after a CPU write, out of the color cache after a draw into it.
void readyToSample(Texture& texture)
{
    GX2Surface& surface = texture.texture.surface;
    if (texture.drawn) {
        invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), surface.image,
            surface.imageSize);
        texture.drawn = false;
        texture.written = false;
    } else if (texture.written) {
        invalidate(GX2_INVALIDATE_MODE_TEXTURE, surface.image, surface.imageSize);
        texture.written = false;
    }
}

void applyTextures(const Program& program)
{
    Applied& applied = layer->applied;
    for (const SamplerSlot& slot : program.samplers) {
        Texture* texture = layer->textures.get(layer->units[slot.unit]);
        if (!texture || !texture->hasImage)
            texture = &layer->blank;
        readyToSample(*texture);
        prepareSampler(*texture);
        texture->usedIn = layer->batch;
        uint32_t location = std::min<uint32_t>(slot.location, 15);
        if (applied.textures[location] != &texture->texture) {
            GX2SetPixelTexture(&texture->texture, location);
            applied.textures[location] = &texture->texture;
            applied.samplerGenerations[location] = 0;
        }
        if (applied.samplerGenerations[location] != texture->samplerGeneration) {
            GX2SetPixelSampler(&texture->sampler, location);
            applied.samplerGenerations[location] = texture->samplerGeneration;
        }
    }
}

// The fetch shader for the attributes a vertex shader reads, as GL has them set up.
const GX2FetchShader* fetchShader(const std::vector<FetchKey>& key)
{
    for (auto& fetch : layer->fetches) {
        if (fetch->key == key)
            return &fetch->shader;
    }
    std::vector<GX2AttribStream> streams;
    for (const FetchKey& part : key) {
        GX2AttribStream stream {};
        stream.location = part.location;
        stream.buffer = part.location;
        stream.offset = part.offset;
        static const GX2AttribFormat formats[] = { GX2_ATTRIB_FORMAT_FLOAT_32, GX2_ATTRIB_FORMAT_FLOAT_32_32, GX2_ATTRIB_FORMAT_FLOAT_32_32_32,
            GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32 };
        static const uint32_t masks[] = { GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1),
            GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1),
            GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_1),
            GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W) };
        stream.format = formats[part.components - 1];
        stream.type = GX2_ATTRIB_INDEX_PER_VERTEX;
        stream.aluDivisor = 0;
        stream.mask = masks[part.components - 1];
        stream.endianSwap = GX2_ENDIAN_SWAP_DEFAULT;
        streams.push_back(stream);
    }
    auto fetch = std::make_unique<Fetch>();
    fetch->key = key;
    uint32_t size = GX2CalcFetchShaderSizeEx(streams.size(), GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    fetch->program = allocateGPU(size, GX2_SHADER_PROGRAM_ALIGNMENT);
    if (!fetch->program)
        return nullptr;
    GX2InitFetchShaderEx(&fetch->shader, static_cast<uint8_t*>(fetch->program), streams.size(), streams.data(),
        GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, fetch->program, size);
    layer->fetches.push_back(std::move(fetch));
    return &layer->fetches.back()->shader;
}

// Where each attribute the vertex shader reads comes from, for a draw of vertices up to end. Client
// memory gets copied into GPU memory for the one draw. Sets the attribute buffers and hands back the
// fetch shader, or nullptr when an attribute can't be read.
const GX2FetchShader* applyAttributes(const GX2VertexShader& shader, GLint end)
{
    std::vector<FetchKey> key;
    struct Source {
        uint32_t location;
        const uint8_t* base;
        uint32_t size;
        uint32_t stride;
    };
    std::vector<Source> sources;
    for (uint32_t index = 0; index < shader.attribVarCount; ++index) {
        uint32_t location = shader.attribVars[index].location;
        if (location >= kAttributes)
            continue;
        const Attribute& attribute = layer->attributes[location];
        if (!attribute.enabled)
            continue;
        if (attribute.type != GL_FLOAT || attribute.size < 1 || attribute.size > 4) {
            OSReport("GLESWiiU: attribute %u isn't 1 to 4 floats\n", location);
            return nullptr;
        }
        uint32_t stride = attribute.stride ? attribute.stride : attribute.size * 4;
        uint32_t needed = (end - 1) * stride + attribute.size * 4;
        const uint8_t* data;
        uint32_t available;
        if (attribute.buffer) {
            Buffer* buffer = layer->buffers.get(attribute.buffer);
            if (!buffer || !buffer->data || attribute.pointer + needed > buffer->size)
                return nullptr;
            if (buffer->written) {
                invalidate(GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER, buffer->data, buffer->size);
                buffer->written = false;
            }
            buffer->usedIn = layer->batch;
            data = static_cast<const uint8_t*>(buffer->data) + attribute.pointer;
            available = buffer->size - attribute.pointer;
        } else {
            void* copy = allocateGPU(needed, GX2_VERTEX_BUFFER_ALIGNMENT);
            if (!copy)
                return nullptr;
            memcpy(copy, reinterpret_cast<const void*>(attribute.pointer), needed);
            invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, copy, needed);
            release(copy, layer->batch);
            data = static_cast<const uint8_t*>(copy);
            available = needed;
        }
        // The buffer starts on a 64-byte boundary and the fetch shader reads from the offset in.
        uint32_t misalignment = reinterpret_cast<uintptr_t>(data) & 63;
        key.push_back({ location, static_cast<uint32_t>(attribute.size), misalignment });
        sources.push_back({ location, data - misalignment, available + misalignment, stride });
    }
    const GX2FetchShader* fetch = fetchShader(key);
    if (!fetch)
        return nullptr;
    for (const Source& source : sources)
        GX2SetAttribBuffer(source.location, source.size, source.stride, source.base);
    return fetch;
}

void skipDraw()
{
    ++layer->counts.skippedDraws;
}

void draw(GLenum mode, GLint first, GLsizei count)
{
    if (!layer || !layer->started)
        return;
    GX2PrimitiveMode primitive;
    if (!primitiveMode(mode, primitive)) {
        setError(GL_INVALID_ENUM);
        return;
    }
    if (first < 0 || count < 0) {
        setError(GL_INVALID_VALUE);
        return;
    }
    if (!count)
        return;
    ++layer->counts.draws;
    Program* program = layer->programs.get(layer->program);
    Target target;
    if (!program || !program->linked) {
        skipDraw();
        return;
    }
    if (!currentTarget(target)) {
        setError(GL_INVALID_FRAMEBUFFER_OPERATION);
        skipDraw();
        return;
    }
    if (!beginGPU()) {
        skipDraw();
        return;
    }
    const GX2FetchShader* fetch = applyAttributes(*program->loaded->vertex, first + count);
    if (!fetch) {
        endGPU();
        skipDraw();
        return;
    }
    applyTarget(target);
    applyViewport(layer->viewport);
    applyScissor(target, layer->scissorTest, layer->scissor);
    GX2ChannelMask channels = static_cast<GX2ChannelMask>((layer->colorMask[0] ? GX2_CHANNEL_MASK_R : 0)
        | (layer->colorMask[1] ? GX2_CHANNEL_MASK_G : 0) | (layer->colorMask[2] ? GX2_CHANNEL_MASK_B : 0)
        | (layer->colorMask[3] ? GX2_CHANNEL_MASK_A : 0));
    applyBlend(layer->blend, layer->blendFactors, channels);
    bool depthTest = layer->depthTest && target.depth;
    bool stencilTest = layer->stencilTest && target.hasStencil;
    applyDepthStencil(depthTest, depthTest && layer->depthMask, layer->depthFunc, stencilTest, layer->stencilFunc, layer->stencilOps,
        layer->stencilValueMask, layer->stencilWriteMask, layer->stencilRef);
    if (layer->applied.lineWidth != layer->lineWidth) {
        GX2SetLineWidth(layer->lineWidth);
        layer->applied.lineWidth = layer->lineWidth;
    }
    applyShaders(*program->loaded, *fetch);
    applyRegisters(*program);
    applyTextures(*program);
    GX2DrawEx(primitive, count, first, 1);
    target.color->drawn = true;
    target.color->usedIn = layer->batch;
    if (target.depth)
        target.depth->usedIn = layer->batch;
    endGPU();
}

void deleteTexture(GLuint name)
{
    Texture* texture = layer->textures.get(name);
    if (!texture)
        return;
    for (GLuint& unit : layer->units) {
        if (unit == name)
            unit = 0;
    }
    if (layer->applied.color == texture)
        layer->applied.color = nullptr;
    for (auto& applied : layer->applied.textures) {
        if (applied == &texture->texture)
            applied = nullptr;
    }
    release(texture->texture.surface.image, texture->usedIn);
    layer->textures.remove(name);
}

void deleteRenderbuffer(GLuint name)
{
    Renderbuffer* renderbuffer = layer->renderbuffers.get(name);
    if (!renderbuffer)
        return;
    if (layer->renderbuffer == name)
        layer->renderbuffer = 0;
    if (layer->applied.depth == renderbuffer)
        layer->applied.depth = nullptr;
    release(renderbuffer->buffer.surface.image, renderbuffer->usedIn);
    layer->renderbuffers.remove(name);
}

void deleteBuffer(GLuint name)
{
    Buffer* buffer = layer->buffers.get(name);
    if (!buffer)
        return;
    if (layer->arrayBuffer == name)
        layer->arrayBuffer = 0;
    for (auto& attribute : layer->attributes) {
        if (attribute.buffer == name)
            attribute.buffer = 0;
    }
    release(buffer->data, buffer->usedIn);
    layer->buffers.remove(name);
}

bool* capability(GLenum cap)
{
    switch (cap) {
    case GL_BLEND:
        return &layer->blend;
    case GL_SCISSOR_TEST:
        return &layer->scissorTest;
    case GL_STENCIL_TEST:
        return &layer->stencilTest;
    case GL_DEPTH_TEST:
        return &layer->depthTest;
    default:
        return nullptr;
    }
}

// A GL program for the layer's own use, made through GL like any other.
GLuint makeProgram(uint64_t vertexHash, uint64_t fragmentHash)
{
    GLuint program = layer->programs.add();
    GLuint vertex = layer->shaders.add();
    GLuint fragment = layer->shaders.add();
    Shader* vertexShader = layer->shaders.get(vertex);
    Shader* fragmentShader = layer->shaders.get(fragment);
    vertexShader->type = GL_VERTEX_SHADER;
    vertexShader->hash = vertexHash;
    vertexShader->compiled = true;
    fragmentShader->type = GL_FRAGMENT_SHADER;
    fragmentShader->hash = fragmentHash;
    fragmentShader->compiled = true;
    Program& made = *layer->programs.get(program);
    made.vertexShader = vertex;
    made.fragmentShader = fragment;
    linkProgram(made);
    return made.linked ? program : 0;
}

GLint uniformLocation(Program& program, const char* name)
{
    if (!program.linked || !name)
        return -1;
    std::string base = name;
    uint32_t element = 0;
    if (size_t bracket = base.find('['); bracket != std::string::npos) {
        element = strtoul(base.c_str() + bracket + 1, nullptr, 10);
        base.resize(bracket);
    }
    for (size_t index = 0; index < program.uniforms.size(); ++index) {
        const Uniform& uniform = program.uniforms[index];
        if (uniform.name == base && element < uniform.count && element < kElements)
            return index * kElements + element;
    }
    return -1;
}

// Draws the whole of one texture into another the same size, through the layer's copy program.
bool drawCopy(Texture& source, Texture& destination)
{
    Program* program = layer->programs.get(layer->copyProgram);
    if (!program || !program->linked || program->samplers.empty() || !source.hasImage || !ensureImage(destination, true))
        return false;
    if (!beginGPU())
        return false;
    const GX2VertexShader& vertexShader = *program->loaded->vertex;
    uint32_t location = vertexShader.attribVarCount ? vertexShader.attribVars[0].location : 0;
    const GX2FetchShader* fetch = fetchShader({ { location, 4, 0 } });
    if (!fetch) {
        endGPU();
        return false;
    }
    GX2SetAttribBuffer(location, 16 * sizeof(float), 4 * sizeof(float), layer->copyQuad);
    Target target;
    target.color = &destination;
    target.width = destination.texture.surface.width;
    target.height = destination.texture.surface.height;
    applyTarget(target);
    GLint whole[4] = { 0, 0, static_cast<GLint>(target.width), static_cast<GLint>(target.height) };
    applyViewport(whole);
    applyScissor(target, false, whole);
    applyBlend(false, layer->blendFactors, GX2_CHANNEL_MASK_RGBA);
    static const GLenum keep[3] = { GL_KEEP, GL_KEEP, GL_KEEP };
    applyDepthStencil(false, false, GL_ALWAYS, false, GL_ALWAYS, keep, 0xff, 0, 0);
    applyShaders(*program->loaded, *fetch);
    applyRegisters(*program);
    readyToSample(source);
    uint32_t slot = std::min<uint32_t>(program->samplers.front().location, 15);
    GX2SetPixelTexture(&source.texture, slot);
    GX2SetPixelSampler(&layer->copySampler, slot);
    // Neither is GL's, so the next draw sets that slot again.
    layer->applied.textures[slot] = nullptr;
    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_FAN, 4, 0, 1);
    ++layer->counts.draws;
    destination.drawn = true;
    destination.usedIn = source.usedIn = layer->batch;
    endGPU();
    return true;
}

// A tiled texture the CPU is about to write into: what it holds goes into a new linear image
// first, copied there by the GPU.
bool untile(Texture& texture)
{
    ++layer->counts.gpuWaits;
    Texture linear;
    if (!allocateImage(linear, texture.width, texture.height, false))
        return false;
    if (!drawCopy(texture, linear)) {
        freeGPU(linear.texture.surface.image);
        return false;
    }
    finishGPU();
    DCInvalidateRange(linear.texture.surface.image, linear.texture.surface.imageSize);
    release(texture.texture.surface.image, texture.usedIn);
    texture.texture = linear.texture;
    texture.tiled = false;
    texture.colorBufferReady = false;
    texture.written = texture.drawn = false;
    texture.usedIn = 0;
    ++texture.generation;
    return true;
}

// glClear as a quad over the whole framebuffer, through the layer's clear program.
void clear(GLbitfield mask)
{
    Target target;
    if (!currentTarget(target)) {
        setError(GL_INVALID_FRAMEBUFFER_OPERATION);
        return;
    }
    Program* program = layer->programs.get(layer->clearProgram);
    if (!program || !program->linked) {
        skipDraw();
        return;
    }
    bool color = mask & GL_COLOR_BUFFER_BIT;
    bool depth = (mask & GL_DEPTH_BUFFER_BIT) && target.depth && layer->depthMask;
    bool stencil = (mask & GL_STENCIL_BUFFER_BIT) && target.hasStencil && (layer->stencilWriteMask & 0xff);
    if (!color && !depth && !stencil)
        return;
    if (!beginGPU()) {
        skipDraw();
        return;
    }
    setUniform(*program, layer->clearColorLocation, 1, layer->clearColor, 4, false);
    GLfloat clipDepth = std::clamp(layer->clearDepth, 0.0f, 1.0f) * 2 - 1;
    setUniform(*program, layer->clearDepthLocation, 1, &clipDepth, 1, false);
    const GX2VertexShader& vertexShader = *program->loaded->vertex;
    uint32_t location = vertexShader.attribVarCount ? vertexShader.attribVars[0].location : 0;
    const GX2FetchShader* fetch = fetchShader({ { location, 2, 0 } });
    if (!fetch) {
        endGPU();
        skipDraw();
        return;
    }
    GX2SetAttribBuffer(location, 8 * sizeof(float), 2 * sizeof(float), layer->clearQuad);

    applyTarget(target);
    GLint whole[4] = { 0, 0, static_cast<GLint>(target.width), static_cast<GLint>(target.height) };
    applyViewport(whole);
    applyScissor(target, layer->scissorTest, layer->scissor);
    GX2ChannelMask channels = static_cast<GX2ChannelMask>(color ? (layer->colorMask[0] ? GX2_CHANNEL_MASK_R : 0)
        | (layer->colorMask[1] ? GX2_CHANNEL_MASK_G : 0) | (layer->colorMask[2] ? GX2_CHANNEL_MASK_B : 0)
        | (layer->colorMask[3] ? GX2_CHANNEL_MASK_A : 0) : 0);
    applyBlend(false, layer->blendFactors, channels);
    static const GLenum replace[3] = { GL_REPLACE, GL_REPLACE, GL_REPLACE };
    applyDepthStencil(depth, depth, GL_ALWAYS, stencil, GL_ALWAYS, replace, 0xff, layer->stencilWriteMask, layer->clearStencil);
    applyShaders(*program->loaded, *fetch);
    applyRegisters(*program);
    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_FAN, 4, 0, 1);
    ++layer->counts.draws;
    if (color) {
        target.color->drawn = true;
        target.color->usedIn = layer->batch;
    }
    if (target.depth)
        target.depth->usedIn = layer->batch;
    endGPU();
}

} // namespace

namespace WebCore::GLESWiiU {

bool initialize(const GPU& gpu)
{
    if (layer)
        return true;
    gpuMemory.peak = gpuMemory.held;
    const unsigned char* cache = wiiuShaderCache;
    if (memcmp(cache, "GLSC", 4)) {
        OSReport("GLESWiiU: the shader cache doesn't start the way it should\n");
        return false;
    }
    auto made = std::make_unique<Layer>();
    made->gpu = gpu;
    made->cache = cache;
    made->cacheEntries = readBig32(cache + 4);
    made->context = static_cast<GX2ContextState*>(allocateGPU(sizeof(GX2ContextState), GX2_CONTEXT_STATE_ALIGNMENT));
    made->clearQuad = allocateGPU(8 * sizeof(float), GX2_VERTEX_BUFFER_ALIGNMENT);
    made->copyQuad = allocateGPU(16 * sizeof(float), GX2_VERTEX_BUFFER_ALIGNMENT);
    if (!made->context || !made->clearQuad || !made->copyQuad) {
        OSReport("GLESWiiU: no room to start\n");
        for (void* block : { static_cast<void*>(made->context), made->clearQuad, made->copyQuad }) {
            if (block)
                freeGPU(block);
        }
        return false;
    }
    layer = made.release();
    static const float quad[8] = { -1, -1, 1, -1, 1, 1, -1, 1 };
    memcpy(layer->clearQuad, quad, sizeof(quad));
    // Clip space and texture coordinates, a texture's first row at the first row drawn.
    static const float copyQuad[16] = { -1, -1, 0, 0, 1, -1, 1, 0, 1, 1, 1, 1, -1, 1, 0, 1 };
    memcpy(layer->copyQuad, copyQuad, sizeof(copyQuad));
    GX2InitSampler(&layer->copySampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);

    // The blank texture: one transparent black texel.
    allocateImage(layer->blank, 1, 1, false);
    if (layer->blank.hasImage) {
        memset(layer->blank.texture.surface.image, 0, layer->blank.texture.surface.imageSize);
        DCFlushRange(layer->blank.texture.surface.image, layer->blank.texture.surface.imageSize);
        layer->blank.written = true;
    }

    // The layer's context state, set up with the GL defaults the draws count on.
    gpu.lock(gpu.context);
    GX2SetupContextStateEx(layer->context, TRUE);
    GX2SetContextState(layer->context);
    layer->contextCurrent = true;
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetAlphaToMask(FALSE, GX2_ALPHA_TO_MASK_MODE_NON_DITHERED);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x00, FALSE, TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA,
        GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA);
    GX2SetDepthStencilControl(FALSE, FALSE, GX2_COMPARE_FUNC_LESS, FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS, GX2_STENCIL_FUNCTION_KEEP,
        GX2_STENCIL_FUNCTION_KEEP, GX2_STENCIL_FUNCTION_KEEP, GX2_COMPARE_FUNC_ALWAYS, GX2_STENCIL_FUNCTION_KEEP,
        GX2_STENCIL_FUNCTION_KEEP, GX2_STENCIL_FUNCTION_KEEP);
    GX2SetLineWidth(1.0f);
    invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, layer->clearQuad, 8 * sizeof(float));
    invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, layer->copyQuad, 16 * sizeof(float));
    gpu.unlock(gpu.context);
    layer->applied.depthFunc = GL_LESS;
    layer->applied.stencilFunc = GL_ALWAYS;
    for (GLenum& op : layer->applied.stencilOps)
        op = GL_KEEP;
    layer->applied.lineWidth = 1;
    layer->started = true;

    layer->clearProgram = makeProgram(0, 0);
    if (Program* program = layer->programs.get(layer->clearProgram)) {
        layer->clearColorLocation = uniformLocation(*program, "u_color");
        layer->clearDepthLocation = uniformLocation(*program, "u_depth");
    } else
        OSReport("GLESWiiU: the shader cache has no clear program, so glClear won't do anything\n");
    layer->copyProgram = makeProgram(0, 1);
    if (!layer->copyProgram)
        OSReport("GLESWiiU: the shader cache has no copy program, so a tiled framebuffer won't read back\n");
    OSReport("GLESWiiU: %u programs in the shader cache\n", layer->cacheEntries);
    return true;
}

void shutdown()
{
    if (!layer)
        return;
    glFinish();
    layer->textures.each([](Texture& texture) {
        if (texture.texture.surface.image)
            freeGPU(texture.texture.surface.image);
    });
    layer->renderbuffers.each([](Renderbuffer& renderbuffer) {
        if (renderbuffer.buffer.surface.image)
            freeGPU(renderbuffer.buffer.surface.image);
    });
    layer->buffers.each([](Buffer& buffer) {
        if (buffer.data)
            freeGPU(buffer.data);
    });
    for (auto& fetch : layer->fetches)
        freeGPU(fetch->program);
    for (auto& entry : layer->loaded) {
        freeGPU(entry.second.vertex->program);
        freeGPU(entry.second.pixel->program);
        free(entry.second.vertex);
        free(entry.second.pixel);
    }
    for (auto& entry : layer->retiring)
        freeGPU(entry.second);
    if (layer->blank.texture.surface.image)
        freeGPU(layer->blank.texture.surface.image);
    if (layer->readback.texture.surface.image)
        freeGPU(layer->readback.texture.surface.image);
    freeGPU(layer->clearQuad);
    freeGPU(layer->copyQuad);
    freeGPU(layer->context);
    delete layer;
    layer = nullptr;
}

Counts counts()
{
    Counts counts = layer ? layer->counts : Counts { };
    counts.memory = gpuMemory.held;
    counts.peakMemory = gpuMemory.peak;
    return counts;
}

const GX2Texture* texture(unsigned name)
{
    Texture* found = layer ? layer->textures.get(name) : nullptr;
    return found && found->hasImage ? &found->texture : nullptr;
}

unsigned char* textureMemory(unsigned name, unsigned& pitch)
{
    Texture* texture = layer ? layer->textures.get(name) : nullptr;
    if (!texture || !texture->width)
        return nullptr;
    OSTime start = OSGetSystemTime();
    bool ready;
    if (texture->hasImage && texture->tiled)
        ready = untile(*texture);
    else {
        ready = ensureImage(*texture, false);
        if (ready)
            waitFor(texture->usedIn);
    }
    layer->counts.uploadWait += millisecondsSince(start);
    if (!ready) {
        setError(GL_OUT_OF_MEMORY);
        return nullptr;
    }
    pitch = texture->texture.surface.pitch * 4;
    return static_cast<unsigned char*>(texture->texture.surface.image);
}

void textureWritten(unsigned name, int x, int y, int width, int height, bool flush)
{
    Texture* texture = layer ? layer->textures.get(name) : nullptr;
    if (!texture || !texture->hasImage || texture->tiled || x < 0 || y < 0 || width <= 0 || height <= 0
        || static_cast<uint32_t>(x + width) > texture->width || static_cast<uint32_t>(y + height) > texture->height)
        return;
    ++layer->counts.uploads;
    ++layer->counts.inPlaceUploads;
    layer->counts.uploadedPixels += static_cast<unsigned long long>(width) * height;
    if (flush) {
        OSTime start = OSGetSystemTime();
        uint32_t pitch = texture->texture.surface.pitch * 4;
        DCFlushRange(static_cast<uint8_t*>(texture->texture.surface.image) + y * pitch + x * 4, (height - 1) * pitch + width * 4);
        layer->counts.uploadFlush += millisecondsSince(start);
    }
    texture->written = true;
}

} // namespace WebCore::GLESWiiU

extern "C" {

void glActiveTexture(GLenum texture)
{
    if (texture < GL_TEXTURE0 || texture >= GL_TEXTURE0 + kTextureUnits) {
        setError(GL_INVALID_ENUM);
        return;
    }
    layer->activeUnit = texture - GL_TEXTURE0;
}

void glAttachShader(GLuint programName, GLuint shaderName)
{
    Program* program = layer->programs.get(programName);
    Shader* shader = layer->shaders.get(shaderName);
    if (!program || !shader) {
        setError(GL_INVALID_VALUE);
        return;
    }
    (shader->type == GL_VERTEX_SHADER ? program->vertexShader : program->fragmentShader) = shaderName;
}

void glBindBuffer(GLenum target, GLuint buffer)
{
    if (target == GL_ARRAY_BUFFER)
        layer->arrayBuffer = buffer;
    else if (target != GL_ELEMENT_ARRAY_BUFFER)
        setError(GL_INVALID_ENUM);
}

void glBindFramebuffer(GLenum target, GLuint framebuffer)
{
    if (target != GL_FRAMEBUFFER) {
        setError(GL_INVALID_ENUM);
        return;
    }
    layer->framebuffer = framebuffer;
}

void glBindRenderbuffer(GLenum target, GLuint renderbuffer)
{
    if (target != GL_RENDERBUFFER) {
        setError(GL_INVALID_ENUM);
        return;
    }
    layer->renderbuffer = renderbuffer;
}

void glBindTexture(GLenum target, GLuint texture)
{
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_EXTERNAL_OES) {
        setError(GL_INVALID_ENUM);
        return;
    }
    layer->units[layer->activeUnit] = texture;
}

void glBlendFunc(GLenum sfactor, GLenum dfactor)
{
    glBlendFuncSeparate(sfactor, dfactor, sfactor, dfactor);
}

void glBlendFuncSeparate(GLenum sfactorRGB, GLenum dfactorRGB, GLenum sfactorAlpha, GLenum dfactorAlpha)
{
    layer->blendFactors[0] = sfactorRGB;
    layer->blendFactors[1] = dfactorRGB;
    layer->blendFactors[2] = sfactorAlpha;
    layer->blendFactors[3] = dfactorAlpha;
}

void glBufferData(GLenum target, GLsizeiptr size, const void* data, GLenum)
{
    if (target != GL_ARRAY_BUFFER)
        return;
    Buffer* buffer = layer->buffers.get(layer->arrayBuffer);
    if (!buffer || size < 0) {
        setError(buffer ? GL_INVALID_VALUE : GL_INVALID_OPERATION);
        return;
    }
    // New storage every time, so draws the GPU hasn't done yet keep reading the old contents.
    release(buffer->data, buffer->usedIn);
    buffer->data = allocateGPU(size, GX2_VERTEX_BUFFER_ALIGNMENT);
    buffer->size = buffer->data ? size : 0;
    buffer->usedIn = 0;
    if (!buffer->data) {
        setError(GL_OUT_OF_MEMORY);
        return;
    }
    if (data)
        memcpy(buffer->data, data, size);
    DCFlushRange(buffer->data, buffer->size);
    buffer->written = true;
}

void glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data)
{
    if (target != GL_ARRAY_BUFFER)
        return;
    Buffer* buffer = layer->buffers.get(layer->arrayBuffer);
    if (!buffer || offset < 0 || size < 0 || static_cast<uint32_t>(offset + size) > buffer->size) {
        setError(buffer ? GL_INVALID_VALUE : GL_INVALID_OPERATION);
        return;
    }
    if (!retired(buffer->usedIn)) {
        // The GPU still has draws to do from it, so the change goes into a copy.
        void* copy = allocateGPU(buffer->size, GX2_VERTEX_BUFFER_ALIGNMENT);
        if (!copy) {
            setError(GL_OUT_OF_MEMORY);
            return;
        }
        memcpy(copy, buffer->data, buffer->size);
        release(buffer->data, buffer->usedIn);
        buffer->data = copy;
        buffer->usedIn = 0;
    }
    memcpy(static_cast<uint8_t*>(buffer->data) + offset, data, size);
    DCFlushRange(static_cast<uint8_t*>(buffer->data) + offset, size);
    buffer->written = true;
}

GLenum glCheckFramebufferStatus(GLenum)
{
    Target target;
    return currentTarget(target) ? GL_FRAMEBUFFER_COMPLETE : GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
}

void glClear(GLbitfield mask)
{
    if (layer && layer->started)
        clear(mask);
}

void glClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha)
{
    layer->clearColor[0] = std::clamp(red, 0.0f, 1.0f);
    layer->clearColor[1] = std::clamp(green, 0.0f, 1.0f);
    layer->clearColor[2] = std::clamp(blue, 0.0f, 1.0f);
    layer->clearColor[3] = std::clamp(alpha, 0.0f, 1.0f);
}

void glClearDepthf(GLfloat depth)
{
    layer->clearDepth = depth;
}

void glClearStencil(GLint s)
{
    layer->clearStencil = s;
}

void glColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha)
{
    layer->colorMask[0] = red;
    layer->colorMask[1] = green;
    layer->colorMask[2] = blue;
    layer->colorMask[3] = alpha;
}

void glCompileShader(GLuint shaderName)
{
    Shader* shader = layer->shaders.get(shaderName);
    if (!shader) {
        setError(GL_INVALID_VALUE);
        return;
    }
    // Compiled ahead of time; linking finds out whether the cache has it.
    shader->hash = fnv1a64(shader->source.data(), shader->source.size());
    shader->compiled = true;
}

void glCopyTexSubImage2D(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei)
{
    OSReport("GLESWiiU: glCopyTexSubImage2D isn't there\n");
    setError(GL_INVALID_OPERATION);
}

GLuint glCreateProgram(void)
{
    return layer->programs.add();
}

GLuint glCreateShader(GLenum type)
{
    if (type != GL_VERTEX_SHADER && type != GL_FRAGMENT_SHADER) {
        setError(GL_INVALID_ENUM);
        return 0;
    }
    GLuint name = layer->shaders.add();
    layer->shaders.get(name)->type = type;
    return name;
}

void glDeleteBuffers(GLsizei n, const GLuint* buffers)
{
    for (GLsizei index = 0; index < n; ++index)
        deleteBuffer(buffers[index]);
}

void glDeleteFramebuffers(GLsizei n, const GLuint* framebuffers)
{
    for (GLsizei index = 0; index < n; ++index) {
        if (layer->framebuffer == framebuffers[index])
            layer->framebuffer = 0;
        layer->framebuffers.remove(framebuffers[index]);
    }
}

void glDeleteProgram(GLuint program)
{
    if (!program)
        return;
    if (layer->program == program)
        layer->program = 0;
    if (layer->applied.registersOf == layer->programs.get(program))
        layer->applied.registersOf = nullptr;
    layer->programs.remove(program);
}

void glDeleteRenderbuffers(GLsizei n, const GLuint* renderbuffers)
{
    for (GLsizei index = 0; index < n; ++index)
        deleteRenderbuffer(renderbuffers[index]);
}

void glDeleteShader(GLuint shader)
{
    layer->shaders.remove(shader);
}

void glDeleteTextures(GLsizei n, const GLuint* textures)
{
    for (GLsizei index = 0; index < n; ++index)
        deleteTexture(textures[index]);
}

void glDepthFunc(GLenum func)
{
    layer->depthFunc = func;
}

void glDepthMask(GLboolean flag)
{
    layer->depthMask = flag;
}

void glDetachShader(GLuint programName, GLuint shader)
{
    Program* program = layer->programs.get(programName);
    if (!program)
        return;
    if (program->vertexShader == shader)
        program->vertexShader = 0;
    if (program->fragmentShader == shader)
        program->fragmentShader = 0;
}

void glDisable(GLenum cap)
{
    if (bool* flag = capability(cap))
        *flag = false;
}

void glDisableVertexAttribArray(GLuint index)
{
    if (index < kAttributes)
        layer->attributes[index].enabled = false;
}

void glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    draw(mode, first, count);
}

void glEnable(GLenum cap)
{
    if (bool* flag = capability(cap))
        *flag = true;
}

void glEnableVertexAttribArray(GLuint index)
{
    if (index < kAttributes)
        layer->attributes[index].enabled = true;
}

void glFinish(void)
{
    if (layer && layer->started)
        finishGPU();
}

void glFlush(void)
{
    if (layer && layer->started)
        flush();
}

void glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum, GLuint renderbuffer)
{
    Framebuffer* framebuffer = layer->framebuffers.get(layer->framebuffer);
    if (target != GL_FRAMEBUFFER || !framebuffer) {
        setError(GL_INVALID_OPERATION);
        return;
    }
    if (attachment == GL_DEPTH_ATTACHMENT)
        framebuffer->depth = renderbuffer;
    else if (attachment == GL_STENCIL_ATTACHMENT)
        framebuffer->stencil = renderbuffer;
    else
        setError(GL_INVALID_ENUM);
}

void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum, GLuint texture, GLint)
{
    Framebuffer* framebuffer = layer->framebuffers.get(layer->framebuffer);
    if (target != GL_FRAMEBUFFER || !framebuffer || attachment != GL_COLOR_ATTACHMENT0) {
        setError(GL_INVALID_OPERATION);
        return;
    }
    framebuffer->color = texture;
}

void glGenBuffers(GLsizei n, GLuint* buffers)
{
    for (GLsizei index = 0; index < n; ++index)
        buffers[index] = layer->buffers.add();
}

void glGenFramebuffers(GLsizei n, GLuint* framebuffers)
{
    for (GLsizei index = 0; index < n; ++index)
        framebuffers[index] = layer->framebuffers.add();
}

void glGenRenderbuffers(GLsizei n, GLuint* renderbuffers)
{
    for (GLsizei index = 0; index < n; ++index)
        renderbuffers[index] = layer->renderbuffers.add();
}

void glGenTextures(GLsizei n, GLuint* textures)
{
    for (GLsizei index = 0; index < n; ++index)
        textures[index] = layer->textures.add();
}

GLint glGetAttribLocation(GLuint programName, const GLchar* name)
{
    Program* program = layer->programs.get(programName);
    if (!program || !program->linked || !name)
        return -1;
    const GX2VertexShader& shader = *program->loaded->vertex;
    for (uint32_t index = 0; index < shader.attribVarCount; ++index) {
        if (!strcmp(shader.attribVars[index].name, name))
            return shader.attribVars[index].location;
    }
    return -1;
}

GLenum glGetError(void)
{
    if (!layer)
        return GL_NO_ERROR;
    GLenum error = layer->error;
    layer->error = GL_NO_ERROR;
    return error;
}

void glGetIntegerv(GLenum pname, GLint* data)
{
    switch (pname) {
    case GL_VIEWPORT:
        memcpy(data, layer->viewport, sizeof(layer->viewport));
        return;
    case GL_SCISSOR_BOX:
        memcpy(data, layer->scissor, sizeof(layer->scissor));
        return;
    case GL_MAX_TEXTURE_SIZE:
        *data = kMaxTextureSize;
        return;
    case GL_MAX_VIEWPORT_DIMS:
        data[0] = data[1] = kMaxTextureSize;
        return;
    case GL_MAX_TEXTURE_IMAGE_UNITS:
        *data = kTextureUnits;
        return;
    case GL_MAX_VERTEX_ATTRIBS:
        *data = kAttributes;
        return;
    case GL_ACTIVE_TEXTURE:
        *data = GL_TEXTURE0 + layer->activeUnit;
        return;
    case GL_TEXTURE_BINDING_2D:
        *data = layer->units[layer->activeUnit];
        return;
    case GL_CURRENT_PROGRAM:
        *data = layer->program;
        return;
    case GL_FRAMEBUFFER_BINDING:
        *data = layer->framebuffer;
        return;
    case GL_RENDERBUFFER_BINDING:
        *data = layer->renderbuffer;
        return;
    case GL_ARRAY_BUFFER_BINDING:
        *data = layer->arrayBuffer;
        return;
    case GL_UNPACK_ALIGNMENT:
        *data = layer->unpackAlignment;
        return;
    case GL_PACK_ALIGNMENT:
        *data = layer->packAlignment;
        return;
    default:
        *data = 0;
        setError(GL_INVALID_ENUM);
        return;
    }
}

void glGetProgramInfoLog(GLuint programName, GLsizei bufSize, GLsizei* length, GLchar* infoLog)
{
    Program* program = layer->programs.get(programName);
    std::string log = program ? program->log : std::string();
    GLsizei written = bufSize > 0 ? std::min<GLsizei>(log.size(), bufSize - 1) : 0;
    if (bufSize > 0) {
        memcpy(infoLog, log.data(), written);
        infoLog[written] = 0;
    }
    if (length)
        *length = written;
}

void glGetProgramiv(GLuint programName, GLenum pname, GLint* params)
{
    Program* program = layer->programs.get(programName);
    if (!program) {
        setError(GL_INVALID_VALUE);
        return;
    }
    if (pname == GL_LINK_STATUS)
        *params = program->linked;
    else if (pname == GL_INFO_LOG_LENGTH)
        *params = program->log.empty() ? 0 : program->log.size() + 1;
    else if (pname == GL_DELETE_STATUS)
        *params = GL_FALSE;
    else
        setError(GL_INVALID_ENUM);
}

void glGetShaderInfoLog(GLuint, GLsizei bufSize, GLsizei* length, GLchar* infoLog)
{
    if (bufSize > 0)
        infoLog[0] = 0;
    if (length)
        *length = 0;
}

void glGetShaderiv(GLuint shaderName, GLenum pname, GLint* params)
{
    Shader* shader = layer->shaders.get(shaderName);
    if (!shader) {
        setError(GL_INVALID_VALUE);
        return;
    }
    if (pname == GL_COMPILE_STATUS)
        *params = shader->compiled;
    else if (pname == GL_SHADER_SOURCE_LENGTH)
        *params = shader->source.size() + 1;
    else if (pname == GL_INFO_LOG_LENGTH || pname == GL_DELETE_STATUS)
        *params = 0;
    else
        setError(GL_INVALID_ENUM);
}

const GLubyte* glGetString(GLenum name)
{
    switch (name) {
    case GL_VENDOR:
        return reinterpret_cast<const GLubyte*>("WebKit");
    case GL_RENDERER:
        return reinterpret_cast<const GLubyte*>("GX2");
    case GL_VERSION:
        return reinterpret_cast<const GLubyte*>("OpenGL ES 2.0");
    case GL_SHADING_LANGUAGE_VERSION:
        return reinterpret_cast<const GLubyte*>("OpenGL ES GLSL ES 1.00");
    case GL_EXTENSIONS:
        return reinterpret_cast<const GLubyte*>("GL_OES_texture_npot GL_EXT_unpack_subimage GL_EXT_texture_format_BGRA8888 GL_OES_packed_depth_stencil");
    default:
        setError(GL_INVALID_ENUM);
        return nullptr;
    }
}

GLint glGetUniformLocation(GLuint programName, const GLchar* name)
{
    Program* program = layer->programs.get(programName);
    if (!program) {
        setError(GL_INVALID_VALUE);
        return -1;
    }
    return uniformLocation(*program, name);
}

GLboolean glIsEnabled(GLenum cap)
{
    bool* flag = capability(cap);
    return flag && *flag;
}

void glLineWidth(GLfloat width)
{
    layer->lineWidth = std::max(width, 1.0f);
}

void glLinkProgram(GLuint programName)
{
    Program* program = layer->programs.get(programName);
    if (!program) {
        setError(GL_INVALID_VALUE);
        return;
    }
    if (layer->applied.registersOf == program)
        layer->applied.registersOf = nullptr;
    linkProgram(*program);
}

void glPixelStorei(GLenum pname, GLint param)
{
    switch (pname) {
    case GL_UNPACK_ALIGNMENT:
        layer->unpackAlignment = param == 1 || param == 2 || param == 4 || param == 8 ? param : 4;
        return;
    case GL_PACK_ALIGNMENT:
        layer->packAlignment = param == 1 || param == 2 || param == 4 || param == 8 ? param : 4;
        return;
    case GL_UNPACK_ROW_LENGTH_EXT:
        layer->unpackRowLength = std::max(param, 0);
        return;
    case GL_UNPACK_SKIP_ROWS_EXT:
        layer->unpackSkipRows = std::max(param, 0);
        return;
    case GL_UNPACK_SKIP_PIXELS_EXT:
        layer->unpackSkipPixels = std::max(param, 0);
        return;
    default:
        setError(GL_INVALID_ENUM);
        return;
    }
}

void glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels)
{
    Target target;
    if (!currentTarget(target)) {
        setError(GL_INVALID_FRAMEBUFFER_OPERATION);
        return;
    }
    if (format != GL_RGBA || type != GL_UNSIGNED_BYTE) {
        setError(GL_INVALID_ENUM);
        return;
    }
    GLint left = std::clamp<GLint>(x, 0, target.width);
    GLint top = std::clamp<GLint>(y, 0, target.height);
    GLint right = std::clamp<GLint>(x + width, left, target.width);
    GLint bottom = std::clamp<GLint>(y + height, top, target.height);
    // A tiled framebuffer gets read through a linear copy the GPU makes of it.
    Texture* from = target.color;
    if (from->tiled) {
        Texture& readback = layer->readback;
        if (readback.width != target.width || readback.height != target.height) {
            allocateImage(readback, 0, 0, false);
            readback.width = target.width;
            readback.height = target.height;
        }
        if (!ensureImage(readback, false) || !drawCopy(*from, readback)) {
            setError(GL_OUT_OF_MEMORY);
            return;
        }
        from = &readback;
    }
    if (from->drawn && beginGPU()) {
        invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER, from->texture.surface.image, from->texture.surface.imageSize);
        from->drawn = false;
        endGPU();
    }
    finishGPU();
    GX2Surface& surface = from->texture.surface;
    uint32_t pitch = surface.pitch * 4;
    uint32_t rowBytes = width * 4;
    rowBytes = (rowBytes + layer->packAlignment - 1) / layer->packAlignment * layer->packAlignment;
    DCInvalidateRange(static_cast<uint8_t*>(surface.image) + top * pitch, (bottom - top) * pitch);
    for (GLint row = top; row < bottom; ++row) {
        memcpy(static_cast<uint8_t*>(pixels) + (row - y) * rowBytes + (left - x) * 4,
            static_cast<const uint8_t*>(surface.image) + row * pitch + left * 4, (right - left) * 4);
    }
}

void glRenderbufferStorage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height)
{
    Renderbuffer* renderbuffer = layer->renderbuffers.get(layer->renderbuffer);
    if (target != GL_RENDERBUFFER || !renderbuffer) {
        setError(GL_INVALID_OPERATION);
        return;
    }
    if (internalformat != GL_DEPTH24_STENCIL8_OES && internalformat != GL_STENCIL_INDEX8 && internalformat != GL_DEPTH_COMPONENT16) {
        setError(GL_INVALID_ENUM);
        return;
    }
    if (width <= 0 || height <= 0 || width > kMaxTextureSize || height > kMaxTextureSize) {
        setError(GL_INVALID_VALUE);
        return;
    }
    release(renderbuffer->buffer.surface.image, renderbuffer->usedIn);
    renderbuffer->usedIn = 0;
    ++renderbuffer->generation;
    GX2DepthBuffer& buffer = renderbuffer->buffer;
    memset(&buffer, 0, sizeof(buffer));
    buffer.surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    buffer.surface.width = width;
    buffer.surface.height = height;
    buffer.surface.depth = 1;
    buffer.surface.mipLevels = 1;
    buffer.surface.format = GX2_SURFACE_FORMAT_UNORM_R24_X8;
    buffer.surface.aa = GX2_AA_MODE1X;
    buffer.surface.use = GX2_SURFACE_USE_DEPTH_BUFFER;
    buffer.surface.tileMode = GX2_TILE_MODE_DEFAULT;
    buffer.viewNumSlices = 1;
    buffer.depthClear = 1.0f;
    GX2CalcSurfaceSizeAndAlignment(&buffer.surface);
    GX2InitDepthBufferRegs(&buffer);
    GX2InitDepthBufferHiZEnable(&buffer, FALSE);
    buffer.surface.image = allocateGPU(buffer.surface.imageSize, buffer.surface.alignment);
    renderbuffer->hasStorage = buffer.surface.image;
    if (!renderbuffer->hasStorage) {
        OSReport("GLESWiiU: no room for a %dx%d depth buffer\n", width, height);
        setError(GL_OUT_OF_MEMORY);
        return;
    }
}

void glScissor(GLint x, GLint y, GLsizei width, GLsizei height)
{
    layer->scissor[0] = x;
    layer->scissor[1] = y;
    layer->scissor[2] = std::max(width, 0);
    layer->scissor[3] = std::max(height, 0);
}

void glShaderSource(GLuint shaderName, GLsizei count, const GLchar* const* string, const GLint* length)
{
    Shader* shader = layer->shaders.get(shaderName);
    if (!shader) {
        setError(GL_INVALID_VALUE);
        return;
    }
    shader->source.clear();
    shader->compiled = false;
    for (GLsizei index = 0; index < count; ++index) {
        if (length && length[index] >= 0)
            shader->source.append(string[index], length[index]);
        else
            shader->source.append(string[index]);
    }
}

void glStencilFunc(GLenum func, GLint ref, GLuint mask)
{
    layer->stencilFunc = func;
    layer->stencilRef = ref;
    layer->stencilValueMask = mask;
}

void glStencilMask(GLuint mask)
{
    layer->stencilWriteMask = mask;
}

void glStencilOp(GLenum fail, GLenum zfail, GLenum zpass)
{
    layer->stencilOps[0] = fail;
    layer->stencilOps[1] = zfail;
    layer->stencilOps[2] = zpass;
}

void glTexImage2D(GLenum target, GLint level, GLint, GLsizei width, GLsizei height, GLint, GLenum format, GLenum type, const void* pixels)
{
    Texture* texture = boundTexture();
    if (target != GL_TEXTURE_2D || level || !texture) {
        setError(GL_INVALID_OPERATION);
        return;
    }
    if ((format != GL_RGBA && format != GL_BGRA_EXT) || type != GL_UNSIGNED_BYTE) {
        OSReport("GLESWiiU: textures are 32-bit RGBA or BGRA only\n");
        setError(GL_INVALID_ENUM);
        return;
    }
    if (width < 0 || height < 0 || width > kMaxTextureSize || height > kMaxTextureSize) {
        setError(GL_INVALID_VALUE);
        return;
    }
    // A new size drops the old memory, and so does a whole new image for a tiled texture, since the
    // CPU writes a linear one. Otherwise memory waits until something needs it.
    if (texture->width != static_cast<uint32_t>(width) || texture->height != static_cast<uint32_t>(height) || (pixels && texture->tiled)) {
        allocateImage(*texture, 0, 0, false);
        texture->width = width;
        texture->height = height;
    }
    if (pixels && ensureImage(*texture, false))
        writeImage(*texture, 0, 0, width, height, format, pixels);
}

void glTexParameteri(GLenum target, GLenum pname, GLint param)
{
    Texture* texture = boundTexture();
    if ((target != GL_TEXTURE_2D && target != GL_TEXTURE_EXTERNAL_OES) || !texture) {
        setError(GL_INVALID_OPERATION);
        return;
    }
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER:
        texture->minFilter = param;
        break;
    case GL_TEXTURE_MAG_FILTER:
        texture->magFilter = param;
        break;
    case GL_TEXTURE_WRAP_S:
        texture->wrapS = param;
        break;
    case GL_TEXTURE_WRAP_T:
        texture->wrapT = param;
        break;
    default:
        setError(GL_INVALID_ENUM);
        return;
    }
    texture->samplerReady = false;
}

void glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type,
    const void* pixels)
{
    Texture* texture = boundTexture();
    if (target != GL_TEXTURE_2D || level || !texture || !texture->width) {
        setError(GL_INVALID_OPERATION);
        return;
    }
    if ((format != GL_RGBA && format != GL_BGRA_EXT) || type != GL_UNSIGNED_BYTE) {
        setError(GL_INVALID_ENUM);
        return;
    }
    if (xoffset < 0 || yoffset < 0 || width < 0 || height < 0 || static_cast<uint32_t>(xoffset + width) > texture->width
        || static_cast<uint32_t>(yoffset + height) > texture->height) {
        setError(GL_INVALID_VALUE);
        return;
    }
    if (texture->hasImage && texture->tiled) {
        OSTime start = OSGetSystemTime();
        bool untiled = untile(*texture);
        layer->counts.uploadWait += millisecondsSince(start);
        if (!untiled) {
            setError(GL_OUT_OF_MEMORY);
            return;
        }
    }
    if (ensureImage(*texture, false))
        writeImage(*texture, xoffset, yoffset, width, height, format, pixels);
}

void glUniform1f(GLint location, GLfloat v0)
{
    setCurrentUniform(location, 1, &v0, 1, false);
}

void glUniform1fv(GLint location, GLsizei count, const GLfloat* value)
{
    setCurrentUniform(location, count, value, 1, false);
}

void glUniform1i(GLint location, GLint v0)
{
    setCurrentUniform(location, 1, &v0, 1, true);
}

void glUniform2f(GLint location, GLfloat v0, GLfloat v1)
{
    const GLfloat values[2] = { v0, v1 };
    setCurrentUniform(location, 1, values, 2, false);
}

void glUniform4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)
{
    const GLfloat values[4] = { v0, v1, v2, v3 };
    setCurrentUniform(location, 1, values, 4, false);
}

void glUniform4fv(GLint location, GLsizei count, const GLfloat* value)
{
    setCurrentUniform(location, count, value, 4, false);
}

void glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value)
{
    if (transpose) {
        setError(GL_INVALID_VALUE);
        return;
    }
    setCurrentUniform(location, count, value, 16, false);
}

void glUseProgram(GLuint program)
{
    if (program && !layer->programs.get(program)) {
        setError(GL_INVALID_VALUE);
        return;
    }
    layer->program = program;
}

void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean, GLsizei stride, const void* pointer)
{
    if (index >= kAttributes || size < 1 || size > 4 || stride < 0) {
        setError(GL_INVALID_VALUE);
        return;
    }
    Attribute& attribute = layer->attributes[index];
    attribute.size = size;
    attribute.type = type;
    attribute.stride = stride;
    attribute.buffer = layer->arrayBuffer;
    attribute.pointer = reinterpret_cast<uintptr_t>(pointer);
}

void glViewport(GLint x, GLint y, GLsizei width, GLsizei height)
{
    layer->viewport[0] = x;
    layer->viewport[1] = y;
    layer->viewport[2] = std::max(width, 0);
    layer->viewport[3] = std::max(height, 0);
}

} // extern "C"
