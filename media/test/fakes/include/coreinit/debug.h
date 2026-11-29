// OSReport for the Mac checks, onto stderr.

#pragma once

#include <stdarg.h>
#include <stdio.h>

static inline void OSReport(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
}
