/*
 * SkinWiiU.h's reader. A skin file is entries one after another with no index, each starting with
 * its type, all big-endian:
 *   0  image by number: number, width, height, eight stretch numbers, then its pixels
 *   1  color: number, ARGB
 *   2  metric: number, float
 *   3  named image: NUL-terminated name, width, height, then its pixels
 *   4  state image: group, state, width, height, eight stretch numbers, then its pixels
 * Pixels are premultiplied ARGB, four bytes each in that order, rows with no padding, which on the
 * console is Cairo's ARGB32 as it sits in memory.
 */

#include "config.h"
#include "SkinWiiU.h"

#include <cairo.h>
#include <cstring>
#include <wtf/NeverDestroyed.h>

namespace WebCore {

SkinWiiU& SkinWiiU::singleton()
{
    static NeverDestroyed<SkinWiiU> skin;
    return skin;
}

void SkinWiiU::clear()
{
    m_images.clear();
    m_loaded = false;
}

const SkinWiiU::Image* SkinWiiU::image(unsigned id) const
{
    if (id >= m_images.size() || !m_images[id])
        return nullptr;
    return &*m_images[id];
}

static RefPtr<NativeImage> makeImage(std::span<const uint8_t> pixels, unsigned width, unsigned height)
{
    RefPtr<cairo_surface_t> surface = adoptRef(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height));
    if (cairo_surface_status(surface.get()) != CAIRO_STATUS_SUCCESS)
        return nullptr;
    auto* data = cairo_image_surface_get_data(surface.get());
    int stride = cairo_image_surface_get_stride(surface.get());
    for (unsigned row = 0; row < height; ++row)
        memcpy(data + row * stride, pixels.data() + row * width * 4, width * 4);
    cairo_surface_mark_dirty(surface.get());
    return NativeImage::create(WTFMove(surface));
}

unsigned SkinWiiU::load(std::span<const uint8_t> data)
{
    clear();
    auto word = [&](size_t at) -> std::optional<uint32_t> {
        if (at + 4 > data.size())
            return std::nullopt;
        return (static_cast<uint32_t>(data[at]) << 24) | (data[at + 1] << 16) | (data[at + 2] << 8) | data[at + 3];
    };
    // Whether size bytes from at are inside the file.
    auto fits = [&](size_t at, uint64_t size) {
        return at <= data.size() && size <= data.size() - at;
    };

    unsigned images = 0;
    size_t offset = 0;
    while (offset < data.size()) {
        auto type = word(offset);
        if (!type)
            break;
        switch (*type) {
        case 0: {
            auto id = word(offset + 4);
            auto width = word(offset + 8);
            auto height = word(offset + 12);
            if (!id || !width || !height || *id > 1024 || !fits(offset + 48, static_cast<uint64_t>(*width) * *height * 4)) {
                clear();
                return 0;
            }
            Image image;
            for (unsigned index = 0; index < 8; ++index)
                image.slices[index] = *word(offset + 16 + index * 4);
            image.image = makeImage(data.subspan(offset + 48, *width * *height * 4), *width, *height);
            if (m_images.size() <= *id)
                m_images.resize(*id + 1);
            m_images[*id] = WTFMove(image);
            ++images;
            offset += 48 + *width * *height * 4;
            break;
        }
        case 1:
        case 2:
            offset += 12;
            break;
        case 3: {
            size_t end = offset + 4;
            while (end < data.size() && data[end])
                ++end;
            auto width = word(end + 1);
            auto height = word(end + 5);
            if (!width || !height || !fits(end + 9, static_cast<uint64_t>(*width) * *height * 4)) {
                clear();
                return 0;
            }
            offset = end + 9 + *width * *height * 4;
            break;
        }
        case 4: {
            auto width = word(offset + 12);
            auto height = word(offset + 16);
            if (!width || !height || !fits(offset + 52, static_cast<uint64_t>(*width) * *height * 4)) {
                clear();
                return 0;
            }
            offset += 52 + *width * *height * 4;
            break;
        }
        default:
            clear();
            return 0;
        }
    }
    m_loaded = images > 0;
    return images;
}

} // namespace WebCore
