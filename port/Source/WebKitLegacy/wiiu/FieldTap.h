// Tells a tap on the text field that already has focus from every other click. Focus arriving at a
// field or leaving one is reported to the app as it happens, so the only click that has to be told
// apart is the one that changes nothing: the pointer goes down and up on a focused field and no
// field takes or loses focus in between. A field is stood for by a pointer value, 0 for none.
// Plain C++ so the Mac can test it.

#pragma once

#include <cstdint>

namespace Biscotti {

class FieldTap {
public:
    // A text field took focus or lost it.
    void focusChanged() { ++m_changes; }

    // The pointer went down with focusedField focused, 0 when no text field is.
    void down(uintptr_t focusedField)
    {
        m_downField = focusedField;
        m_downChanges = m_changes;
    }

    // The pointer came up and focusedField is focused now. inside is whether the point is on the
    // field. True once for a tap on the field that had focus when the pointer went down.
    bool up(uintptr_t focusedField, bool inside)
    {
        bool tap = m_downField && focusedField == m_downField && m_changes == m_downChanges && inside;
        m_downField = 0;
        return tap;
    }

    // The pointer left the view or the page went away: no tap is in progress.
    void cancel() { m_downField = 0; }

private:
    uintptr_t m_downField { 0 };
    unsigned m_downChanges { 0 };
    unsigned m_changes { 0 };
};

} // namespace Biscotti
