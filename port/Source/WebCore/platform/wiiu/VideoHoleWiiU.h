// The element whose box shows the app's video plane, one at a time. The element paints its
// background and border as usual, then its content box is cleared to transparent, so the video
// the app draws under the page shows there and whatever the page paints later, in front of it,
// still lands on top. Only blocks clear. Inside a transparency layer (opacity under 1, a filter,
// a blend mode) the clear only reaches that layer, so no video shows through a parent that's
// fading.
//
// A composited page's clear only reaches the layer it's painted into. So while the page
// composites, the element gets a composited layer of its own, and the compositor clears the
// content box out of everything drawn under that layer before drawing it, through the layer's
// transform and clip and by its opacity. In an intermediate surface (a parent with opacity and
// composited children, a filter, a mask) that clear only reaches the surface, the same way.

#pragma once

namespace WebCore {

class Element;
class FloatRect;
class LayoutPoint;
class RenderBlock;
class RenderBox;
class TextureMapper;
class TextureMapperLayer;
class TransformationMatrix;
struct PaintInfo;

WEBCORE_EXPORT void setVideoHole(Element*);
WEBCORE_EXPORT Element* videoHole();

// From RenderBlock's background phase, after its box decorations.
void paintVideoHole(const RenderBlock&, PaintInfo&, const LayoutPoint& paintOffset);

// Whether box is the hole's and its page composites, so it needs a composited layer.
bool needsVideoHoleLayer(const RenderBox&);

// For the compositing host, after the layer tree's flush and before it gets drawn:
// findVideoHoleLayer finds the layer the hole's box has, and setVideoHoleLayer names one, with
// the content box in its pixels, or nullptr for none.
WEBCORE_EXPORT void findVideoHoleLayer();
WEBCORE_EXPORT void setVideoHoleLayer(const TextureMapperLayer*, const FloatRect& contentBox);
// After it's drawn: the box the clear covered, in the pixels of what TextureMapper drew into.
// False when nothing got cleared, or only inside an intermediate surface.
WEBCORE_EXPORT bool takeVideoHoleBox(FloatRect&);

// From TextureMapperLayer::paintSelf, before the layer's own content.
void clearVideoHole(const TextureMapperLayer&, TextureMapper&, const TransformationMatrix&, float opacity);

} // namespace WebCore
