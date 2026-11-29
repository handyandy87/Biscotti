// Writes the script window.wiiu.idle comes from to the file named on the command line, for
// idle-test.js. make bridge-test runs both.

#include "IdleBridge.h"

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: idle-script file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::idleScript(), file);
    fclose(file);
    return 0;
}
