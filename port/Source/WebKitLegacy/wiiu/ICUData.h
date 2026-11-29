#pragma once

#include <unicode/putil.h>
#include <unicode/udata.h>

namespace Biscotti {

// The archive stays in memory for the app's lifetime. Call before any ICU users start.
inline void installICUData(const void* data, UErrorCode& error)
{
    // Data lookups stay in memory so they never wait on stdio's shared file lock.
    // An empty search path also keeps missing entries from probing for another archive.
    u_setDataDirectory("");
    udata_setFileAccess(UDATA_NO_FILES, &error);
    udata_setCommonData(data, &error);
}

}
