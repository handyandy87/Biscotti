// swkbd's keys alone (AppearKeyboard), which wut only declares as unk_ fields. swkbd writes what's
// typed into a char16 buffer the app owns and calls the app's receiver when it changes. The
// receiver is a Green Hills C++ object: word 0 points at a table of 8-byte entries
// { int16 delta, int16 0, u32 fn }, and swkbd calls slot N's fn, at 8 * N + 4, with r3 = the
// receiver. Pointers are the console's 32 bits, so the structs hold them as uint32_t.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace Present {
namespace SwkbdKeys {

// KeyboardArg's receiverArg, the same 0x18 bytes as wut's ReceiverArg.
struct ReceiverArg {
    // The Receiver below.
    uint32_t receiver { 0 };
    // char16 buffer swkbd writes the text into, and its size in units, the NUL included.
    uint32_t buffer { 0 };
    int32_t bufferUnits { 0 };
    // Most characters it takes, -1 for no limit.
    int32_t charLimit { -1 };
    int32_t cursor { 0 };
    // Where the selection starts, -1 for none.
    int32_t selectFrom { -1 };
};
static_assert(sizeof(ReceiverArg) == 0x18, "ReceiverArg is 0x18 bytes");
static_assert(offsetof(ReceiverArg, receiver) == 0x00, "receiver at 0x00");
static_assert(offsetof(ReceiverArg, buffer) == 0x04, "buffer at 0x04");
static_assert(offsetof(ReceiverArg, bufferUnits) == 0x08, "bufferUnits at 0x08");
static_assert(offsetof(ReceiverArg, charLimit) == 0x0C, "charLimit at 0x0C");
static_assert(offsetof(ReceiverArg, cursor) == 0x10, "cursor at 0x10");
static_assert(offsetof(ReceiverArg, selectFrom) == 0x14, "selectFrom at 0x14");

// What slot 1 gets: the range of the buffer that changed.
struct DirtyInfo {
    int32_t from;
    int32_t to;
};
static_assert(sizeof(DirtyInfo) == 8, "DirtyInfo is 8 bytes");

struct VtableEntry {
    int16_t delta { 0 };
    int16_t zero { 0 };
    uint32_t fn { 0 };
};

// Entry 0 is type info, left empty. Slot 1 is the text changing (DirtyInfo*), slot 2 the
// cursor moving (0 left, 1 right, 2 home, 3 end). No destructor slot.
struct Vtable {
    VtableEntry info;
    VtableEntry dirty;
    VtableEntry cursor;
};
static_assert(sizeof(VtableEntry) == 8, "vtable entries are 8 bytes");
static_assert(offsetof(Vtable, dirty) + offsetof(VtableEntry, fn) == 0x0C, "slot 1 fn at 0x0C");
static_assert(offsetof(Vtable, cursor) + offsetof(VtableEntry, fn) == 0x14, "slot 2 fn at 0x14");

// The receiver. Its vtable has to be word 0. The rest is the app's: counts for the log.
struct Receiver {
    uint32_t vtable { 0 };
    uint32_t dirties { 0 };
    uint32_t moves { 0 };
    int32_t lastFrom { -1 };
    int32_t lastTo { -1 };
};
static_assert(offsetof(Receiver, vtable) == 0, "the vtable pointer is word 0");

inline void noteDirty(Receiver& receiver, const DirtyInfo& info)
{
    ++receiver.dirties;
    receiver.lastFrom = info.from;
    receiver.lastTo = info.to;
}

inline void noteMove(Receiver& receiver) { ++receiver.moves; }

// Units of buffer for a field: its limit, 1024 with none, never less than the text it opens
// with, never more than kMaxUnits, plus the NUL. The page sets the limit and the text, so the cap
// keeps either from sizing the allocation.
constexpr int kNoLimitUnits = 1024;
constexpr int kMaxUnits = 65535;
inline int bufferUnits(int maxLength, size_t initialUnits)
{
    size_t units = maxLength > 0 ? static_cast<size_t>(maxLength) : kNoLimitUnits;
    if (units < initialUnits)
        units = initialUnits;
    if (units > static_cast<size_t>(kMaxUnits))
        units = kMaxUnits;
    return static_cast<int>(units + 1);
}

// Whether text of this many UTF-16 units fits a buffer from bufferUnits.
inline bool fits(size_t initialUnits) { return initialUnits <= static_cast<size_t>(kMaxUnits); }

// How many UTF-16 units UTF-8 text makes: one per lead byte, two for a four byte lead.
inline size_t utf16Units(const std::string& text)
{
    size_t units = 0;
    for (char c : text) {
        auto byte = static_cast<unsigned char>(c);
        if ((byte & 0xc0) != 0x80)
            units += byte >= 0xf0 ? 2 : 1;
    }
    return units;
}

// The arg for a buffer holding the text it opens with, cursor at its end, nothing selected.
inline ReceiverArg receiverArg(uint32_t receiver, uint32_t buffer, int units, int maxLength, size_t initialUnits)
{
    ReceiverArg arg;
    arg.receiver = receiver;
    arg.buffer = buffer;
    arg.bufferUnits = units;
    arg.charLimit = maxLength > 0 ? (maxLength < units - 1 ? maxLength : units - 1) : -1;
    arg.cursor = static_cast<int32_t>(initialUnits);
    arg.selectFrom = -1;
    return arg;
}

// What's in the buffer, up to its NUL. A '\n' at the end is the Enter key, so it comes off and
// enter is set.
struct Typed {
    std::u16string text;
    bool enter { false };
};
inline Typed read(const char16_t* buffer, int units)
{
    Typed typed;
    if (!buffer || units <= 0)
        return typed;
    int length = 0;
    while (length < units && buffer[length])
        ++length;
    typed.text.assign(buffer, length);
    while (!typed.text.empty() && (typed.text.back() == u'\n' || typed.text.back() == u'\r')) {
        typed.text.pop_back();
        typed.enter = true;
    }
    return typed;
}

// How many units the buffer's text runs to, up to its NUL.
inline int length(const char16_t* buffer, int units)
{
    int length = 0;
    while (buffer && length < units && buffer[length])
        ++length;
    return length;
}

// Whether a cursor or selection start can sit at a place in text of this many units: inside it,
// and not between the two halves of a surrogate pair.
inline bool onBoundary(const char16_t* buffer, int length, int at)
{
    if (!buffer || at < 0 || at > length)
        return false;
    if (at == 0 || at == length)
        return true;
    bool splits = buffer[at - 1] >= 0xd800 && buffer[at - 1] < 0xdc00 && buffer[at] >= 0xdc00 && buffer[at] < 0xe000;
    return !splits;
}

// A selection from one place to the cursor. from is -1 for none.
struct Selection {
    int from { -1 };
    int cursor { 0 };
};

// Whether swkbd can take this selection over the buffer's text: the text ends in a NUL inside
// the buffer, both ends are on a boundary within it, and the start isn't past the cursor.
inline bool selectionValid(const char16_t* buffer, int units, const Selection& selection)
{
    if (!buffer || units <= 0)
        return false;
    int end = length(buffer, units);
    if (end >= units)
        return false;
    if (selection.from < 0)
        return onBoundary(buffer, end, selection.cursor);
    return selection.from <= selection.cursor && onBoundary(buffer, end, selection.from) && onBoundary(buffer, end, selection.cursor);
}

// All of the buffer's text selected, the cursor at its end. False, and nothing selected, when
// there's no text or the selection wouldn't be one swkbd can take.
inline bool selectAll(const char16_t* buffer, int units, Selection& all)
{
    all = Selection();
    if (!buffer || units <= 0)
        return false;
    Selection wanted { 0, length(buffer, units) };
    if (wanted.cursor <= 0 || !selectionValid(buffer, units, wanted))
        return false;
    all = wanted;
    return true;
}

// Puts text at the end of what's in the buffer, or in place of all of it with replace, as much as
// the buffer and the character limit (-1 for none) take, never half a surrogate pair. The buffer
// stays NUL ended. Returns the units put in.
inline int paste(char16_t* buffer, int units, int charLimit, const std::u16string& text, bool replace)
{
    if (!buffer || units <= 0)
        return 0;
    int at = replace ? 0 : length(buffer, units);
    int room = units - 1 - at;
    if (charLimit >= 0 && charLimit - at < room)
        room = charLimit - at;
    int take = room < 0 ? 0 : static_cast<int>(text.size()) < room ? static_cast<int>(text.size()) : room;
    if (take > 0 && take < static_cast<int>(text.size()) && text[take - 1] >= 0xd800 && text[take - 1] < 0xdc00)
        --take;
    for (int index = 0; index < take; ++index)
        buffer[at + index] = text[index];
    if (at + take < units)
        buffer[at + take] = 0;
    return take;
}

} // namespace SwkbdKeys
} // namespace Present
