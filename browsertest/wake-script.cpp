// Writes the script window.wiiu.wake comes from to the file named on the command line, for
// wake-test.js. make wake-bridge-test runs both.

#include "WakeBridge.h"

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: wake-script script-file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::wakeScript(), file);
    fclose(file);
    return 0;
}
