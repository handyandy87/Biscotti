// The web features Safari ships that WebCore::Settings leaves off, and the env.txt value that
// turns them back off. No WebCore types, so a Mac test builds it alone.

#pragma once

#include <cstring>

namespace WebParity {

// setting is the WebCore::Settings name, api the page-visible name the probe page looks for.
struct Feature {
    const char* setting;
    const char* api;
};

inline constexpr Feature kFeatures[] = {
    { "PermissionsAPIEnabled", "navigator.permissions" },
    { "StorageAPIEnabled", "navigator.storage" },
    { "StorageAPIEstimateEnabled", "navigator.storage.estimate" },
    { "CompressionStreamEnabled", "CompressionStream" },
    { "LazyImageLoadingEnabled", "img loading=lazy" },
    { "UserActivationAPIEnabled", "navigator.userActivation" },
};

inline constexpr unsigned kFeatureCount = sizeof(kFeatures) / sizeof(kFeatures[0]);

// WEBKIT_WEB_PARITY: on unless it is 0 or off.
inline bool enabled(const char* value)
{
    return !value || (strcmp(value, "0") && strcmp(value, "off"));
}

} // namespace WebParity
