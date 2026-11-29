// Writes the script window.wiiu.videoplayer comes from to the file named on the command line, for
// videomode-test.js. make videomode-test runs both.

#include "VideoMode.h"

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: videomode-script file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::VideoMode::script(), file);
    fclose(file);
    return 0;
}
