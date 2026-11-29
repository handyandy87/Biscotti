/*
 * Where the engine's nn_olv.rpl comes from. An app whose CMake calls biscotti_olv_import links the
 * library as a launch import, so the loader brings it in before main and a revival's start-up patch
 * covers it. Without the import the engine acquires the library late. A revival's patch can also
 * hook a library loaded later, but a late copy isn't reliably patched and can keep Nintendo's host.
 * Plain C++, so the Mac tests the choice and the lines.
 */

#pragma once

namespace Biscotti {
namespace Community {

enum class OlvSource {
    // The app links nn_olv.rpl and the loader listed it before the engine asked.
    LaunchImport,
    // The app links it, but the loader doesn't list it. The engine acquires it as it would late.
    ImportNotListed,
    // The app doesn't link it. The engine acquires it late.
    Late,
};

// linked: the app has BiscottiOlvLaunchImport. listed: the loader lists nn_olv.rpl before the
// engine's acquire.
inline OlvSource olvSource(bool linked, bool listed)
{
    if (!linked)
        return OlvSource::Late;
    return listed ? OlvSource::LaunchImport : OlvSource::ImportNotListed;
}

// The log line for each, printed once per process.
inline const char* olvSourceLine(OlvSource source)
{
    switch (source) {
    case OlvSource::LaunchImport:
        return "nn_olv: from the launch import";
    case OlvSource::ImportNotListed:
        return "nn_olv: the app links it, but the loader doesn't list it, acquiring it late";
    case OlvSource::Late:
        break;
    }
    return "nn_olv: loaded late, the revival patch may not cover it";
}

} // namespace Community
} // namespace Biscotti
