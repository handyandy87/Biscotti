// Compares the JS cases's records (jscases/runner.js) with the reference and formats the report.
//
// A record is "<script> <value>", the script's path under jscases/scripts. Lines starting with #
// aren't records. check() takes one record at a time, so the console logs each script's line as
// soon as it ran, and finish() adds the scripts the run never recorded and the summary.

#pragma once

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace JSCasesCompare {

struct Reference {
    std::vector<std::string> names;
    std::map<std::string, std::string> values;
};

struct Tally {
    std::string tier;
    unsigned scripts { 0 };
    unsigned passed { 0 };
    unsigned mismatched { 0 };
    std::set<std::string> seen;
    // Set by checkTier() when the run can't be on the tier it's labeled with.
    std::string tierProblem;
    bool ok() const { return !mismatched && scripts && tierProblem.empty(); }
};

struct Report {
    std::vector<std::string> lines;
    Tally tally;
    bool ok() const { return tally.ok(); }
};

namespace detail {

inline std::vector<std::string> splitLines(const std::string& text)
{
    std::vector<std::string> lines;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!line.empty() && line[0] != '#')
            lines.push_back(line);
        start = end + 1;
    }
    return lines;
}

inline void split(const std::string& record, std::string& name, std::string& value)
{
    size_t space = record.find(' ');
    name = record.substr(0, space);
    value = space == std::string::npos ? std::string() : record.substr(space + 1);
}

inline std::string clip(const std::string& text)
{
    return text.size() > 80 ? text.substr(0, 80) + "..." : text;
}

} // namespace detail

inline Reference parse(const std::string& text)
{
    Reference reference;
    for (const auto& line : detail::splitLines(text)) {
        std::string name, value;
        detail::split(line, name, value);
        if (!reference.values.count(name))
            reference.names.push_back(name);
        reference.values[name] = value;
    }
    return reference;
}

inline std::string check(const Reference& reference, const std::string& record, Tally& tally)
{
    std::string name, value;
    detail::split(record, name, value);
    ++tally.scripts;
    tally.seen.insert(name);
    auto it = reference.values.find(name);
    if (it != reference.values.end() && it->second == value) {
        ++tally.passed;
        return "PASS " + name;
    }
    ++tally.mismatched;
    std::string head = "MISMATCH " + name + " " + tally.tier + ": ";
    if (it == reference.values.end())
        return head + "not in the reference";
    const std::string& want = it->second;
    std::string hot = want + " !hot ";
    if (value.compare(0, hot.size(), hot) == 0) {
        std::string rest = value.substr(hot.size());
        size_t space = rest.find(' ');
        return head + "hot call " + rest.substr(0, space) + " gave " + detail::clip(space == std::string::npos ? std::string() : rest.substr(space + 1)) + ", the first gave the reference's " + detail::clip(want);
    }
    return head + "expected " + detail::clip(want) + " got " + detail::clip(value);
}

inline std::vector<std::string> finish(const Reference& reference, Tally& tally)
{
    std::vector<std::string> lines;
    for (const auto& name : reference.names) {
        if (tally.seen.count(name))
            continue;
        ++tally.scripts;
        ++tally.mismatched;
        lines.push_back("MISMATCH " + name + " " + tally.tier + ": not in the run");
    }
    if (!tally.tierProblem.empty())
        lines.push_back("MISMATCH tier " + tally.tier + ": " + tally.tierProblem);
    lines.push_back("js cases " + tally.tier + ": " + std::to_string(tally.scripts) + " scripts, " + std::to_string(tally.passed) + " PASS, "
        + std::to_string(tally.mismatched) + " MISMATCH");
    return lines;
}

inline Report compare(const std::string& referenceText, const std::string& run, const std::string& tier)
{
    Report report;
    report.tally.tier = tier;
    Reference reference = parse(referenceText);
    for (const auto& record : detail::splitLines(run))
        report.lines.push_back(check(reference, record, report.tally));
    for (auto& line : finish(reference, report.tally))
        report.lines.push_back(line);
    return report;
}

// Whether a script is one JSCTEST_JS_CASE picks: the setting is a list of substrings of script
// names, separated by commas.
inline bool selected(const std::string& filter, const std::string& name)
{
    size_t start = 0;
    while (start <= filter.size()) {
        size_t end = filter.find(',', start);
        if (end == std::string::npos)
            end = filter.size();
        std::string part = filter.substr(start, end - start);
        if (!part.empty() && name.find(part) != std::string::npos)
            return true;
        start = end + 1;
    }
    return false;
}

// A value as runner.js shows it, split into the items of its outer array (at the commas that
// aren't inside a string or a nested array or object). Anything else is one item.
inline std::vector<std::string> items(const std::string& value)
{
    if (value.size() < 2 || value.front() != '[' || value.back() != ']')
        return { value };
    std::vector<std::string> out;
    std::string current;
    int depth = 0;
    bool inString = false;
    for (size_t i = 1; i + 1 < value.size(); ++i) {
        char c = value[i];
        if (inString) {
            if (c == '\\' && i + 2 < value.size()) {
                current += c;
                c = value[++i];
            } else if (c == '"')
                inString = false;
        } else if (c == '"')
            inString = true;
        else if (c == '[' || c == '{')
            ++depth;
        else if (c == ']' || c == '}')
            --depth;
        else if (c == ',' && !depth) {
            out.push_back(current);
            current.clear();
            continue;
        }
        current += c;
    }
    if (value.size() > 2)
        out.push_back(current);
    return out;
}

// The most of one script's value the case mode writes out.
constexpr size_t kCaseValueLimit = 64 * 1024;

// The case mode's lines for one script: a head line, then the value one item to a line. With the
// expected value, an item that matches is "  = <i> <item>", one that doesn't is "  - <i> <expected>"
// and "  + <i> <got>". Without it every item is "  + <i> <got>". got and expected are the values
// in full, without the script name.
inline std::vector<std::string> caseLines(const std::string& name, const std::string& got, const std::string* expected)
{
    std::vector<std::string> lines;
    auto bounded = [](const std::string& text) {
        return text.size() > kCaseValueLimit ? text.substr(0, kCaseValueLimit) : text;
    };
    std::vector<std::string> gotItems = items(bounded(got));
    std::string head = "case " + name + ": " + std::to_string(got.size()) + " chars, " + std::to_string(gotItems.size()) + " items";
    if (got.size() > kCaseValueLimit)
        head += ", cut at 64 KiB";
    if (!expected) {
        lines.push_back(head + ", no expected text in this build");
        for (size_t i = 0; i < gotItems.size(); ++i)
            lines.push_back("  + " + std::to_string(i) + " " + gotItems[i]);
        return lines;
    }
    std::vector<std::string> wantItems = items(bounded(*expected));
    size_t differ = 0;
    for (size_t i = 0; i < std::max(gotItems.size(), wantItems.size()); ++i)
        differ += i >= gotItems.size() || i >= wantItems.size() || gotItems[i] != wantItems[i];
    lines.push_back(head + (got == *expected ? ", same as expected" : ", expected " + std::to_string(wantItems.size()) + " items, " + std::to_string(differ) + " differ"));
    for (size_t i = 0; i < std::max(gotItems.size(), wantItems.size()); ++i) {
        std::string index = std::to_string(i);
        if (i < gotItems.size() && i < wantItems.size() && gotItems[i] == wantItems[i]) {
            lines.push_back("  = " + index + " " + gotItems[i]);
            continue;
        }
        if (i < wantItems.size())
            lines.push_back("  - " + index + " " + wantItems[i]);
        if (i < gotItems.size())
            lines.push_back("  + " + index + " " + gotItems[i]);
    }
    return lines;
}

// The tier a run is on, from WEBKIT_JIT and WEBKIT_DFG the way the engine reads them: unset and 1
// are on, debug is on with logging, anything else is off. interp with the baseline JIT off or not
// in the build, jit or jit-debug with it on, and dfg or dfg-debug when the DFG is on too and in the
// build. hasJIT and hasDFG say what the build has.
inline std::string tierName(const char* webkitJIT, const char* webkitDFG = nullptr, bool hasJIT = true, bool hasDFG = true)
{
    auto on = [](const char* value) { return !value || !strcmp(value, "1") || !strcmp(value, "debug"); };
    auto debug = [](const char* value) { return value && !strcmp(value, "debug"); };
    if (!hasJIT || !on(webkitJIT))
        return "interp";
    if (hasDFG && on(webkitDFG))
        return debug(webkitDFG) ? "dfg-debug" : "dfg";
    return debug(webkitJIT) ? "jit-debug" : "jit";
}

// A jit or dfg label holds only if the JIT could compile on the JSC thread when the run started, and
// a dfg one only if the DFG gave code for at least one function by the end. Without that the scripts
// still pass on the interpreter. A run of some scripts only (JSCTEST_JS_CASE) isn't held to the DFG
// part, since a few scripts may never get hot.
inline void checkTier(Tally& tally, bool couldCompileAtStart, unsigned successfulDFGCompiles, bool allScripts)
{
    if (tally.tier.compare(0, 3, "jit") && tally.tier.compare(0, 3, "dfg"))
        return;
    if (!couldCompileAtStart)
        tally.tierProblem = "the JIT couldn't compile on this thread";
    else if (!tally.tier.compare(0, 3, "dfg") && allScripts && !successfulDFGCompiles)
        tally.tierProblem = "no DFG compile gave code";
}

} // namespace JSCasesCompare
