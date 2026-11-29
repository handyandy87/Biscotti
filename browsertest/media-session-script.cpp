// Writes the script navigator.mediaSession comes from to the file named on the command line, for
// media-session-test.js. make bridge-test runs both.

#include "MediaSessionBridge.h"

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: media-session-script file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::mediaSessionScript(), file);
    fclose(file);
    return 0;
}
