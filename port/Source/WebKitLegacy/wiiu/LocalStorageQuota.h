/*
 * WEBKIT_LOCALSTORAGE_MB: the per-origin localStorage quota in whole MiB. Unset or empty is 64.
 * Accepted values are 0 to 2047. Anything else (a sign, a fraction, trailing text, a number past
 * 2047) is invalid and gives 64. Plain C++, so the Mac can test it.
 */

#pragma once

#include <cerrno>
#include <cstdlib>

namespace Biscotti {

constexpr unsigned long defaultLocalStorageMegabytes = 64;
constexpr unsigned long maxLocalStorageMegabytes = 2047;

inline unsigned long parseLocalStorageMegabytes(const char* value)
{
    if (!value || !*value)
        return defaultLocalStorageMegabytes;
    if (*value < '0' || *value > '9')
        return defaultLocalStorageMegabytes;
    char* end = nullptr;
    errno = 0;
    unsigned long megabytes = strtoul(value, &end, 10);
    if (errno || *end || megabytes > maxLocalStorageMegabytes)
        return defaultLocalStorageMegabytes;
    return megabytes;
}

} // namespace Biscotti
