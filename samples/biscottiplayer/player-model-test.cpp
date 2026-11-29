// The checks for PlayerModel.h on the Mac.

#include "PlayerModel.h"

#include <cstdio>

using namespace BiscottiPlayer;

static int failures = 0;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

int main()
{
    CHECK(isMediaName("clip.mp4"));
    CHECK(isMediaName("CLIP.MP4"));
    CHECK(isMediaName("a b.m4v"));
    CHECK(isMediaName("live.ts"));
    CHECK(!isMediaName(".hidden.mp4"));
    CHECK(!isMediaName("notes.txt"));
    CHECK(!isMediaName("mp4"));
    CHECK(!isMediaName("clip.mp4.part"));
    CHECK(!isMediaName(""));

    CHECK(formatTime(0) == "0:00");
    CHECK(formatTime(7.9) == "0:07");
    CHECK(formatTime(754) == "12:34");
    CHECK(formatTime(3723) == "1:02:03");
    CHECK(formatTime(-5) == "0:00");
    CHECK(formatTime(0.0 / 0.0) == "0:00");

    CHECK(seekTarget(30, 10, 100) == 40);
    CHECK(seekTarget(30, -10, 100) == 20);
    CHECK(seekTarget(3, -10, 100) == 0);
    CHECK(seekTarget(95, 10, 100) == 99.5);
    CHECK(seekTarget(5, 10, 0) == 15);
    CHECK(seekTarget(0, 10, 0.2) == 0);

    CHECK(progress(50, 100) == 0.5);
    CHECK(progress(5, 0) == 0);
    CHECK(progress(150, 100) == 1);
    CHECK(progress(-1, 100) == 0);
    CHECK(filledWidth(25, 100, 400) == 100);
    CHECK(filledWidth(1, 0, 400) == 0);

    ListView view;
    view.count = 10;
    view.rows = 4;
    view.move(1);
    CHECK(view.selected == 1 && view.first == 0);
    view.move(3);
    CHECK(view.selected == 4 && view.first == 1);
    view.move(-5);
    CHECK(view.selected == 9 && view.first == 6);
    view.move(1);
    CHECK(view.selected == 0 && view.first == 0);
    ListView empty;
    empty.move(1);
    CHECK(empty.selected == 0 && empty.first == 0);
    ListView few;
    few.count = 2;
    few.rows = 5;
    few.move(1);
    CHECK(few.selected == 1 && few.first == 0);

    CHECK(shortName("clip.mp4", 20) == "clip.mp4");
    CHECK(shortName("a-very-long-file-name.mp4", 12) == "...-name.mp4");
    CHECK(shortName("abcdef", 3) == "abcdef");

    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("biscottiplayer-test: pass\n");
    return 0;
}
