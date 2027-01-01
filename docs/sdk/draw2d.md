# Biscotti2D

2D drawing for a native app with no GL: rectangles, rounded rectangles, lines, PNG images and text,
on the TV and the GamePad. It's the core's `draw2d` component (see [native apps](native.md)), and
everything in it is Provisional.

Two headers:

- `BiscottiScreen.h`: `Biscotti::Screen`, both screens with a clear color and layers, and a frame
  call.
- `Biscotti2D.h`: `Biscotti::Canvas`, `Biscotti::Image` and `Biscotti::Font`.

## How it draws

A layer is a picture of its own size at a place on one screen. Its pixels sit in a GX2 texture in
memory the CPU can write, and a canvas draws into them with cairo on the CPU. Each frame, the GPU
draws the clear color and then every visible layer as one textured quad, in the order the layers
were added, through the screen's own layer shader. So:

- Moving a layer, hiding it or changing its opacity costs no drawing at all.
- Drawing on a canvas marks what it changed. At the end of the frame only those rows go out of the
  CPU's cache and the GPU's texture cache. Nothing gets copied.
- A busy frame with lots of small changes folds them into one box past eight.

Split what moves from what doesn't: a big layer drawn once for the background, small layers for
things that move, and a small one for text that changes. The sample does exactly that.

Biscotti2D has no shaders of its own. The layer shader `Screen` already has draws textured and solid
quads, which is all it needs. An app that wants its own GX2 shaders compiles them with
`mk/shaders.mk` ([shaders](shaders.md)) and draws into its own textures with `Screen::Pass`.

## A frame

```cpp
#include "BiscottiApp.h"
#include "BiscottiScreen.h"

std::unique_ptr<Biscotti::Screen> screen;
std::shared_ptr<Biscotti::Font> font;
Biscotti::Layer* scene;

hooks.start = [] {
    screen = std::make_unique<Biscotti::Screen>();
    if (!screen->start())
        return false;
    font = Biscotti::Font::system();
    screen->setClearColor(Biscotti::Display::TV, 0x1c2430ff);
    scene = screen->addLayer(Biscotti::Display::TV, { 0, 0, screen->width(Biscotti::Display::TV), screen->height(Biscotti::Display::TV) });
    Biscotti::Canvas& canvas = scene->canvas();
    canvas.fillRoundRect(40, 40, 200, 120, 16, 0x40c070ff);
    if (font)
        canvas.text(*font, "Hello", 60, 70, 40, 0xffffffff);
    return true;
};
hooks.frame = [] {
    screen->beginFrame();
    // input, moveTo, drawing
    screen->endFrame();
};
hooks.exit = [] { screen.reset(); };
```

`endFrame` waits for vsync and for the GPU to finish, so drawing anywhere on the frame hook's thread
between frames is safe. Everything belongs to that thread.

## Screens and layers

| Call | What it does |
|---|---|
| `Screen::start()`, `error()` | sets up GX2 and both screens; false with the reason |
| `width(Display)`, `height(Display)` | the TV is 1280x720 on 720p and 1080p sets, 854x480 or 640x480 on 480p ones; the GamePad is 854x480 |
| `setClearColor(Display, color)` | what shows where no layer covers; black until set |
| `addLayer(Display, box)` | a new layer over the ones before; width times height times 4 bytes of memory |
| `removeLayer(layer)` | takes it off; its memory goes after the next frame |
| `beginFrame()`, `endFrame()` | a frame; `endFrame` hands the changed rows to the GPU and puts the frame up |
| `drawMs()`, `frameMs()` | the last frame's drawing time and the time from one frame to the next |
| `present()` | the `Present::Screen` underneath, for video, the system keyboard and the rest |
| `Layer::moveTo`, `setVisible`, `setOpacity` | from the next frame on |
| `Layer::canvas()` | its pixels, transparent until drawn on |

## Drawing

Colors are `0xRRGGBBAA` with straight alpha. Coordinates are the canvas's pixels, and a box at whole
numbers is sharp. Strokes and lines are centered on their path, so a 1 pixel line at a whole number
covers two half pixels; put it at .5 for a sharp one.

| Call | What it does |
|---|---|
| `clear(color)` | everything inside the clip set to the color, alpha and all |
| `fillRect`, `strokeRect` | a box, filled or outlined |
| `fillRoundRect`, `strokeRoundRect` | the same with round corners |
| `line(x0, y0, x1, y1, width, color)` | a straight line |
| `image(image, x, y[, width, height][, opacity])` | an image at its own size or scaled |
| `text(font, utf8, x, y, size, color)` | a line of text with its top at y, size pixels high |
| `measure(font, utf8, size)` | how far the pen moves, the line's height and where the baseline sits |
| `pushClip(box)`, `popClip()`, `clip()` | cut what follows to a box, inside the clip before it |
| `dirty()`, `markDirty(box)`, `takeDirtyRows()` | what changed since the frame took it; the screen calls `takeDirtyRows` |
| `savePng(path)` | the pixels as a PNG file |

A `Canvas` can also draw into any premultiplied ARGB buffer of your own, which is how the Mac tests
run it.

## Images and fonts

`Image::fromFile(path)` and `Image::fromMemory(data, size)` read PNGs. A wuhb's content folder is
`/vol/content/`.

`Font::system()` is the console's own font, the CafeStd the system shares with every app, so an app
ships no font file. `Font::fromFile(path)` and `fromMemory` take a TrueType or OpenType font of your
own, for another look or for characters CafeStd lacks. Text goes through FreeType with gray
antialiasing and slight hinting.

## What it costs

The `draw2d` component links cairo, pixman, FreeType and libpng from the deps prefix, and fontconfig
and libxml2 come along because this cairo is built with fontconfig, though Biscotti2D never calls
it. Allow about 2.4 MiB of code area for the sample and 0.3 MiB for `coresample`. The figures
below are estimates. Check the totals after linking for the console.

| Library | Text |
|---|---|
| FreeType | 506 KiB |
| cairo | 456 KiB |
| pixman | 317 KiB |
| libxml2 | 311 KiB |
| fontconfig | 159 KiB |
| libpng | 77 KiB |
| Biscotti2D and the layers | 18 KiB |

Each layer holds its own pixels: a full TV layer is 3.6 MiB and a full GamePad layer 1.6 MiB.

## The sample

`samples/draw2d` draws a scene on each screen once (shapes, the PNG from its content folder and the
same bytes from memory, text at three sizes with measured widths, a clip), a box that follows
GamePad touch and the left stick on both screens, and a status line redrawn once a second. Its log:

- `draw2d: font system` (or `none, text left out`) and `draw2d: image file ok, memory ok`
- `draw2d: tv 1280x720` and `draw2d: gamepad 854x480`
- `draw2d: frame <n> <ms> draw <ms>` once a second: the frames so far, the mean milliseconds from
  one frame to the next (16.7 at 60 Hz) and the mean milliseconds of drawing before each frame

With `shots.txt` in `sd:/wiiu/draw2d/`, frame 120 reads both screens back and writes them there as
`tv.png` and `gamepad.png`, with `draw2d: shot tv 1280x720 saved` lines.
