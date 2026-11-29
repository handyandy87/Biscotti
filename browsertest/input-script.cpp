// Writes the script window.wiiu.input comes from to the file named on the command line, for
// input-test.js. make bridge-test runs both.

#include "InputBridge.h"

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: input-script file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::inputScript(), file);
    fclose(file);
    return 0;
}
