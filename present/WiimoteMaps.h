// The Wii Remote, Nunchuk, Classic Controller and Pro Controller as one button space, and the
// tables that turn those buttons into actions. Nothing of the console's in it: the native masks
// below are the values padscore's headers give, as plain numbers.

#pragma once

#include <cstdint>
#include <vector>

namespace Present {

// Remote is the core remote alone, with or without MotionPlus.
enum class WiimoteKind : uint8_t { None, Remote, Nunchuk, Classic, Pro };

// What an app maps to its keys. None frees a button in an override.
enum class WiimoteAction : uint8_t {
    None,
    Up, Down, Left, Right, Select, Back, PlayPause, Info, Rewind, FastForward,
    PrevItem, NextItem, Red, Green, Yellow, Blue, PageUp, PageDown, Search, Home, End
};

// One bit per button across every kind. The stick directions are set by WiimoteLogic from the
// analog values, the same way for every kind, not from the native emulation bits.
namespace WiimoteButton {
enum : uint32_t {
    A = 1u << 0,
    B = 1u << 1,
    One = 1u << 2,
    Two = 1u << 3,
    Plus = 1u << 4,
    Minus = 1u << 5,
    Home = 1u << 6,
    Up = 1u << 7,
    Down = 1u << 8,
    Left = 1u << 9,
    Right = 1u << 10,
    Z = 1u << 11,
    C = 1u << 12,
    X = 1u << 13,
    Y = 1u << 14,
    L = 1u << 15,
    R = 1u << 16,
    ZL = 1u << 17,
    ZR = 1u << 18,
    StickL = 1u << 19,
    StickR = 1u << 20,
    LUp = 1u << 21,
    LDown = 1u << 22,
    LLeft = 1u << 23,
    LRight = 1u << 24,
    RUp = 1u << 25,
    RDown = 1u << 26,
    RLeft = 1u << 27,
    RRight = 1u << 28,
};
constexpr uint32_t DPad = Up | Down | Left | Right;
constexpr uint32_t StickLDirections = LUp | LDown | LLeft | LRight;
constexpr uint32_t StickRDirections = RUp | RDown | RLeft | RRight;
constexpr uint32_t StickDirections = StickLDirections | StickRDirections;
}

// WPADExtensionType values.
namespace WiimoteExtension {
constexpr uint8_t Core = 0x00;
constexpr uint8_t Nunchuk = 0x01;
constexpr uint8_t Classic = 0x02;
constexpr uint8_t MotionPlus = 0x05;
constexpr uint8_t MotionPlusNunchuk = 0x06;
constexpr uint8_t MotionPlusClassic = 0x07;
constexpr uint8_t Pro = 0x1f;
constexpr uint8_t NotFound = 0xfd;
constexpr uint8_t Unknown = 0xff;
}

inline WiimoteKind wiimoteKindOf(uint8_t extension)
{
    switch (extension) {
    case WiimoteExtension::Core:
    case WiimoteExtension::MotionPlus:
        return WiimoteKind::Remote;
    case WiimoteExtension::Nunchuk:
    case WiimoteExtension::MotionPlusNunchuk:
        return WiimoteKind::Nunchuk;
    case WiimoteExtension::Classic:
    case WiimoteExtension::MotionPlusClassic:
        return WiimoteKind::Classic;
    case WiimoteExtension::Pro:
        return WiimoteKind::Pro;
    default:
        return WiimoteKind::None;
    }
}

// A native bit and the unified one it becomes.
struct WiimoteNativeBit {
    uint32_t native;
    uint32_t unified;
};

// KPADStatus::hold, the core remote. Z and C are here too while a Nunchuk is in.
constexpr WiimoteNativeBit kWiimoteCoreBits[] = {
    { 0x0001, WiimoteButton::Left }, { 0x0002, WiimoteButton::Right }, { 0x0004, WiimoteButton::Down },
    { 0x0008, WiimoteButton::Up }, { 0x0010, WiimoteButton::Plus }, { 0x0100, WiimoteButton::Two },
    { 0x0200, WiimoteButton::One }, { 0x0400, WiimoteButton::B }, { 0x0800, WiimoteButton::A },
    { 0x1000, WiimoteButton::Minus }, { 0x2000, WiimoteButton::Z }, { 0x4000, WiimoteButton::C },
    { 0x8000, WiimoteButton::Home },
};

// KPADStatus::nunchuk.hold, without its stick emulation bits.
constexpr WiimoteNativeBit kWiimoteNunchukBits[] = {
    { 0x2000, WiimoteButton::Z }, { 0x4000, WiimoteButton::C },
};

// KPADStatus::classic.hold and pro.hold share these low bits, without the stick emulation bits.
// The stick clicks are the Pro Controller's only.
constexpr WiimoteNativeBit kWiimoteClassicBits[] = {
    { 0x00000001, WiimoteButton::Up }, { 0x00000002, WiimoteButton::Left }, { 0x00000004, WiimoteButton::ZR },
    { 0x00000008, WiimoteButton::X }, { 0x00000010, WiimoteButton::A }, { 0x00000020, WiimoteButton::Y },
    { 0x00000040, WiimoteButton::B }, { 0x00000080, WiimoteButton::ZL }, { 0x00000200, WiimoteButton::R },
    { 0x00000400, WiimoteButton::Plus }, { 0x00000800, WiimoteButton::Home }, { 0x00001000, WiimoteButton::Minus },
    { 0x00002000, WiimoteButton::L }, { 0x00004000, WiimoteButton::Down }, { 0x00008000, WiimoteButton::Right },
};
constexpr WiimoteNativeBit kWiimoteProClickBits[] = {
    { 0x00010000, WiimoteButton::StickR }, { 0x00020000, WiimoteButton::StickL },
};

inline uint32_t wiimoteUnifyBits(uint32_t native, const WiimoteNativeBit* table, int count)
{
    uint32_t unified = 0;
    for (int i = 0; i < count; ++i) {
        if (native & table[i].native)
            unified |= table[i].unified;
    }
    return unified;
}

// The native holds of one sample as unified buttons. core is KPADStatus::hold, extension the
// extension's own hold (nunchuk, classic or pro), 0 for a remote alone.
inline uint32_t wiimoteUnify(WiimoteKind kind, uint32_t core, uint32_t extension)
{
    auto unify = [](uint32_t bits, const auto& table) {
        return wiimoteUnifyBits(bits, table, static_cast<int>(sizeof(table) / sizeof(table[0])));
    };
    switch (kind) {
    case WiimoteKind::Remote:
        return unify(core, kWiimoteCoreBits) & ~(WiimoteButton::Z | WiimoteButton::C);
    case WiimoteKind::Nunchuk:
        return unify(core, kWiimoteCoreBits) | unify(extension, kWiimoteNunchukBits);
    case WiimoteKind::Classic:
        return unify(extension, kWiimoteClassicBits);
    case WiimoteKind::Pro:
        return unify(extension, kWiimoteClassicBits) | unify(extension, kWiimoteProClickBits);
    default:
        return 0;
    }
}

// The D-pad in the sideways grip, as the hand sees it: the pad's Up points left, so it moves left.
inline uint32_t wiimoteRotateSideways(uint32_t buttons)
{
    using namespace WiimoteButton;
    uint32_t rotated = buttons & ~DPad;
    if (buttons & Up)
        rotated |= Left;
    if (buttons & Down)
        rotated |= Right;
    if (buttons & Left)
        rotated |= Down;
    if (buttons & Right)
        rotated |= Up;
    return rotated;
}

struct WiimoteBinding {
    uint32_t button;
    WiimoteAction action;
};

// A chord: modifier held, then button, sends action. The modifier's own action then waits for its
// release, and doesn't go at all once a chord was used.
struct WiimoteChord {
    uint32_t modifier;
    uint32_t button;
    WiimoteAction action;
};

inline std::vector<WiimoteBinding> wiimoteDefaultMap(WiimoteKind kind)
{
    using namespace WiimoteButton;
    using A_ = WiimoteAction;
    std::vector<WiimoteBinding> moves {
        { Up, A_::Up }, { Down, A_::Down }, { Left, A_::Left }, { Right, A_::Right },
    };
    std::vector<WiimoteBinding> leftStick {
        { LUp, A_::Up }, { LDown, A_::Down }, { LLeft, A_::Left }, { LRight, A_::Right },
    };
    std::vector<WiimoteBinding> map;
    auto add = [&map](const std::vector<WiimoteBinding>& rows) { map.insert(map.end(), rows.begin(), rows.end()); };
    switch (kind) {
    case WiimoteKind::Remote:
        add(moves);
        add({ { A, A_::Select }, { Two, A_::Select }, { B, A_::Back }, { One, A_::Back },
            { Plus, A_::PlayPause }, { Minus, A_::Info } });
        break;
    case WiimoteKind::Nunchuk:
        add(moves);
        add(leftStick);
        add({ { Z, A_::Select }, { A, A_::Select }, { C, A_::Back }, { B, A_::Back }, { One, A_::Rewind },
            { Two, A_::FastForward }, { Plus, A_::PlayPause }, { Minus, A_::Info } });
        break;
    // L, R, ZL and ZR carry the GamePad default's keys (page up and down, home and end), so a Classic
    // or Pro Controller pages the way the GamePad does in an app that keeps the default.
    case WiimoteKind::Classic:
    case WiimoteKind::Pro:
        add(moves);
        add(leftStick);
        add({ { A, A_::Select }, { B, A_::Back }, { Plus, A_::PlayPause }, { Minus, A_::Info },
            { L, A_::PageUp }, { R, A_::PageDown }, { ZL, A_::Home }, { ZR, A_::End },
            { X, A_::Red }, { Y, A_::Green }, { RUp, A_::PageUp }, { RDown, A_::PageDown } });
        if (kind == WiimoteKind::Pro)
            add({ { StickL, A_::Yellow }, { StickR, A_::Blue } });
        break;
    case WiimoteKind::None:
        break;
    }
    return map;
}

// The chords WIIMOTE_CHORDS=1 turns on.
inline std::vector<WiimoteChord> wiimoteDefaultChords(WiimoteKind kind)
{
    using namespace WiimoteButton;
    using A_ = WiimoteAction;
    if (kind == WiimoteKind::Remote) {
        return { { B, Left, A_::Rewind }, { B, Right, A_::FastForward }, { B, Down, A_::PrevItem },
            { B, Up, A_::NextItem } };
    }
    if (kind == WiimoteKind::Nunchuk)
        return { { C, Left, A_::PrevItem }, { C, Right, A_::NextItem } };
    return { };
}

// map with rows replaced or added: a row for a button already in map takes its place, so an
// override row with WiimoteAction::None frees that button.
inline std::vector<WiimoteBinding> wiimoteOverride(std::vector<WiimoteBinding> map, const std::vector<WiimoteBinding>& rows)
{
    for (auto& row : rows) {
        bool replaced = false;
        for (auto& existing : map) {
            if (existing.button == row.button) {
                existing.action = row.action;
                replaced = true;
            }
        }
        if (!replaced)
            map.push_back(row);
    }
    return map;
}

} // namespace Present
