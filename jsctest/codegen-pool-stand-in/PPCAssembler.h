#pragma once

// The repatch queue's declarations from the port's PPCAssembler.h, which ExecutableAllocatorWiiU.cpp
// defines.

#include "JSExportMacros.h"
#include <wtf/Function.h>

namespace JSC {

JS_EXPORT_PRIVATE bool repatchOffPoolThread();
JS_EXPORT_PRIVATE void queueRepatch(Function<void()>&&);
JS_EXPORT_PRIVATE void runQueuedRepatches();
JS_EXPORT_PRIVATE void runQueuedRepatchesAtFinalize();

} // namespace JSC
