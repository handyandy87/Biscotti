// Writes the script window.wiiu.app comes from and its key map to the files named on the command
// line, for app-test.js, after checking each key in the map is one the GamePad's table sends with
// the same code. make app-test runs both.

#include "AppBridge.h"
#include "GamePadControls.h"

#include <cstdio>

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
        fprintf(stderr, "usage: app-script script-file keys-file\n");
        return 2;
    }
    int failures = 0;
    for (auto& key : Biscotti::kAppKeys) {
        auto pad = Present::findPadKey(key.name);
        bool ok = pad.name && pad.code == key.code;
        printf("%s %s %d is in the GamePad's table%s\n", ok ? "PASS" : "FAIL", key.name, key.code, ok ? "" : " with that code");
        if (!ok)
            failures++;
    }
    if (failures)
        return 1;
    return write(argv[1], Biscotti::appScript()) && write(argv[2], Biscotti::appKeysJSON()) ? 0 : 1;
}
