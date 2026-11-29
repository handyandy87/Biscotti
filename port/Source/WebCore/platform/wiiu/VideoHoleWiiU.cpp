#include "config.h"
#include "VideoHoleWiiU.h"

#include "Element.h"
#include "GraphicsContext.h"
#include "GraphicsLayerTextureMapper.h"
#include "LayoutRect.h"
#include "PaintInfo.h"
#include "RenderBlock.h"
#include "RenderLayer.h"
#include "RenderLayerBacking.h"
#include "Settings.h"
#include "TextureMapper.h"
#include "TextureMapperLayer.h"
#include <wtf/NeverDestroyed.h>
#include <wtf/WeakPtr.h>

namespace WebCore {

static WeakPtr<Element, WeakPtrImplWithEventTargetData>& holeElement()
{
    static NeverDestroyed<WeakPtr<Element, WeakPtrImplWithEventTargetData>> element;
    return element;
}

// The composite being drawn: the hole's layer and its content box in the layer's pixels, and the
// box the clear covered.
struct CompositedHole {
    const TextureMapperLayer* layer { nullptr };
    FloatRect contentBox;
    bool cleared { false };
    FloatRect box;
};

static CompositedHole& compositedHole()
{
    static NeverDestroyed<CompositedHole> hole;
    return hole;
}

void setVideoHole(Element* element)
{
    RefPtr previous = holeElement().get();
    if (previous == element)
        return;
    holeElement() = WeakPtr<Element, WeakPtrImplWithEventTargetData> { element };
    // The old box gets its background back and the new one clears at the next paint. Style gets
    // looked at again for both, since the hole takes a layer of its own while its page composites.
    if (previous) {
        previous->invalidateStyleAndLayerComposition();
        if (previous->renderer())
            previous->renderer()->repaint();
    }
    if (element) {
        element->invalidateStyleAndLayerComposition();
        if (element->renderer())
            element->renderer()->repaint();
    }
}

Element* videoHole()
{
    return holeElement().get();
}

void paintVideoHole(const RenderBlock& block, PaintInfo& paintInfo, const LayoutPoint& paintOffset)
{
    auto* element = holeElement().get();
    if (!element || block.element() != element)
        return;
    LayoutRect content = block.contentBoxRect();
    content.moveBy(paintOffset);
    paintInfo.context().clearRect(snappedIntRect(content));
}

bool needsVideoHoleLayer(const RenderBox& box)
{
    auto* element = holeElement().get();
    return element && box.element() == element && box.settings().acceleratedCompositingEnabled();
}

void findVideoHoleLayer()
{
    setVideoHoleLayer(nullptr, { });
    RefPtr element = holeElement().get();
    CheckedPtr box = element ? dynamicDowncast<RenderBox>(element->renderer()) : nullptr;
    auto* backing = box && box->hasLayer() ? box->layer()->backing() : nullptr;
    auto* graphicsLayer = backing ? dynamicDowncast<GraphicsLayerTextureMapper>(backing->graphicsLayer()) : nullptr;
    if (graphicsLayer)
        setVideoHoleLayer(&graphicsLayer->layer(), snappedIntRect(backing->contentsBox()));
}

void setVideoHoleLayer(const TextureMapperLayer* layer, const FloatRect& contentBox)
{
    compositedHole() = { layer, contentBox, false, { } };
}

bool takeVideoHoleBox(FloatRect& box)
{
    auto& hole = compositedHole();
    bool cleared = hole.cleared;
    box = hole.box;
    hole = { };
    return cleared;
}

void clearVideoHole(const TextureMapperLayer& layer, TextureMapper& textureMapper, const TransformationMatrix& transform, float opacity)
{
    auto& hole = compositedHole();
    if (&layer != hole.layer || hole.contentBox.isEmpty() || opacity <= 0)
        return;
    // Mask mode multiplies what's drawn there by the color's alpha, so 1 - opacity keeps that much
    // of it.
    textureMapper.setMaskMode(true);
    textureMapper.drawSolidColor(hole.contentBox, transform, Color(SRGBA<float> { 0, 0, 0, 1 - opacity }), true);
    textureMapper.setMaskMode(false);
    if (textureMapper.currentSurface())
        return;
    hole.cleared = true;
    hole.box = transform.mapRect(hole.contentBox);
}

} // namespace WebCore
