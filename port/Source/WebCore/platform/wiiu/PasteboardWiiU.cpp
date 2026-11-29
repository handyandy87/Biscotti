/*
 * Copyright (C) 2020-2022 Jacek Piszczek
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

// The pasteboard for the Wii U, from the MorphOS one. There's no system clipboard, so copy and
// paste go through one store that lasts as long as the app and every page shares. Images and
// files don't go on it.

#include "config.h"
#include "Pasteboard.h"

#include "DragData.h"
#include "NotImplemented.h"
#include "PasteboardStrategy.h"
#include "SelectionData.h"
#include <wtf/NeverDestroyed.h>

namespace WebCore {

enum ClipboardDataType {
    ClipboardDataTypeText,
    ClipboardDataTypeMarkup,
    ClipboardDataTypeURIList,
    ClipboardDataTypeURL,
    ClipboardDataTypeImage,
    ClipboardDataTypeUnknown
};

struct Clipboard {
    String text;
    String markup;
};

static Clipboard& clipboard()
{
    static NeverDestroyed<Clipboard> clipboard;
    return clipboard;
}

std::unique_ptr<Pasteboard> Pasteboard::createForCopyAndPaste(std::unique_ptr<PasteboardContext>&& context)
{
    return std::make_unique<Pasteboard>(WTFMove(context), "CLIPBOARD"_s);
}

Pasteboard::Pasteboard(std::unique_ptr<PasteboardContext>&& context, const String& name)
    : m_context(WTFMove(context))
    , m_selectionData(SelectionData())
    , m_name(name)
{
}

#if ENABLE(DRAG_SUPPORT)
Pasteboard::Pasteboard(std::unique_ptr<PasteboardContext>&& context, SelectionData& selectionData)
    : m_context(WTFMove(context))
    , m_selectionData(selectionData)
{
}

Pasteboard::Pasteboard(std::unique_ptr<PasteboardContext>&& context, SelectionData&& selectionData)
    : m_context(WTFMove(context))
    , m_selectionData(WTFMove(selectionData))
{
}
#endif

Pasteboard::Pasteboard(std::unique_ptr<PasteboardContext>&& context)
    : m_context(WTFMove(context))
{
}

bool Pasteboard::hasData()
{
    return !clipboard().text.isEmpty() || !clipboard().markup.isEmpty()
        || (m_selectionData && m_selectionData->hasCustomData());
}

Vector<String> Pasteboard::typesSafeForBindings(const String&)
{
    return { "text/plain;charset=utf-8"_s, "text/plain"_s, "text/uri-list"_s, "text/html"_s };
}

Vector<String> Pasteboard::typesForLegacyUnsafeBindings()
{
    return { "text/plain;charset=utf-8"_s, "text/plain"_s, "text/uri-list"_s, "text/html"_s };
}

String Pasteboard::readOrigin()
{
    if (m_selectionData) {
        if (auto* buffer = m_selectionData->customData())
            return PasteboardCustomData::fromSharedBuffer(*buffer).origin();
    }
    return { };
}

static ClipboardDataType selectionDataTypeFromHTMLClipboardType(const String& type)
{
    if (type == "text/plain"_s || type == "text/plain;charset=utf-8"_s)
        return ClipboardDataTypeText;
    if (type == "text/html"_s || type == "text/html;charset=utf-8"_s)
        return ClipboardDataTypeMarkup;
    if (type == "Files"_s || type == "text/uri-list"_s)
        return ClipboardDataTypeURIList;
    return ClipboardDataTypeUnknown;
}

String Pasteboard::readString(const String& type)
{
    switch (selectionDataTypeFromHTMLClipboardType(type)) {
    case ClipboardDataTypeText:
        return clipboard().text;
    case ClipboardDataTypeMarkup:
        return clipboard().markup;
    default:
        return { };
    }
}

String Pasteboard::readStringInCustomData(const String& type)
{
    if (m_selectionData) {
        if (auto* buffer = m_selectionData->customData())
            return PasteboardCustomData::fromSharedBuffer(*buffer).readStringInCustomData(type);
    }
    return { };
}

void Pasteboard::writeString(const String& type, const String& text)
{
    switch (selectionDataTypeFromHTMLClipboardType(type)) {
    case ClipboardDataTypeText:
    case ClipboardDataTypeUnknown:
        clipboard().text = text;
        break;
    case ClipboardDataTypeMarkup:
        clipboard().markup = text;
        break;
    default:
        break;
    }
}

void Pasteboard::clear()
{
    clipboard().text = { };
    clipboard().markup = { };
}

void Pasteboard::clear(const String& type)
{
    writeString(type, { });
}

void Pasteboard::read(PasteboardPlainText& text, PlainTextURLReadingPolicy, std::optional<size_t>)
{
    text.text = clipboard().text;
}

void Pasteboard::read(PasteboardWebContentReader&, WebContentReadingPolicy, std::optional<size_t>)
{
    notImplemented();
}

void Pasteboard::read(PasteboardFileReader&, std::optional<size_t>)
{
    notImplemented();
}

void Pasteboard::write(const PasteboardURL& url)
{
    writePlainText(url.url.string(), CanSmartReplace);
}

void Pasteboard::writeTrustworthyWebURLsPboardType(const PasteboardURL&)
{
    notImplemented();
}

void Pasteboard::write(const PasteboardImage&)
{
    notImplemented();
}

void Pasteboard::write(const PasteboardWebContent& content)
{
    if (!content.text.isEmpty())
        writePlainText(content.text, CanSmartReplace);
    if (!content.markup.isEmpty())
        writeString("text/html"_s, content.markup);
}

void Pasteboard::write(const PasteboardBuffer&)
{
}

Pasteboard::FileContentState Pasteboard::fileContentState()
{
    return FileContentState::NoFileOrImageData;
}

bool Pasteboard::canSmartReplace()
{
    return false;
}

void Pasteboard::writeMarkup(const String& markup)
{
    writeString("text/html"_s, markup);
}

void Pasteboard::writePlainText(const String& text, SmartReplaceOption)
{
    writeString("text/plain;charset=utf-8"_s, text);
}

void Pasteboard::writeCustomData(const Vector<PasteboardCustomData>& data)
{
    if (!m_selectionData || data.isEmpty())
        return;
    const auto& customData = data[0];
    customData.forEachPlatformString([this] (auto& type, auto& string) {
        writeString(type, string);
    });
    if (customData.hasSameOriginCustomData() || !customData.origin().isEmpty())
        m_selectionData->setCustomData(customData.createSharedBuffer());
}

void Pasteboard::write(const Color&)
{
    notImplemented();
}

#if ENABLE(DRAG_SUPPORT)
void Pasteboard::setDragImage(DragImage, const IntPoint&)
{
}

std::unique_ptr<Pasteboard> Pasteboard::createForDragAndDrop(std::unique_ptr<PasteboardContext>&& context)
{
    return std::make_unique<Pasteboard>(WTFMove(context), SelectionData());
}

std::unique_ptr<Pasteboard> Pasteboard::create(const DragData& dragData)
{
    ASSERT(dragData.platformData());
    return std::make_unique<Pasteboard>(dragData.createPasteboardContext(), *dragData.platformData());
}
#endif

} // namespace WebCore
