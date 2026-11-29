// Writes the script window.wiiu's foreground, event and exit come from to the file named on the
// command line, for lifecycle-test.js. make lifecycle-test runs both.

#include "Lifecycle.h"

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: lifecycle-script file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::lifecycleScript(), file);
    fclose(file);
    return 0;
}
