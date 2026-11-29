// Writes the script window.wiiu.trailer comes from to the file named on the command line, for
// trailer-test.js. make trailer-bridge-test runs both.

#include "TrailerBridge.h"

#include <cstdio>
#include <string>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: trailer-script script-file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::trailerScript(), file);
    fclose(file);
    printf("%d\n", Biscotti::kTrailerWhyLimit);
    return 0;
}
