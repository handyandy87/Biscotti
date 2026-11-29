// regexp-compare <reference.txt> <run.txt>: prints the report, exits 1 on any mismatch.

#include "../regexp-compare.h"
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
    if (argc != 3) {
        fprintf(stderr, "usage: regexp-compare <reference.txt> <run.txt>\n");
        return 2;
    }
    auto report = RegExpCompare::compare(slurp(argv[1]), slurp(argv[2]));
    for (const auto& line : report.lines)
        puts(line.c_str());
    return report.ok() ? 0 : 1;
}
