// posixprobe's rows. Every row logs one line, "posixprobe: <row> <pass|fail|skip> <detail>", through
// the emit callback the host gives, so the Wii U app and the Mac build run the same code. A pass is
// what POSIX says; a row that fails on the console records what the platform does instead.

#pragma once

namespace posixprobe {

using Emit = void (*)(const char* row, const char* status, const char* detail);

// workDir is a folder the file rows may fill and empty. Each call emits its own rows.
void runFileRows(const char* workDir, Emit emit);
void runThreadRows(Emit emit);
void runTimeRows(Emit emit);
void runSocketRows(Emit emit);
void runEntropyRows(Emit emit);
// Rows to leave out, a space or newline separated list of row names. A row on the list emits
// "skip" with the reason "on the skip list" and doesn't run. Cemu needs it for the rows that
// take the emulator down.
void setSkipList(const char* names);
// One row per call in the wish list: pass "present at link" or skip "missing at link".
void runLinkRows(Emit emit);

}
