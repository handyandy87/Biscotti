// posixprobe on the Mac: the same rows against the Mac's libc, for the harness logic. Takes the folder
// the file rows use and the results file. The lines go to results.txt and stdout.
//   posixprobe-mac <work dir> <results.txt> [skip list]

#include "Probe.h"

#include <cstdio>
#include <cstring>

namespace {
FILE* results;
void emit(const char* row, const char* status, const char* detail)
{
    printf("posixprobe: %s %s %s\n", row, status, detail);
    if (results)
        fprintf(results, "posixprobe: %s %s %s\n", row, status, detail);
}
}

int main(int argc, char** argv)
{
    if (argc != 3 && argc != 4) {
        fprintf(stderr, "usage: %s <work dir> <results.txt> [skip list]\n", argv[0]);
        return 2;
    }
    results = fopen(argv[2], "w");
    if (argc == 4)
        posixprobe::setSkipList(argv[3]);
    posixprobe::runFileRows(argv[1], emit);
    posixprobe::runThreadRows(emit);
    posixprobe::runTimeRows(emit);
    posixprobe::runSocketRows(emit);
    posixprobe::runEntropyRows(emit);
    posixprobe::runLinkRows(emit);
    if (results)
        fclose(results);
    return 0;
}
