#include "config.h"
#include "ConsoleTextWiiU.h"

#include "Element.h"
#include "HTMLNames.h"
#include "JSNode.h"
#include "Node.h"
#include <JavaScriptCore/CatchScope.h>
#include <JavaScriptCore/DateInstance.h>
#include <JavaScriptCore/ErrorInstance.h>
#include <JavaScriptCore/JSCInlines.h>
#include <JavaScriptCore/JSFunction.h>
#include <JavaScriptCore/JSONObject.h>
#include <JavaScriptCore/ScriptArguments.h>
#include <JavaScriptCore/Symbol.h>
#include <cmath>
#include <limits>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringBuilder.h>

namespace WebCore {

static constexpr unsigned maxValueLength = 1000;

static String elementText(const Element& element)
{
    StringBuilder builder;
    builder.append('<', element.localName());
    if (element.hasID())
        builder.append(" id=\""_s, element.getIdAttribute(), '"');
    if (element.hasClass())
        builder.append(" class=\""_s, element.getAttribute(HTMLNames::classAttr), '"');
    builder.append('>');
    return builder.toString();
}

// Any value but a string at the top level, where a string goes in as it is.
static String valueText(JSC::JSGlobalObject* globalObject, JSC::JSValue value)
{
    auto& vm = globalObject->vm();
    auto scope = DECLARE_CATCH_SCOPE(vm);
    String text;
    if (value.isSymbol())
        text = JSC::asSymbol(value)->descriptiveString();
    else if (!value.isObject() || JSC::jsDynamicCast<JSC::ErrorInstance*>(value) || JSC::jsDynamicCast<JSC::DateInstance*>(value))
        text = value.toWTFString(globalObject);
    else if (value.isCallable())
        text = makeString("function "_s, JSC::getCalculatedDisplayName(vm, JSC::asObject(value)));
    else if (auto* node = JSNode::toWrapped(vm, value)) {
        auto* element = dynamicDowncast<Element>(*node);
        text = element ? elementText(*element) : node->nodeName();
    } else {
        text = JSC::JSONStringify(globalObject, value, 0u);
        if (scope.exception() || text.isNull()) {
            scope.clearException();
            text = value.toWTFString(globalObject);
        }
    }
    if (scope.exception()) {
        scope.clearException();
        return "?"_s;
    }
    if (text.length() > maxValueLength)
        return makeString(StringView(text).left(maxValueLength), "..."_s);
    return text;
}

// %d and %i as whole numbers, %f as it is, the way JavaScript writes numbers.
static String numberText(JSC::JSGlobalObject* globalObject, JSC::JSValue value, bool whole)
{
    auto scope = DECLARE_CATCH_SCOPE(globalObject->vm());
    double number = value.toNumber(globalObject);
    if (scope.exception()) {
        scope.clearException();
        number = std::numeric_limits<double>::quiet_NaN();
    }
    if (whole && std::isfinite(number))
        number = std::trunc(number);
    return JSC::jsNumber(number).toWTFString(globalObject);
}

static String argumentText(JSC::JSGlobalObject* globalObject, JSC::JSValue value)
{
    return value.isString() ? value.toWTFString(globalObject) : valueText(globalObject, value);
}

String consoleText(JSC::JSGlobalObject* globalObject, const Inspector::ScriptArguments& arguments)
{
    size_t count = arguments.argumentCount();
    if (!count)
        return { };

    StringBuilder builder;
    size_t next = 0;
    auto first = arguments.argumentAt(0);
    if (first.isString()) {
        String format = first.toWTFString(globalObject);
        if (count == 1)
            return format;
        next = 1;
        for (unsigned i = 0; i < format.length(); ++i) {
            auto character = format[i];
            auto specifier = i + 1 < format.length() ? format[i + 1] : 0;
            if (character != '%' || !specifier) {
                builder.append(character);
                continue;
            }
            if (specifier == '%') {
                builder.append('%');
                ++i;
                continue;
            }
            bool known = specifier == 's' || specifier == 'd' || specifier == 'i' || specifier == 'f' || specifier == 'o' || specifier == 'O' || specifier == 'c';
            if (!known || next >= count) {
                builder.append(character);
                continue;
            }
            ++i;
            auto argument = arguments.argumentAt(next++);
            if (specifier == 's')
                builder.append(argumentText(globalObject, argument));
            else if (specifier == 'd' || specifier == 'i')
                builder.append(numberText(globalObject, argument, true));
            else if (specifier == 'f')
                builder.append(numberText(globalObject, argument, false));
            else if (specifier == 'o' || specifier == 'O')
                builder.append(valueText(globalObject, argument));
            // %c styles what follows, which text has no use for.
        }
    }
    for (; next < count; ++next) {
        if (next)
            builder.append(' ');
        builder.append(argumentText(globalObject, arguments.argumentAt(next)));
    }
    return builder.toString();
}

} // namespace WebCore
