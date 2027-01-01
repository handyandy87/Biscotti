// Strings and properties between C++ and the JavaScriptCore C API, for the window.wiiu bindings.
#pragma once

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <string>

namespace Biscotti {

// A null string gives "".
inline JSValueRef toJSString(JSContextRef context, const char* string)
{
    JSStringRef jsString = JSStringCreateWithUTF8CString(string ? string : "");
    JSValueRef value = JSValueMakeString(context, jsString);
    JSStringRelease(jsString);
    return value;
}

inline JSValueRef toJSString(JSContextRef context, const std::string& string)
{
    return toJSString(context, string.c_str());
}

// "" when the value's own toString throws, with what it threw in exception.
inline std::string toStdString(JSContextRef context, JSValueRef value, JSValueRef* exception)
{
    JSStringRef jsString = JSValueToStringCopy(context, value, exception);
    if (!jsString)
        return { };
    std::string string(JSStringGetMaximumUTF8CStringSize(jsString), '\0');
    string.resize(JSStringGetUTF8CString(jsString, string.data(), string.size()) - 1);
    JSStringRelease(jsString);
    return string;
}

inline JSValueRef getProperty(JSContextRef context, JSObjectRef object, const char* name, JSValueRef* exception)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSValueRef value = JSObjectGetProperty(context, object, jsName, exception);
    JSStringRelease(jsName);
    return value;
}

inline void setProperty(JSContextRef context, JSObjectRef object, const char* name, JSValueRef value, JSPropertyAttributes attributes = kJSPropertyAttributeNone)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSObjectSetProperty(context, object, jsName, value, attributes, nullptr);
    JSStringRelease(jsName);
}

} // namespace Biscotti
