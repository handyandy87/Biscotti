// Writes the script window.wiiu.community comes from to the file named on the command line, for
// community-bridge-test.js. make community-bridge-test runs both.

#include "CommunityBridge.h"

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: community-script script-file\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "w");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    fputs(Biscotti::communityScript(), file);
    fclose(file);
    return 0;
}
