// A console call's arguments as one line of text, the way a browser's console shows them, since
// the embedding only gets text. A first string with %s, %d, %i, %f, %o, %O or %c in it takes the
// arguments after it, and the rest follow with a space between each. Strings go in as they are,
// errors as their name and message, elements as their tag with its id and class, functions by
// name, and other objects and arrays as JSON, or their toString when JSON can't have them, like a
// cycle. A value stops at a thousand characters.

#pragma once

#include <wtf/Forward.h>

namespace Inspector {
class ScriptArguments;
}

namespace JSC {
class JSGlobalObject;
}

namespace WebCore {

String consoleText(JSC::JSGlobalObject*, const Inspector::ScriptArguments&);

} // namespace WebCore
