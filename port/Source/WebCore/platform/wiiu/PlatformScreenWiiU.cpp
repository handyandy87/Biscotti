// The screen as WebCore sees it: the TV's 24-bit output. screenRect comes from the embedding,
// which knows the size of the view it paints.

#include "config.h"
#include "PlatformScreen.h"

#include "FloatRect.h"
#include "Widget.h"

namespace WebCore {

int screenDepth(Widget*)
{
    return 24;
}

int screenDepthPerComponent(Widget*)
{
    return 8;
}

bool screenIsMonochrome(Widget*)
{
    return false;
}

bool screenHasInvertedColors()
{
    return false;
}

FloatRect screenAvailableRect(Widget* widget)
{
    return screenRect(widget);
}

bool screenSupportsExtendedColor(Widget*)
{
    return false;
}

} // namespace WebCore
