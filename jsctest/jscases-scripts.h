// The JS cases as the build puts it in the RPX: each script under jscases/scripts by its path there,
// sorted, plus jscases/runner.js and jscases/reference.txt, and jscases/expected.txt in a build with
// JSCASES_EXPECTED_TEXT on (empty in any other).

#pragma once

struct JSCasesScript {
    const char* name;
    const char* source;
};

extern const char kJSCasesRunnerJS[];
extern const char kJSCasesReferenceTXT[];
extern const char kJSCasesExpectedTXT[];
extern const JSCasesScript kJSCasesScripts[];
extern const unsigned kJSCasesScriptCount;
