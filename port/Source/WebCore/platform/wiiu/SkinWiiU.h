/*
 * The art a page's form controls are drawn with, from a skin file in the format of the console
 * Internet Browser's Skin.dat, which the app hands over. The file numbers its images; the ones
 * named here are the ones ControlFactoryWiiU draws.
 */

#pragma once

#include "NativeImage.h"
#include <array>
#include <optional>
#include <span>
#include <wtf/Vector.h>

namespace WebCore {

class SkinWiiU {
public:
    enum ImageID : unsigned {
        CheckboxOff = 0,
        CheckboxOn = 1,
        CheckboxDisabledOff = 2,
        CheckboxDisabledOn = 3,
        RadioOff = 7,
        RadioOn = 8,
        RadioDisabledOff = 9,
        RadioDisabledOn = 10,
        ButtonNormal = 14,
        ButtonDisabled = 15,
        ButtonPressed = 16,
        ListArrowNormal = 18,
        ListArrowDisabled = 19,
        ClearSearch = 52,
    };

    struct Image {
        RefPtr<NativeImage> image;
        // The file's eight numbers for the part of the image that stretches: four points, x then y.
        std::array<unsigned, 8> slices;
    };

    WEBCORE_EXPORT static SkinWiiU& singleton();

    // Reads a whole skin file in place of the one before. Returns how many numbered images it held,
    // 0 when it isn't a skin file, which leaves no skin.
    WEBCORE_EXPORT unsigned load(std::span<const uint8_t>);
    WEBCORE_EXPORT void clear();
    bool isLoaded() const { return m_loaded; }
    const Image* image(unsigned id) const;

private:
    Vector<std::optional<Image>> m_images;
    bool m_loaded { false };
};

} // namespace WebCore
