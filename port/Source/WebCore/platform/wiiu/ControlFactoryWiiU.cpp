/*
 * ControlFactoryWiiU.h's controls. Each skinned one keeps Adwaita's to draw with while there's no
 * skin, so a skin handed over or taken away later takes effect at the next paint.
 */

#include "config.h"
#include "ControlFactoryWiiU.h"

#include "ButtonPart.h"
#include "ColorWellPart.h"
#include "ControlFactoryAdwaita.h"
#include "ControlStyle.h"
#include "FloatRoundedRect.h"
#include "GraphicsContext.h"
#include "InnerSpinButtonPart.h"
#include "MenuListButtonPart.h"
#include "MenuListPart.h"
#include "MeterPart.h"
#include "PlatformControl.h"
#include "ProgressBarPart.h"
#include "SearchFieldCancelButtonPart.h"
#include "SearchFieldPart.h"
#include "SearchFieldResultsPart.h"
#include "SkinWiiU.h"
#include "SliderThumbPart.h"
#include "SliderTrackPart.h"
#include "SwitchThumbPart.h"
#include "SwitchTrackPart.h"
#include "TextAreaPart.h"
#include "TextFieldPart.h"
#include "ToggleButtonPart.h"

#if ENABLE(APPLE_PAY)
#include "ApplePayButtonPart.h"
#endif
#if ENABLE(SERVICE_CONTROLS)
#include "ImageControlsButtonPart.h"
#endif

namespace WebCore {

Ref<ControlFactory> ControlFactory::create()
{
    return adoptRef(*new ControlFactoryWiiU());
}

ControlFactoryWiiU::ControlFactoryWiiU()
    : m_adwaita(adoptRef(*new ControlFactoryAdwaita()))
{
}

namespace {

// Draws image into target with the given part of the image stretching and its edges at their own
// size times zoom: left, top, right and bottom are how far the stretching part sits from each edge.
void drawNinePiece(GraphicsContext& context, NativeImage& image, const FloatRect& target, float left, float top, float right, float bottom, float zoom)
{
    FloatSize size = image.size();
    // A target smaller than the edges gets the edges scaled down to fit.
    float horizontal = std::min(zoom, target.width() / std::max(1.0f, left + right));
    float vertical = std::min(zoom, target.height() / std::max(1.0f, top + bottom));
    float sourceX[4] = { 0, left, size.width() - right, size.width() };
    float sourceY[4] = { 0, top, size.height() - bottom, size.height() };
    float targetX[4] = { target.x(), target.x() + left * horizontal, target.maxX() - right * horizontal, target.maxX() };
    float targetY[4] = { target.y(), target.y() + top * vertical, target.maxY() - bottom * vertical, target.maxY() };
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            FloatRect from(sourceX[column], sourceY[row], sourceX[column + 1] - sourceX[column], sourceY[row + 1] - sourceY[row]);
            FloatRect to(targetX[column], targetY[row], targetX[column + 1] - targetX[column], targetY[row + 1] - targetY[row]);
            if (!from.isEmpty() && !to.isEmpty())
                context.drawNativeImage(image, to, from);
        }
    }
}

// The biggest square that fits in rect, centered.
FloatRect centeredSquare(const FloatRect& rect)
{
    float side = std::min(rect.width(), rect.height());
    return { rect.x() + (rect.width() - side) / 2, rect.y() + (rect.height() - side) / 2, side, side };
}

class SkinControl : public PlatformControl {
public:
    SkinControl(ControlPart& part, std::unique_ptr<PlatformControl>&& adwaita)
        : PlatformControl(part)
        , m_adwaita(WTFMove(adwaita))
    {
    }

    void setFocusRingClipRect(const FloatRect& rect) final
    {
        if (m_adwaita)
            m_adwaita->setFocusRingClipRect(rect);
    }

    void updateCellStates(const FloatRect& rect, const ControlStyle& style) final
    {
        if (m_adwaita)
            m_adwaita->updateCellStates(rect, style);
    }

    FloatSize sizeForBounds(const FloatRect& bounds, const ControlStyle& style) const final
    {
        return m_adwaita ? m_adwaita->sizeForBounds(bounds, style) : bounds.size();
    }

    FloatRect rectForBounds(const FloatRect& bounds, const ControlStyle& style) const final
    {
        return m_adwaita ? m_adwaita->rectForBounds(bounds, style) : bounds;
    }

    void draw(GraphicsContext& context, const FloatRoundedRect& borderRect, float deviceScaleFactor, const ControlStyle& style) final
    {
        if (SkinWiiU::singleton().isLoaded() && drawSkin(context, borderRect.rect(), style))
            return;
        if (m_adwaita)
            m_adwaita->draw(context, borderRect, deviceScaleFactor, style);
    }

protected:
    // Returns false when the skin lacks the image, for Adwaita to draw instead.
    virtual bool drawSkin(GraphicsContext&, const FloatRect&, const ControlStyle&) = 0;

    static bool enabled(const ControlStyle& style) { return style.states.contains(ControlStyle::State::Enabled); }

    std::unique_ptr<PlatformControl> m_adwaita;
};

class SkinToggleButton final : public SkinControl {
public:
    using SkinControl::SkinControl;

private:
    bool drawSkin(GraphicsContext& context, const FloatRect& rect, const ControlStyle& style) final
    {
        bool on = style.states.contains(ControlStyle::State::Checked) || style.states.contains(ControlStyle::State::Indeterminate);
        unsigned id;
        if (m_owningPart.type() == StyleAppearance::Checkbox)
            id = enabled(style) ? (on ? SkinWiiU::CheckboxOn : SkinWiiU::CheckboxOff) : (on ? SkinWiiU::CheckboxDisabledOn : SkinWiiU::CheckboxDisabledOff);
        else
            id = enabled(style) ? (on ? SkinWiiU::RadioOn : SkinWiiU::RadioOff) : (on ? SkinWiiU::RadioDisabledOn : SkinWiiU::RadioDisabledOff);
        auto* image = SkinWiiU::singleton().image(id);
        if (!image || !image->image)
            return false;
        context.drawNativeImage(*image->image, centeredSquare(rect), FloatRect(FloatPoint(), image->image->size()));
        return true;
    }
};

class SkinButton final : public SkinControl {
public:
    using SkinControl::SkinControl;

private:
    bool drawSkin(GraphicsContext& context, const FloatRect& rect, const ControlStyle& style) final
    {
        unsigned id = !enabled(style) ? SkinWiiU::ButtonDisabled : style.states.contains(ControlStyle::State::Pressed) ? SkinWiiU::ButtonPressed : SkinWiiU::ButtonNormal;
        auto* image = SkinWiiU::singleton().image(id);
        if (!image || !image->image)
            return false;
        // The stretching part's corners, top left and bottom right, as the file gives them.
        FloatSize size = image->image->size();
        float left = image->slices[0];
        float top = image->slices[1];
        float right = size.width() - image->slices[6];
        float bottom = size.height() - image->slices[7];
        drawNinePiece(context, *image->image, rect, left, top, right, bottom, style.zoomFactor);
        return true;
    }
};

// The arrow of a <select> whose box, border and background CSS draws: the file's arrow image down
// the inside of the border, at the end the text doesn't start from. The image has two rows that
// stretch, one above the arrow and one below, so the arrow keeps its size in a taller list.
class SkinMenuListButton final : public SkinControl {
public:
    using SkinControl::SkinControl;

private:
    bool drawSkin(GraphicsContext& context, const FloatRect& rect, const ControlStyle& style) final
    {
        if (style.states.contains(ControlStyle::State::VerticalWritingMode))
            return false;
        auto* image = SkinWiiU::singleton().image(enabled(style) ? SkinWiiU::ListArrowNormal : SkinWiiU::ListArrowDisabled);
        if (!image || !image->image)
            return false;
        auto& border = style.borderWidth;
        FloatRect inside(rect.x() + border.left(), rect.y() + border.top(), rect.width() - border.left() - border.right(), rect.height() - border.top() - border.bottom());
        FloatSize size = image->image->size();
        float zoom = style.zoomFactor;
        float width = std::min(size.width() * zoom, inside.width());
        if (width <= 0 || inside.height() <= 0)
            return true;
        float x = style.states.contains(ControlStyle::State::InlineFlippedWritingMode) ? inside.x() : inside.maxX() - width;
        FloatRect target(x, inside.y(), width, inside.height());
        float above = image->slices[1];
        float below = image->slices[5];
        if (target.height() <= size.height() * zoom || above >= below || below + 1 > size.height()) {
            context.drawNativeImage(*image->image, target, FloatRect(FloatPoint(), size));
            return true;
        }
        // Rows [above, above + 1) and [below, below + 1) take the extra height, half each, and the
        // rest keep their own height times zoom.
        float extra = (target.height() - size.height() * zoom) / 2;
        float sourceY[6] = { 0, above, above + 1, below, below + 1, size.height() };
        float heights[5] = { above * zoom, zoom + extra, (below - above - 1) * zoom, zoom + extra, (size.height() - below - 1) * zoom };
        float y = target.y();
        for (int band = 0; band < 5; ++band) {
            FloatRect from(0, sourceY[band], size.width(), sourceY[band + 1] - sourceY[band]);
            FloatRect to(target.x(), y, target.width(), heights[band]);
            if (!from.isEmpty() && !to.isEmpty())
                context.drawNativeImage(*image->image, to, from);
            y += heights[band];
        }
        return true;
    }
};

class SkinClearButton final : public SkinControl {
public:
    using SkinControl::SkinControl;

private:
    bool drawSkin(GraphicsContext& context, const FloatRect& rect, const ControlStyle&) final
    {
        auto* image = SkinWiiU::singleton().image(SkinWiiU::ClearSearch);
        if (!image || !image->image)
            return false;
        context.drawNativeImage(*image->image, centeredSquare(rect), FloatRect(FloatPoint(), image->image->size()));
        return true;
    }
};

} // namespace

#if ENABLE(APPLE_PAY)
std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformApplePayButton(ApplePayButtonPart& part)
{
    return m_adwaita->createPlatformApplePayButton(part);
}
#endif

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformButton(ButtonPart& part)
{
    return makeUnique<SkinButton>(part, m_adwaita->createPlatformButton(part));
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformColorWell(ColorWellPart& part)
{
    return m_adwaita->createPlatformColorWell(part);
}

#if ENABLE(SERVICE_CONTROLS)
std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformImageControlsButton(ImageControlsButtonPart& part)
{
    return m_adwaita->createPlatformImageControlsButton(part);
}
#endif

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformInnerSpinButton(InnerSpinButtonPart& part)
{
    return m_adwaita->createPlatformInnerSpinButton(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformMenuList(MenuListPart& part)
{
    return m_adwaita->createPlatformMenuList(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformMenuListButton(MenuListButtonPart& part)
{
    return makeUnique<SkinMenuListButton>(part, m_adwaita->createPlatformMenuListButton(part));
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformMeter(MeterPart& part)
{
    return m_adwaita->createPlatformMeter(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformProgressBar(ProgressBarPart& part)
{
    return m_adwaita->createPlatformProgressBar(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformSearchField(SearchFieldPart& part)
{
    return m_adwaita->createPlatformSearchField(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformSearchFieldCancelButton(SearchFieldCancelButtonPart& part)
{
    return makeUnique<SkinClearButton>(part, m_adwaita->createPlatformSearchFieldCancelButton(part));
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformSearchFieldResults(SearchFieldResultsPart& part)
{
    return m_adwaita->createPlatformSearchFieldResults(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformSliderThumb(SliderThumbPart& part)
{
    return m_adwaita->createPlatformSliderThumb(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformSliderTrack(SliderTrackPart& part)
{
    return m_adwaita->createPlatformSliderTrack(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformSwitchThumb(SwitchThumbPart& part)
{
    return m_adwaita->createPlatformSwitchThumb(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformSwitchTrack(SwitchTrackPart& part)
{
    return m_adwaita->createPlatformSwitchTrack(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformTextArea(TextAreaPart& part)
{
    return m_adwaita->createPlatformTextArea(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformTextField(TextFieldPart& part)
{
    return m_adwaita->createPlatformTextField(part);
}

std::unique_ptr<PlatformControl> ControlFactoryWiiU::createPlatformToggleButton(ToggleButtonPart& part)
{
    return makeUnique<SkinToggleButton>(part, m_adwaita->createPlatformToggleButton(part));
}

} // namespace WebCore
