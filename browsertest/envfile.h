// The lines of an env.txt: one KEY=VALUE to a line, split at the first '=', so a value can hold more.
// Blank lines, lines starting with '#' and lines without an '=' or with nothing before it are
// skipped. A line ends at \n, and trailing spaces and \r come off it, so \r\n files read the same.
// The last line needs no newline, and an empty value is allowed.

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace browsertest {

std::vector<std::pair<std::string, std::string>> parseEnvironment(const std::string& text);

// One line of the two layers an app reads: the env.txt in the wuhb's content folder, then the one on
// the SD. Same parsing for both. A content line whose name the SD file also sets is overridden: the
// app skips it and logs it as such. SD lines are never overridden.
struct EnvironmentLine {
    std::string key;
    std::string value;
    bool fromContent { false };
    bool overridden { false };
};

// The content lines in file order, then the SD lines in file order.
std::vector<EnvironmentLine> layerEnvironment(const std::string& contentText, const std::string& sdText);

} // namespace browsertest
