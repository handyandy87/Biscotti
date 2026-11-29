// NativeAssets' way into the browser title on the console: its own FS client, unlocked through
// libmocha, reading /vol/storage_mlc01/sys/title/00050030/<path> through a 64-byte aligned bounce
// buffer, 64 KiB a call. When libmocha won't start, the same paths are read as plain files, which
// is how Cemu's copy of the title is reached. When neither opens, begin() says why
// and the title reads as off.
// end() shuts libmocha down, so an app that uses libmocha itself loads its assets before it starts
// libmocha or after it's done with it.
//
// Internal.

#pragma once

#include "NativeAssets.h"

#include <coreinit/filesystem.h>

#include <cstdint>

namespace Present {

class MochaTitleFiles : public AssetFiles {
public:
    MochaTitleFiles();
    ~MochaTitleFiles() override;

    bool begin(std::string& why) override;
    int64_t size(const std::string& path) override;
    int read(const std::string& path, size_t cap, std::vector<uint8_t>& out) override;
    // Deletes the client and lets go of libmocha, so nothing of the app's waits on them later.
    void end() override;
    const char* route() const override { return "mocha"; }

private:
    std::string fullPath(const std::string&) const;

    FSClient* m_client { nullptr };
    FSCmdBlock* m_block { nullptr };
    uint8_t* m_bounce { nullptr };
    bool m_mocha { false };
};

// The title's folder through open and opendir. begin() fails when the folder can't be opened.
class PlainTitleFiles : public StdioAssetFiles {
public:
    PlainTitleFiles();
    bool begin(std::string& why) override;
    const char* route() const override { return "plain"; }
};

struct TitleRoutes {
    MochaTitleFiles mocha;
    PlainTitleFiles plain;
};

// Mocha first, plain files when Mocha can't start.
class TitleFiles : private TitleRoutes, public FallbackFiles {
public:
    TitleFiles()
        : FallbackFiles(mocha, plain)
    {
    }
};

} // namespace Present
