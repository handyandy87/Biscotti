// The saved pointer calibration's file step: the new text goes to path.new, then replaces path.
// Load reads path, and path.new when path is missing, which is all a power cut between the remove
// and the rename leaves. CardFile.h's calls, so no FILE*, and the Mac runs it on a temp folder.

#pragma once

#include "CardFile.h"

#include <string>

namespace Present {

inline bool readCalibrationText(const std::string& path, std::string& text)
{
    for (const std::string& name : { path, path + ".new" }) {
        char buffer[255];
        ssize_t got = readFileUpTo(name, buffer, sizeof buffer);
        if (got < 0)
            continue;
        text.assign(buffer, static_cast<size_t>(got));
        return true;
    }
    return false;
}

// Says whether path now holds text. A failed write removes the temp file; a failed rename leaves
// it, since it holds the whole new text and load falls back to it.
inline bool writeCalibrationText(const std::string& path, const std::string& text)
{
    return writeFileAtomic(path, text, AtomicOptions { ".new", false });
}

}
