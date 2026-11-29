// Mac test for jscases/embed.cmake: every script in the generated file has to be its file byte for
// byte, in sorted order, and so do the runner and the reference.
//   jscases-embed-test <jscases folder>

#include "jscases-scripts.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static std::string slurp(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: jscases-embed-test <jscases folder>\n");
        return 2;
    }
    std::string dir = argv[1];
    int failures = 0;
    if (slurp(dir + "/runner.js") != kJSCasesRunnerJS || slurp(dir + "/reference.txt") != kJSCasesReferenceTXT) {
        fprintf(stderr, "runner.js or reference.txt differs from its file\n");
        failures++;
    }
    for (unsigned i = 0; i < kJSCasesScriptCount; ++i) {
        if (slurp(dir + "/scripts/" + kJSCasesScripts[i].name) != kJSCasesScripts[i].source) {
            fprintf(stderr, "%s differs from its file\n", kJSCasesScripts[i].name);
            failures++;
        }
        if (i && strcmp(kJSCasesScripts[i - 1].name, kJSCasesScripts[i].name) >= 0) {
            fprintf(stderr, "%s is out of order\n", kJSCasesScripts[i].name);
            failures++;
        }
    }
    if (!kJSCasesScriptCount)
        failures++;
    if (failures)
        return 1;
    printf("jscases-embed-test ok, %u scripts\n", kJSCasesScriptCount);
    return 0;
}
