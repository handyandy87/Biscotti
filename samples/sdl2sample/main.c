// sdl2sample: a window with a moving rectangle, one generated beep, and quit on HOME through
// SDL's quit event. It runs as its own app; a Biscotti app can't share the process with the port.
#include <SDL.h>
#include <math.h>
#include <stdlib.h>

enum { RATE = 48000, BEEP_MS = 200 };

static Sint16 *beep;
static Uint32 beepLen;

static void makeBeep(void)
{
    Uint32 frames = RATE * BEEP_MS / 1000;
    beep = malloc(frames * sizeof(Sint16));
    if (!beep)
        return;
    for (Uint32 i = 0; i < frames; i++) {
        double fade = 1.0 - (double)i / frames;
        beep[i] = (Sint16)(sin(2.0 * M_PI * 660.0 * i / RATE) * 8000.0 * fade);
    }
    beepLen = frames * sizeof(Sint16);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS) != 0) {
        SDL_Log("sdl2sample: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("sdl2sample", 0, 0, 1280, 720, 0);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED) : NULL;
    if (!ren) {
        SDL_Log("sdl2sample: window or renderer failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_Log("sdl2sample: video up\n");

    makeBeep();
    SDL_AudioSpec want = { 0 }, have;
    want.freq = RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (dev)
        SDL_PauseAudioDevice(dev, 0);
    SDL_Log("sdl2sample: audio %s\n", dev ? "open" : "unavailable");

    int x = 0, dx = 6, frame = 0, running = 1;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                SDL_Log("sdl2sample: quit event\n");
                running = 0;
            }
        }
        x += dx;
        int bounced = 0;
        if (x < 0 || x > 1280 - 160) {
            dx = -dx;
            x += dx;
            bounced = 1;
        }
        if (bounced && dev && beep) {
            SDL_ClearQueuedAudio(dev);
            SDL_QueueAudio(dev, beep, beepLen);
        }
        SDL_SetRenderDrawColor(ren, 20, 24, 40, 255);
        SDL_RenderClear(ren);
        SDL_SetRenderDrawColor(ren, 240, 160, 40, 255);
        SDL_Rect r = { x, 280, 160, 160 };
        SDL_RenderFillRect(ren, &r);
        SDL_RenderPresent(ren);
        if (frame++ % 120 == 0)
            SDL_Log("sdl2sample: frame %d x %d\n", frame - 1, x);
    }
    if (dev)
        SDL_CloseAudioDevice(dev);
    free(beep);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
