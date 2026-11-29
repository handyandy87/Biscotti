// Writes the script window.wiiu.chat comes from and its limits to the files named on the command
// line, for chat-test.js. make chat-bridge-test runs both.

#include "ChatBridge.h"

#include <cstdio>
#include <string>

static bool write(const char* path, const std::string& text)
{
    FILE* file = fopen(path, "w");
    if (!file) {
        perror(path);
        return false;
    }
    fputs(text.c_str(), file);
    fclose(file);
    return true;
}

int main(int argc, char** argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: chat-script script-file limits-file\n");
        return 2;
    }
    return write(argv[1], Biscotti::chatScript()) && write(argv[2], Biscotti::chatLimitsJSON()) ? 0 : 1;
}
