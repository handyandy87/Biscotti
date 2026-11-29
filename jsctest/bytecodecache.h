// jsctest's bytecode cache mode. Each script gets a SourceProvider with JavaScriptCore's cache
// hooks, after the jsc shell's ShellSourceProvider. A script with no usable cache file gets its
// bytecode encoded while it's evaluated, and finish() writes it to the SD. A script with one gets
// the file read into a malloc'd buffer and is evaluated from it. So run 1 writes and run 2 reads.
// Only this file's .cpp includes JavaScriptCore's private headers.

#pragma once

#include <JavaScriptCore/JavaScript.h>

#include <functional>
#include <memory>
#include <string>

namespace jsctest {

class BytecodeCache {
public:
    // Cache files go in dir, which gets made if it isn't there.
    BytecodeCache(std::string dir, std::function<void(const std::string&)> log);
    ~BytecodeCache();

    // Evaluates source as name, like JSEvaluateScript. Returns the ms it took, negative when it
    // threw, with the exception in *exception.
    double evaluate(JSGlobalContextRef, const std::string& source, const std::string& name, JSValueRef* exception);

    // Writes the cache of every script that had none, then logs the totals.
    void finish();

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace jsctest
