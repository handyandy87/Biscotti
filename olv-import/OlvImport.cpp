// nn_olv.rpl as a launch import, for an app that posts to Miiverse. biscotti_olv_import in
// olv-import.cmake adds this file to the app. The reference to wut's stub for nn::olv::Initialize is
// what keeps the RPX's import of nn_olv.rpl; the library name alone isn't. The engine finds
// BiscottiOlvLaunchImport through a weak reference and takes it as the app having the import.

#include <cstdint>

extern "C" int32_t Initialize__Q2_2nn3olvFPCQ3_2nn3olv15InitializeParam(const void* param);

// Where the import's Initialize stub sits, for the engine's log.
extern "C" uint32_t BiscottiOlvLaunchImport()
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Initialize__Q2_2nn3olvFPCQ3_2nn3olv15InitializeParam));
}
