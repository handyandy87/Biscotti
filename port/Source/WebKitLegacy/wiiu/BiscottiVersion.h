/*
 * The engine's version, which Biscotti.h brings in. From 1.0, major goes up for a change that
 * breaks apps. At 0.x minor does that job too: a new minor can change what's public, and anything
 * added goes up a minor either way. patch goes up for a fix with nothing an app calls changed in
 * shape. window.wiiu has its own version, in BridgeVersion.h, which pages read and which moves
 * apart from this one.
 *
 * Each declaration's comment starts with how settled it is: Public, Provisional or Internal, which
 * webkit/docs/sdk/stability.md explains and lists.
 */

#pragma once

// Public.
#define BISCOTTI_VERSION_MAJOR 0
// Public.
#define BISCOTTI_VERSION_MINOR 2
// Public.
#define BISCOTTI_VERSION_PATCH 0

// Public.
// One number to compare against: 0.1.0 is 100, 1.2.3 is 10203.
#define BISCOTTI_VERSION (BISCOTTI_VERSION_MAJOR * 10000 + BISCOTTI_VERSION_MINOR * 100 + BISCOTTI_VERSION_PATCH)

// Public.
#define BISCOTTI_VERSION_STRING "0.2.0"

// Public.
// In front of a declaration on its way out, with what to use instead: BISCOTTI_DEPRECATED("use X").
// The compiler warns where code uses it.
#define BISCOTTI_DEPRECATED(message) __attribute__((deprecated(message)))

namespace Biscotti {

// Public.
// BISCOTTI_VERSION as the engine the app links was built with, which can differ from the one the
// app was compiled against when the two come from different checkouts.
int version();

// Public.
// BISCOTTI_VERSION_STRING the same way.
const char* versionString();

} // namespace Biscotti
