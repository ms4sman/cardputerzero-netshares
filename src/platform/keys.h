/*
 * SPDX-License-Identifier: MIT
 *
 * Key codes and helpers shared by the device and desktop input paths.
 *
 * Keys are LVGL key codes (LV_KEY_*), printable ASCII characters, or the
 * special codes below for keys LVGL has no code for.
 */

#pragma once

#include "lvgl.h"

#include <cstdint>

namespace platform {

constexpr uint32_t kSpecialKeyBase  = 0x200000U;
constexpr uint32_t kKeyPrintScreen  = kSpecialKeyBase | 18U;
constexpr uint32_t kKeyHelp         = kSpecialKeyBase | 19U;
constexpr uint32_t kKeyPageUp       = kSpecialKeyBase | 20U;
constexpr uint32_t kKeyPageDown     = kSpecialKeyBase | 21U;

// Tab and Shift+Tab arrive as LV_KEY_NEXT and LV_KEY_PREV.
constexpr uint32_t kKeyTab      = LV_KEY_NEXT;
constexpr uint32_t kKeyShiftTab = LV_KEY_PREV;

enum class KeyPhase : uint8_t {
    Press,      // key went down
    Repeat,     // key held, auto-repeat
    LongPress,  // key held past the long-press threshold (sent once)
};

inline bool is_printable(uint32_t key) {
    return key >= 32 && key <= 126;
}

// Outside text entry, F/X/Z/C act as Up/Down/Left/Right without fn
// (CardputerZero key specification). Inside text entry they are letters.
inline bool is_up(uint32_t key, bool text_entry) {
    return key == LV_KEY_UP || (!text_entry && (key == 'f' || key == 'F'));
}
inline bool is_down(uint32_t key, bool text_entry) {
    return key == LV_KEY_DOWN || (!text_entry && (key == 'x' || key == 'X'));
}
inline bool is_left(uint32_t key, bool text_entry) {
    return key == LV_KEY_LEFT || (!text_entry && (key == 'z' || key == 'Z'));
}
inline bool is_right(uint32_t key, bool text_entry) {
    return key == LV_KEY_RIGHT || (!text_entry && (key == 'c' || key == 'C'));
}

} // namespace platform
