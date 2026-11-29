# Test apps: graphics

## screentest

The screen on its own, with nothing of WebKit's, so it runs in Cemu too. A page thread puts up a
page the way an app on the engine does: a see-through box for video with its bottom quarter half
black, and a white square that moves every frame. The color under the box changes every 2 s and
the box moves every 6 s. The page comes two ways:

- painted with Cairo into the screen's page buffer, the way webtest's engine thread paints
- drawn on the GPU by a stand-in for a View that composites (`screentest/composer.h`), into two
  tiled textures in turn, handed over through a `ComposedPage` with the View's rules, under the
  screen's GPU lock with a context state of its own

Each page starts with a poison color over whatever's about to be drawn, which no frame may show:
the painter's inside the page's lock, the composer's with the GPU lock let go for a moment.

Before the page thread starts, the downscale scene (`screentest/downscale.h`) puts a test pattern
in as the video, 1920x1080 in 1088-row textures with the poison below it and then 1280x720, over a
see-through page: eight tiles of single-row and single-column stripes, a 1px checkerboard, an
anti-aliased diagonal edge, gray, 2px stripes both ways and red. Each screen gets read back with one
tap and averaged, and for each tile a line gives the spread of its green, max - min, and for the
edge how far it strays from straight. At 1.5:1 one tap leaves single-row stripes alternating
between two grays a quarter and three quarters of the way up, a spread near 128; averaged, the
spread should about halve on the TV and drop to about 20 on the GamePad's 2.25:1.
`screentest/downscale-model.py` prints what each stripe tile should come to on the Mac. At 1:1 the
two have to match pixel for pixel. Then the GPU's time a frame with each over 2 s. It doesn't run in
the overlay mode. With `pattern` in `gamepad.txt` the pattern stays up after the scene and nothing
else runs: A switches between one tap and averaged, with a white mark at the top right while
averaged, and X between the two sizes. On the TV at 1080p, one tap shows the 1px rows tile as fine
horizontal lines and the diagonal edge with uneven steps, and averaged shows it close to flat gray
and the edge even.

The video box's source stands in for the player (`screentest/video.h`). Its textures are laid out
the way the console's decoder lays out a picture, luma and half-size chroma, linear, with a 640x472
picture inside 656x480 textures and the poison past it, so a picture cropped wrong shows the
poison. The picture is four quadrants of known colors that trade places every half second, and once
more before each check, written into the same textures. Every fourth frame the source takes 3 ms
to answer, which lets a page come while a frame is between taking the page and saying it showed it.

A check parks the page thread, reads a TV and a GamePad frame back, and checks the page and the
square, and in the box its color and the half-black edge over it, or with video each quadrant,
just inside the picture's right and bottom edges, the edge over the picture and the box's color
beside it, where a 4:3 picture leaves bars. The picture's colors are the shader's BT.709 formula
applied to the bytes written. Everything gets found through where the screen says it put the
page. A check also looks over the frame for the poison, and inside the page for black, which is
where a page's see-through box and the box the screen fills don't line up. Checks 1-6 come a
second after each change of color on the painted page, and 7-12 on the composed one. Then:

- the keyboard comes up for two seconds and goes again on its own, and check 13 comes after it
- two seconds of frames all get read back, with the composer moving its box 8 pixels and back
  with every page
- the composer as fast as it may has to get a new page up with 95% of frames or more, and at a
  page every 40 ms, 25 a second give or take 10%, with every one shown
- video goes on for check 14 and two more seconds of read-back, and stays on
- the page source goes: check 15 has to find the painted page as it was, box and picture and all,
  while the composer puts the poison over both its textures, and check 16 comes once it's painted
  again
- the composer comes back for check 17
- the layer (`screentest/layer.h`) goes up on both screens with a cell for each way it draws, in
  the band between the box and the square's lane: over, over at half alpha, add, multiply, colors
  that differ from corner to corner, a tint, four alpha tests, four kinds of wrapping, RGBA rows
  with a stride, a one-channel surface with a component map, surfaces the GPU tiled the ways the
  console's own layouts keep theirs (RGBA, BC1, BC3, BC4 as alpha and as luma, BC5 and R8G8 as
  luma with alpha, 1D or 2D with swizzles), a texture that gets taken away, one that was never
  added, and two quads in order. Each cell gets read back against the colors worked out for it,
  and check 18 comes with the layer up. Then the texture goes and the cells get looked at again,
  the layer comes off and every cell has to show the page, and it goes back up for the rest of the
  run. Every 5 s a line gives what the GPU took over a frame and over each screen's layer, on
  average, and one the screen's draw counts.
- checks 19 to 23 give `Present::invalidate` ranges that start on a block, inside one and one byte
  before the next, and need the blocks it hands GX2 to start at or before the range and reach its
  last byte. Check 24 runs a second of frames with the layer up and needs at least 6 draws in a
  frame, 5 context states and no more than 8. Neither looks at pixels, so both mean the same in
  Cemu.

Every frame from the page source going to check 17 gets read back too. After that the composer
goes as fast as it may, a page a frame, with its box put, and each return from the HOME menu gets a
check once it has put a new page up, and a look at the layer's cells. Checks, frame times, how many
frames had a new page while the composer draws it, how many said they showed a page older than the
latest one handed over (a page that came while the frame was being put together), and how many
showed an older page than the frame before, which none may, go to
`sd:/wiiu/screentest/results.txt` and the system log. The GamePad mirrors the TV, and
`sd:/wiiu/screentest/gamepad.txt` can say otherwise:

- "image" gives the GamePad an image of its own and no page.
- "overlay" lays both screens out the way a browser would: on the TV a bar over the top of the
  page, and on the GamePad the page fitted between a bar above it and one below. The checks then
  look at the bars too, the black either side of the GamePad's page, and where the page went.

Y brings up the keyboard.

    make screentest

In Cemu 2.6 it runs at vsync, with the composer as fast as it may getting a new page up every frame
and at a page every 40 ms 25 a second, and nothing unsupported but the TV scale and enable calls,
which Cemu doesn't need. Its read-back only sees black there, since Cemu keeps what the GPU draws
on the Mac's GPU, so the checks mean something on the console only, all but 19 to 24. Cemu has no
swkbd of its own either: the keyboard gets made and asked for, but calculating and drawing it are
calls Cemu doesn't support. Cemu also leaves out every rect in `GX2CopySurfaceEx` that isn't the
whole surface, and the console copies each one, so the screen's dirty-rect copies can only be
checked on the console. Cemu takes CPU writes into textures at a swap whatever
`GX2Invalidate` says, so it can't check an invalidate's range either, only the arithmetic behind it.

## texmaptest

The compositor's checks, with no JavaScript, so it runs in Cemu too. It's set up the way an app on
the engine is: the engine runs on a thread of its own on GX2's core and makes the GL calls, and
the main thread puts a frame up at every vsync, the two sharing the screen's GPU lock. Small layer
trees go through GraphicsLayerTextureMapper the way a page's layers do
(`WebKitLegacy/wiiu/CompositorChecks.cpp`), TextureMapper composites each one into a GL
framebuffer, and the pixels read back get checked:

- placement: where layers land and which way up, painted ones and solid color ones
- opacity over an opaque layer, premultiplied
- a layer turned 30 degrees, drawn with its edges antialiased
- clipping to a parent's bounds (the scissor), a turned parent's bounds (the stencil buffer) and a
  rounded rect (the shader)
- a group at half opacity whose children overlap, which goes through a surface of its own
- grayscale, blur and drop shadow
- a layer that moves without being painted again
- the video's box on a layer of its own: what's under it cleared, its border, what it paints after
  the clear and a layer over it left alone; faded, moved and clipped; inside a group, which the
  clear doesn't get out of; inside a scroller's contents, 3 pixels a frame for six frames, with the
  box reported where each frame's scroll put it; and inside a group a transform moves
- a layer clipped to its bounds whose contents move by its bounds origin, the way a composited
  scroller's do, set once the way a script's scroll sets it and once the way a user's does
- fifty layers, half of them see-through, moving over thirty frames, for what a frame costs
- a layer much taller than a tile, painted whole, that grows twice, once with part of the new
  area marked dirty and once with none, gets moved to show each piece and then shrinks: the tiles
  already painted keep what they have, the ones that changed or came new get painted whole, and
  nothing shows past its new bottom
- a layer three tiles tall with a small rect marked dirty in its top tile and another in its bottom
  one: each gets painted where it is, and the tile between them isn't painted at all
- a layer several views tall, moved down and back and grown while away: only the tiles near the
  view get painted and hold textures, and what changed or grew far away shows once it's near
- a layer with text, an image scaled up, a rounded rect, a gradient, a box-shadow and an inset one,
  a clip and a transparency layer, painted directly and then recorded and replayed, which has to
  come out the same to the pixel
- the same layer painted through a buffer and then in place, and a rect across the edge between
  two tiles painted again both ways, which have to come out the same to the pixel, with only the
  rect painted again
- a layer several views tall with no time for the tiles near the view: the ones in the view get
  painted and one near it too, the others near it wait until an update has time for them, and what
  changed in a tile while it waited shows once it's in the view
- last, a page through a View with script off, laid out and given its layers by WebCore and
  composited by the View, then again with the video box on a block in the page's flow, and a page
  whose content scrolls inside an element: the element scrolls on the compositor, its content
  moves, and a small step paints nothing but the scrollbars, whose thumb moves

Every scene also checks that each program came from the shader cache and no draw was left out.
Results go to `sd:/wiiu/texmaptest/results.txt` and the system log, each scene to
`shots/<name>.png` next to it, and then all of them show on the TV and the GamePad, each under its
name and how its checks went.

    make texmaptest

The 138 checks before recorded paint pass in Cemu 2.6 but two, and recorded paint's 7 pass there
too. The pages' 28 can't run there, since Cemu can't run JavaScriptCore. The two are rects far
apart's rects painted again: Cemu goes on
drawing what a tile's texture held before the GL layer wrote over it in place, where the console
draws what's there now. Cemu copies what the GPU draws into a linear texture back into the
console's memory at GX2DrawDone, which is what `glReadPixels` reads through. The same goes for
painted in place and visible tiles first: their tile counts pass in Cemu, and their pixels painted
again over a tile's old content, or into memory another tile just gave back, mean something on
the console only. It hands out its one
font for all four of the console's font types, and fontconfig dies scanning the four copies before
any check runs, so those ran with the copies left out of the engine's fonts. The first run
after Cemu's shader cache is cleared can leave draws out while it compiles, and its times don't say
anything about the console's.

## painttest

How Cairo and pixman scale across Espresso's three cores, with nothing of WebKit's in the app. It
links Cairo, pixman and FreeType from `build/deps-wiiu` and needs no engine build. A 1536x1536 px
page gets painted in 512 px or 256 px ARGB32 tiles on 1, 2 and 3 threads, pinned to cores 1, 0
and 2, each thread taking the next tile off one queue. The workloads are fills, rounded rects,
linear gradients, a 320x180 image scaled to the tile's size with Cairo's default filter, circles
under a box blur, and glyph runs in CafeStd, which FreeType reads from the system's copy with
`FT_New_Memory_Face`, no fontconfig. Each workload runs with a font and source image per thread;
image and text run again with one source surface and one set of scaled fonts shared by all
threads, and text once more with a global lock around each glyph run, the way WebCore paints text.
A run is one warm-up pass and three timed ones, and every tile's checksum has to match the one-thread
run of its workload. After the painting it times calloc, memcpy and `DCFlushRange` of 1 MiB blocks
on each core alone and on all three at once, and malloc and free pairs alone and between tiles on
1 and 3 painting threads. 5 s after "done" it goes back to the menu.

    make painttest
    sd:/wiiu/apps/painttest.wuhb
    sd:/wiiu/painttest/results.txt    what it logs, which the system log gets too

Each "paint" line gives Mpx/s, the speedup over one thread, the best pass, the worst tile and how
many tiles each core took. The result lines at the end have the 3-core speedup of every workload,
whether fill and image reach 1.6x, and how many runs had every checksum match. A run whose
checksums came out different says DIFFER. `make painttest-tsan` builds the same main.cpp for the
Mac against the Cairo and FreeType that pkg-config finds, with no pinning, and runs it under
ThreadSanitizer. It checks the harness and Cairo's locking, not Espresso.

## gx2test

GX2 experiments on their own, wut and the screen's quad shader and nothing else. Each one sets up
its surfaces, runs, and logs `<name> = <verdict>; <details>`, where the verdict is ok or wrong
against what hardware should do, unsupported when nothing reached memory, measured when there's
no fixed answer, or "timing not meaningful" when the GPU clock doesn't run, which is Cemu. The
functional ones read small linear results back on the CPU: layouts from
GX2CalcSurfaceSizeAndAlignment against the browser UI kit's 685 surfaces and the addrlib
formulas, 16-bit and BC texels read through a draw, one pattern sampled from linear, 1D and 2D
tiled copies, GX2CopySurface into 1D tiled against a CPU tiler and to 2D tiled and back for
RGBA8, BC1, BC3, BC4 and BC5, over, add and multiply layered into MEM1 and MEM2 targets, what a
GX2CopySurface or GX2ClearColor between two draws does to the bound state, GX2Invalidate over a
CPU change that crosses a 256-byte boundary, and DMAECopyMem with each swap mode. The timings
only mean something on the console: a 1280x720 texture sampled linear and tiled, 100 to 3000
small quads a frame with the CPU's draw step timed, GX2SetContextState 0 to 10 times a frame, and
cache flushes and 1 MiB copies. Last it copies RGBA8 into BC surfaces and back, which hasn't been
tried on hardware.

    make gx2test
    sd:/wiiu/apps/gx2test.wuhb
    sd:/wiiu/gx2test/results.txt    what it logs, which the system log gets too
    sd:/wiiu/gx2test/skip.txt       optional, name prefixes to skip, one a line

The screen is blue while it runs, then green with nothing wrong or red with something wrong, and
5 s after "done" it goes back to the menu. In Cemu a drawn tiled target copied into linear and a
clear never reach memory, textures only pick up CPU changes at a swap, and the GPU clock doesn't
run, so those cases only mean something on the console.
