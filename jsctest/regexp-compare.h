// Compares a run of regexp/runner.js with the reference results and formats the report.
//
// Both texts are what runRegexps returns: "P <index> <set> <flags> <pattern prefix>" for each
// pattern, then "<index>.<subject> <result>" for each subject, or "<index> E" for a pattern
// that doesn't compile. Results are offsets only, so the report never holds subject text.

#pragma once

#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace RegExpCompare {

struct Report {
    std::vector<std::string> lines;
    unsigned patterns { 0 };
    unsigned passed { 0 };
    unsigned mismatched { 0 };
    unsigned cases { 0 };
    unsigned casesDiffering { 0 };
    bool ok() const { return !mismatched; }
};

namespace detail {

struct Pattern {
    std::string id;
    std::string label; // "<set> /<prefix>/<flags>"
    bool error { false };
    std::map<unsigned, std::string> results;
};

inline std::vector<std::string> splitLines(const std::string& text)
{
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!line.empty())
            lines.push_back(line);
        start = end + 1;
    }
    return lines;
}

// Patterns in the order the text has them, with a map from index to place.
inline std::vector<Pattern> parse(const std::string& text)
{
    std::vector<Pattern> patterns;
    std::map<std::string, size_t> where;
    for (const auto& line : splitLines(text)) {
        if (line.compare(0, 2, "P ") == 0) {
            // P <index> <set> <flags> <prefix>, the prefix may hold spaces and is last.
            size_t a = line.find(' ', 2);
            size_t b = a == std::string::npos ? a : line.find(' ', a + 1);
            size_t c = b == std::string::npos ? b : line.find(' ', b + 1);
            if (c == std::string::npos)
                continue;
            Pattern p;
            p.id = line.substr(2, a - 2);
            std::string flags = line.substr(b + 1, c - b - 1);
            p.label = line.substr(a + 1, b - a - 1) + " /" + line.substr(c + 1) + "/" + (flags == "-" ? "" : flags);
            where[p.id] = patterns.size();
            patterns.push_back(p);
            continue;
        }
        size_t space = line.find(' ');
        if (space == std::string::npos)
            continue;
        std::string key = line.substr(0, space);
        std::string result = line.substr(space + 1);
        size_t dot = key.find('.');
        auto it = where.find(dot == std::string::npos ? key : key.substr(0, dot));
        if (it == where.end())
            continue;
        if (dot == std::string::npos)
            patterns[it->second].error = result == "E";
        else
            patterns[it->second].results[static_cast<unsigned>(std::strtoul(key.c_str() + dot + 1, nullptr, 10))] = result;
    }
    return patterns;
}

// A result split at ; / and -, so a difference is named by which number it is.
inline std::vector<std::string> fields(const std::string& result)
{
    std::vector<std::string> out;
    std::string current;
    for (char c : result) {
        if (c == ';' || c == '/' || c == '-') {
            out.push_back(current);
            current.clear();
        } else
            current += c;
    }
    out.push_back(current);
    return out;
}

inline std::string clip(const std::string& text)
{
    return text.size() > 80 ? text.substr(0, 80) + "..." : text;
}

} // namespace detail

inline Report compare(const std::string& reference, const std::string& actual)
{
    using namespace detail;
    Report report;
    auto expected = parse(reference);
    auto got = parse(actual);
    std::map<std::string, const Pattern*> gotById;
    for (const auto& p : got)
        gotById[p.id] = &p;

    for (const auto& want : expected) {
        ++report.patterns;
        report.cases += static_cast<unsigned>(want.results.size());
        auto it = gotById.find(want.id);
        std::string first;
        unsigned differing = 0;
        if (it == gotById.end()) {
            first = "not in the run";
            differing = static_cast<unsigned>(want.results.size());
        } else {
            const Pattern& have = *it->second;
            if (have.error != want.error) {
                first = std::string("compile ") + (want.error ? "failed in the reference" : "failed in the run");
                differing = 1;
            }
            for (const auto& [subject, result] : want.results) {
                auto r = have.results.find(subject);
                if (r != have.results.end() && r->second == result)
                    continue;
                ++differing;
                if (!first.empty())
                    continue;
                std::string gotResult = r == have.results.end() ? "(none)" : r->second;
                auto a = fields(result);
                auto b = fields(gotResult);
                size_t k = 0;
                while (k < a.size() && k < b.size() && a[k] == b[k])
                    ++k;
                first = "subject " + std::to_string(subject) + " offset " + std::to_string(k) + ": expected " + clip(result) + " got " + clip(gotResult);
            }
        }
        if (first.empty()) {
            ++report.passed;
            report.lines.push_back("PASS " + want.id + " " + want.label);
        } else {
            ++report.mismatched;
            report.casesDiffering += differing;
            report.lines.push_back("MISMATCH " + want.id + " " + want.label + " " + first);
        }
    }
    report.lines.push_back("regexp cases: " + std::to_string(report.patterns) + " patterns, " + std::to_string(report.passed) + " PASS, "
        + std::to_string(report.mismatched) + " MISMATCH, " + std::to_string(report.cases) + " cases, " + std::to_string(report.casesDiffering) + " differ");
    return report;
}

} // namespace RegExpCompare
