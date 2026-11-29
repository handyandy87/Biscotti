#include "envfile.h"

namespace browsertest {

std::vector<std::pair<std::string, std::string>> parseEnvironment(const std::string& text)
{
    std::vector<std::pair<std::string, std::string>> entries;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        size_t equals = line.find('=');
        if (line.empty() || line[0] == '#' || equals == std::string::npos || equals == 0)
            continue;
        entries.emplace_back(line.substr(0, equals), line.substr(equals + 1));
    }
    return entries;
}

std::vector<EnvironmentLine> layerEnvironment(const std::string& contentText, const std::string& sdText)
{
    auto content = parseEnvironment(contentText);
    auto sd = parseEnvironment(sdText);
    std::vector<EnvironmentLine> lines;
    for (auto& [key, value] : content) {
        bool overridden = false;
        for (auto& entry : sd)
            overridden = overridden || entry.first == key;
        lines.push_back({ key, value, true, overridden });
    }
    for (auto& [key, value] : sd)
        lines.push_back({ key, value, false, false });
    return lines;
}

} // namespace browsertest
