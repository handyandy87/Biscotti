// jscases-compare <reference.txt> <run.txt> <tier>: prints the report, exits 1 on any mismatch.

#include "../jscases-compare.h"
#include <cstdio>
#include <fstream>
#include <sstream>

static std::string slurp(const char* path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

int main(int argc, char** argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: jscases-compare <reference.txt> <run.txt> <tier>\n");
        return 2;
    }
    auto report = JSCasesCompare::compare(slurp(argv[1]), slurp(argv[2]), argv[3]);
    for (const auto& line : report.lines)
        puts(line.c_str());
    return report.ok() ? 0 : 1;
}
