# biscottiplayer

A media player for the Wii U. It plays MP4 and TS files from the SD card, with a progress bar and the
time drawn over the video. It's a native app: no browser engine in it.

## Putting a file on the SD

1. Run the app once. It makes `sd:/wiiu/biscottiplayer/media/` on the SD card.
2. Copy your MP4, M4V or TS files into that folder from a computer, or over FTP.
3. Start the app again. The files show up in a list on both screens.

The video has to be H.264 with AAC audio. Other codecs don't play.

## Playing a stream

Put a line in `sd:/wiiu/biscottiplayer/env.txt`:

    BISCOTTIPLAYER_URL=http://192.168.1.20:8000/clip.mp4

It shows up as the first entry in the list. The server has to answer range requests.

## Controls

| Where | Button | Does |
|---|---|---|
| List | Up, Down | pick a file |
| List | A | play it |
| Playing | A | pause and resume |
| Playing | L, R | back and forward 10 seconds (Minus and Plus on a Wii Remote) |
| Playing | B | back to the list |

The progress bar shows for a few seconds after any button, and stays up while paused. When a file ends
the list comes back. HOME suspends the app, and the file picks up where it was when you return.

## Log

`sd:/wiiu/biscottiplayer/log.txt` gets a line for each step:

    biscottiplayer: open clip.mp4 12.480
    biscottiplayer: first frame 640
    biscottiplayer: seek 8.000 18.000 310
    biscottiplayer: suspend
    biscottiplayer: resume
    biscottiplayer: end 12.480

## Building

    make -C webkit biscottiplayer-test    the list, clock and seek rules on the Mac
    cmake -S samples/biscottiplayer -B build/biscottiplayer -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake -DDEPS_PREFIX=<deps prefix>

Run the cmake line from the `webkit` folder. It makes `biscottiplayer.wuhb`.
