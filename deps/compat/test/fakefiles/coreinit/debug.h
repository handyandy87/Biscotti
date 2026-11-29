// coreinit's OSReport, answered by the Mac test.
#pragma once

void OSReport(const char* format, ...) __attribute__((format(printf, 1, 2)));
