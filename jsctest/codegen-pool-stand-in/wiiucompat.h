#pragma once

// The app log's levels and line call, which the pool tests take into their report list.
enum { WIIU_LOG_ERROR, WIIU_LOG_WARN, WIIU_LOG_INFO, WIIU_LOG_DEBUG };
void wiiu_diag_line(int level, const char* format, ...) __attribute__((format(printf, 2, 3)));
