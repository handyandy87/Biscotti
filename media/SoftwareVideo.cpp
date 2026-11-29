// The software decoder in SoftwareVideo.h.

#include "SoftwareVideo.h"

#include "Screen.h"

#include <coreinit/time.h>

#ifdef __WIIU__
#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <gx2/surface.h>
#include <gx2/utils.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Media {

namespace {

std::atomic<int> blocks { 0 };

double now()
{
    return static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime())) / 1e6;
}

size_t roundUp(size_t value, size_t alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

// Sets up plane's texture as an R8 plane of width by height, and says what its image takes.
void initPlane(PicturePool::Plane& plane, int width, int height, size_t& size, size_t& alignment)
{
    plane.width = width;
    plane.height = height;
    GX2Texture& texture = plane.texture;
    memset(&texture, 0, sizeof(texture));
    texture.surface.width = static_cast<uint32_t>(width);
    texture.surface.height = static_cast<uint32_t>(height);
#ifdef __WIIU__
    texture.surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    texture.surface.use = GX2_SURFACE_USE_TEXTURE;
    texture.surface.format = GX2_SURFACE_FORMAT_UNORM_R8;
    texture.surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    texture.surface.depth = 1;
    texture.surface.mipLevels = 1;
    texture.viewNumSlices = 1;
    texture.viewNumMips = 1;
    texture.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    GX2CalcSurfaceSizeAndAlignment(&texture.surface);
    GX2InitTextureRegs(&texture);
    plane.pitch = static_cast<int>(texture.surface.pitch);
    size = texture.surface.imageSize;
    alignment = std::max<size_t>(texture.surface.alignment, 64);
#else
    // GX2's linear R8 rows on the console come out 256 bytes apart.
    plane.pitch = static_cast<int>(roundUp(static_cast<size_t>(width), 256));
    size = static_cast<size_t>(plane.pitch) * static_cast<size_t>(height);
    alignment = 256;
    texture.surface.imageSize = static_cast<uint32_t>(size);
#endif
}

void* allocateBlock(size_t size, size_t alignment)
{
#ifdef __WIIU__
    return MEMAllocFromDefaultHeapEx(size, static_cast<int>(alignment));
#else
    void* block = nullptr;
    return posix_memalign(&block, alignment, size) ? nullptr : block;
#endif
}

void freeBlock(void* block)
{
#ifdef __WIIU__
    MEMFreeToDefaultHeap(block);
#else
    free(block);
#endif
}

} // namespace

PictureKind SoftwareCodec::kind(const VodReader::Unit& unit) const
{
    PictureKind kind;
    if (!unit.pictureType)
        return kind;
    kind.found = true;
    kind.type = unit.pictureType;
    kind.reference = unit.reference;
    return kind;
}

bool PicturePool::allocate(int count, int width, int height)
{
    release();
    if (count <= 0 || width <= 0 || height <= 0)
        return false;
    auto pictures = std::make_unique<Picture[]>(static_cast<size_t>(count));
    int widths[3] = { width, (width + 1) / 2, (width + 1) / 2 };
    int heights[3] = { height, (height + 1) / 2, (height + 1) / 2 };
    // Every picture's planes are these, at the same offsets from where the picture starts.
    Plane planes[3];
    size_t offsets[3];
    size_t stride = 0;
    size_t blockAlignment = 1;
    for (int plane = 0; plane < 3; ++plane) {
        size_t size = 0;
        size_t alignment = 1;
        initPlane(planes[plane], widths[plane], heights[plane], size, alignment);
        offsets[plane] = roundUp(stride, alignment);
        stride = offsets[plane] + size;
        blockAlignment = std::max(blockAlignment, alignment);
    }
    stride = roundUp(stride, blockAlignment);
    size_t bytes = stride * static_cast<size_t>(count);
    void* block = allocateBlock(bytes, blockAlignment);
    if (!block)
        return false;
    ++blocks;
    for (int index = 0; index < count; ++index) {
        for (int plane = 0; plane < 3; ++plane) {
            Plane& at = pictures[index].planes[plane];
            at = planes[plane];
            at.data = static_cast<uint8_t*>(block) + stride * static_cast<size_t>(index) + offsets[plane];
            at.texture.surface.image = at.data;
        }
    }
    m_block = block;
    m_bytes = bytes;
    m_count = count;
    m_pictures = std::move(pictures);
    return true;
}

void PicturePool::release()
{
    if (m_block) {
        freeBlock(m_block);
        --blocks;
    }
    m_block = nullptr;
    m_bytes = 0;
    m_count = 0;
    m_pictures.reset();
}

void PicturePool::copy(int index, const YuvPicture& from)
{
    Picture& picture = m_pictures[index];
    for (int plane = 0; plane < 3; ++plane) {
        Plane& to = picture.planes[plane];
        int columns = std::min(to.width, plane ? (from.width + 1) / 2 : from.width);
        int rows = std::min(to.height, plane ? (from.height + 1) / 2 : from.height);
        const uint8_t* source = from.planes[plane];
        if (!source || columns <= 0 || rows <= 0)
            continue;
        for (int row = 0; row < rows; ++row)
            memcpy(to.data + static_cast<size_t>(row) * to.pitch, source + static_cast<size_t>(row) * from.strides[plane], columns);
#ifdef __WIIU__
        DCFlushRange(to.data, static_cast<uint32_t>(to.pitch) * static_cast<uint32_t>(rows));
#endif
    }
    picture.time = from.time;
    picture.interlaced = from.interlaced;
    picture.topFieldFirst = from.topFieldFirst;
}

int PicturePool::blocksHeld()
{
    return blocks;
}

SoftwareVideo::SoftwareVideo(std::unique_ptr<SoftwareCodec> codec, Log log)
    : m_codec(std::move(codec))
    , m_log(std::move(log))
{
}

SoftwareVideo::~SoftwareVideo()
{
    cleanup();
}

int SoftwareVideo::setup(int width, int height, int slots, size_t)
{
    cleanup();
    if (!m_pool.allocate(slots, width, height))
        return -1;
    if (!m_codec->open(width, height)) {
        m_pool.release();
        return -1;
    }
    m_stats.reset();
    m_copies = 0;
    m_copyTotal = m_copyWorst = 0;
    m_setUp = true;
    return 0;
}

void SoftwareVideo::cleanup()
{
    if (!m_setUp)
        return;
    m_codec->close();
    m_pool.release();
    m_kept.clear();
    m_out.clear();
    m_setUp = false;
}

int SoftwareVideo::decode(const VodReader::Unit& unit, int slot)
{
    if (!m_setUp || slot < 0 || slot >= m_pool.count())
        return -1;
    PictureKind kind = m_codec->kind(unit);
    double began = now();
    int sent = m_codec->send(unit);
    if (sent < 0)
        return sent;
    if (sent)
        m_kept.push_back(slot);
    collect();
    if (m_codec->refused()) {
        auto own = std::find(m_kept.begin(), m_kept.end(), slot);
        if (own != m_kept.end())
            m_kept.erase(own);
        return -1;
    }
    double ended = now();
    int result = 0;
    // A slot kept past the pictures the codec holds would never get one.
    auto own = std::find(m_kept.begin(), m_kept.end(), slot);
    if (!sent || (own != m_kept.end() && m_kept.size() > static_cast<size_t>(std::max(m_codec->held(), 0)))) {
        if (own != m_kept.end())
            m_kept.erase(own);
        result = WIIU_DECODER_NO_PICTURE;
    }
    m_stats.decoded(kind, unit.time, ended - began, ended);
    std::string line;
    if (m_log && m_stats.line(ended, line)) {
        char copies[96];
        snprintf(copies, sizeof(copies), "; copy %.2f ms on average, %.2f at worst", m_copies ? m_copyTotal / m_copies * 1000 : 0.0,
            m_copyWorst * 1000);
        m_log(std::string("software video ") + m_codec->name() + ": " + line + copies);
        m_copies = 0;
        m_copyTotal = m_copyWorst = 0;
    }
    return result;
}

int SoftwareVideo::takeOutput(int* slot, double* time)
{
    if (m_out.empty())
        return 0;
    *slot = m_out.front().first;
    *time = m_out.front().second;
    m_out.pop_front();
    m_stats.out(*time, now());
    return 1;
}

void SoftwareVideo::reset(std::vector<int>& given)
{
    if (!m_setUp)
        return;
    m_codec->reset();
    given.insert(given.end(), m_kept.begin(), m_kept.end());
    m_kept.clear();
}

void SoftwareVideo::flush()
{
    if (!m_setUp)
        return;
    m_codec->drain();
    collect();
}

bool SoftwareVideo::picture(int slot, Present::VideoFrame& frame)
{
    if (!m_setUp || slot < 0 || slot >= m_pool.count())
        return false;
    const PicturePool::Picture& picture = m_pool.at(slot);
    frame.luma = &picture.planes[0].texture;
    frame.chroma = &picture.planes[1].texture;
    frame.cr = &picture.planes[2].texture;
    frame.format = Present::PictureFormat::Yuv420p;
    frame.interlaced = picture.interlaced;
    frame.topFieldFirst = picture.topFieldFirst;
    return true;
}

PictureKind SoftwareVideo::leftOut(const VodReader::Unit& unit)
{
    PictureKind kind = m_codec->kind(unit);
    m_stats.leftOut(kind, now());
    return kind;
}

void SoftwareVideo::collect()
{
    YuvPicture picture;
    while (!m_kept.empty() && m_codec->receive(picture)) {
        int slot = m_kept.front();
        m_kept.pop_front();
        double began = now();
        m_pool.copy(slot, picture);
        double took = now() - began;
        ++m_copies;
        m_copyTotal += took;
        m_copyWorst = std::max(m_copyWorst, took);
        m_out.emplace_back(slot, picture.time);
    }
}

} // namespace Media
