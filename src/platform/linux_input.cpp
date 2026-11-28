/*
 * SPDX-License-Identifier: MIT
 */

#include "linux_input.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#if !USE_DESKTOP
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#endif

#ifndef APP_KEY_INPUT_DEVICE
#define APP_KEY_INPUT_DEVICE ""
#endif

namespace platform {
namespace {

constexpr uint32_t kLongPressMs = 700;
// Held keys repeat in software: the CardputerZero keyboard driver (tca8418)
// has no autorepeat (no EV_REP), and doing it here behaves the same on the
// desktop. First repeat after kRepeatDelayMs, then every kRepeatIntervalMs.
constexpr uint32_t kRepeatDelayMs    = 350;
constexpr uint32_t kRepeatIntervalMs = 60;

KeyListener key_listener = nullptr;
void* key_listener_user_data = nullptr;
KeyReleaseListener key_release_listener = nullptr;
void* key_release_listener_user_data = nullptr;

uint32_t held_key = 0;
uint32_t held_since = 0;
uint32_t next_repeat_ms = 0;  // time since held_since at which to repeat next
bool long_press_sent = false;
lv_timer_t* hold_timer = nullptr;

bool repeats(uint32_t key);

bool emit(uint32_t key, KeyPhase phase) {
    return key_listener && key_listener(key, phase, key_listener_user_data);
}

// Runs while a key is held: sends software repeats and the long press.
void hold_timer_cb(lv_timer_t*) {
    if (!held_key) {
        return;
    }
    const uint32_t held_ms = lv_tick_elaps(held_since);
    if (repeats(held_key)) {
        while (held_key && held_ms >= next_repeat_ms) {
            next_repeat_ms += kRepeatIntervalMs;
            emit(held_key, KeyPhase::Repeat);
        }
    }
    if (held_key && !long_press_sent && held_ms >= kLongPressMs) {
        long_press_sent = true;
        emit(held_key, KeyPhase::LongPress);
    }
}

void start_hold_timer() {
    if (!hold_timer) {
        hold_timer = lv_timer_create(hold_timer_cb, 20, nullptr);
    }
    if (hold_timer) {
        lv_timer_resume(hold_timer);
        lv_timer_reset(hold_timer);
    }
}

// Keys that auto-repeat while held. Action keys (digits, Enter, Esc, Tab)
// deliberately do not: holding "delete" must not fire it repeatedly.
bool repeats(uint32_t key) {
    switch (key) {
        case LV_KEY_UP:
        case LV_KEY_DOWN:
        case LV_KEY_LEFT:
        case LV_KEY_RIGHT:
        case LV_KEY_BACKSPACE:
        case LV_KEY_DEL:
        case kKeyPageUp:
        case kKeyPageDown:
        case ' ':
            return true;
        default:
            return (key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z');
    }
}

void key_event_cb(lv_event_t*) {
    auto* indev = lv_indev_active();
    if (!indev) {
        return;
    }
    route_key(lv_indev_get_key(indev), lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED);
}

#if !USE_DESKTOP
// ---------------------------------------------------------------------------
// CardputerZero keyboard (evdev)
// ---------------------------------------------------------------------------

// The keyboard driver reports sym-layer symbols on otherwise unused key codes.
// The system keymap file is authoritative; this built-in copy (matching the
// stock image) is the fallback when it can't be read.
constexpr const char* kSymbolKeymapPath = "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map";

constexpr std::array<std::pair<uint16_t, char>, 32> kBuiltInSymbols{{
    {26, '!'}, {27, '@'}, {39, '#'},  {40, '$'}, {41, '%'}, {43, '^'}, {51, '&'},  {52, '*'},
    {53, '('}, {94, ')'}, {55, '~'},  {69, '`'}, {70, '_'}, {71, '-'}, {72, '+'},  {73, '='},
    {74, '['}, {75, ']'}, {76, '{'},  {77, '}'}, {79, ';'}, {80, ':'}, {81, '\''}, {82, '"'},
    {83, '<'}, {85, '>'}, {86, '\\'}, {89, '|'}, {90, ','}, {91, '.'}, {92, '/'},  {93, '?'},
}};

char symbol_from_keysym_name(const std::string& name) {
    static const std::array<std::pair<const char*, char>, 32> kNames{{
        {"exclam", '!'},      {"at", '@'},          {"numbersign", '#'},   {"dollar", '$'},
        {"percent", '%'},     {"asciicircum", '^'}, {"ampersand", '&'},    {"asterisk", '*'},
        {"parenleft", '('},   {"parenright", ')'},  {"asciitilde", '~'},   {"grave", '`'},
        {"underscore", '_'},  {"minus", '-'},       {"plus", '+'},         {"equal", '='},
        {"bracketleft", '['}, {"bracketright", ']'}, {"braceleft", '{'},   {"braceright", '}'},
        {"semicolon", ';'},   {"colon", ':'},       {"apostrophe", '\''},  {"quotedbl", '"'},
        {"less", '<'},        {"greater", '>'},     {"backslash", '\\'},   {"bar", '|'},
        {"comma", ','},       {"period", '.'},      {"slash", '/'},        {"question", '?'},
    }};
    for (const auto& entry : kNames) {
        if (name == entry.first) {
            return entry.second;
        }
    }
    return 0;
}

class SymbolKeymap {
public:
    SymbolKeymap() {
        if (!load(kSymbolKeymapPath)) {
            entries_.assign(kBuiltInSymbols.begin(), kBuiltInSymbols.end());
        }
    }

    char lookup(uint16_t code) const {
        for (const auto& entry : entries_) {
            if (entry.first == code) {
                return entry.second;
            }
        }
        return 0;
    }

private:
    // Lines look like: "keycode 26 = exclam   # comment"
    bool load(const char* path) {
        std::ifstream stream(path);
        if (!stream) {
            return false;
        }
        std::string line;
        while (std::getline(stream, line)) {
            if (const auto hash = line.find('#'); hash != std::string::npos) {
                line.erase(hash);
            }
            std::istringstream parser(line);
            std::string keyword;
            std::string equals;
            std::string name;
            unsigned code = 0;
            if (!(parser >> keyword >> code >> equals >> name) || keyword != "keycode" || equals != "=" ||
                code > 0xFFFF) {
                continue;
            }
            if (const char symbol = symbol_from_keysym_name(name)) {
                entries_.emplace_back(static_cast<uint16_t>(code), symbol);
            }
        }
        return !entries_.empty();
    }

    std::vector<std::pair<uint16_t, char>> entries_;
};

struct EvdevKeyboard {
    int fd{-1};
    bool left_shift{false};
    bool right_shift{false};
    uint32_t last_key{0};
    bool last_pressed{false};
};

const SymbolKeymap& symbol_keymap() {
    static const SymbolKeymap keymap;
    return keymap;
}

uint32_t letter(char lower, bool shifted) {
    return static_cast<uint32_t>(shifted ? lower - 'a' + 'A' : lower);
}

uint32_t translate_evdev_key(uint16_t code, bool shifted) {
    if (const char symbol = symbol_keymap().lookup(code)) {
        return static_cast<uint32_t>(symbol);
    }

    switch (code) {
        case KEY_ESC: return LV_KEY_ESC;
        case KEY_ENTER:
        case KEY_KPENTER: return LV_KEY_ENTER;
        case KEY_BACKSPACE: return LV_KEY_BACKSPACE;
        case KEY_DELETE: return LV_KEY_DEL;
        case KEY_TAB: return shifted ? kKeyShiftTab : kKeyTab;
        case KEY_UP: return LV_KEY_UP;
        case KEY_DOWN: return LV_KEY_DOWN;
        case KEY_LEFT: return LV_KEY_LEFT;
        case KEY_RIGHT: return LV_KEY_RIGHT;
        case KEY_HOME: return LV_KEY_HOME;
        case KEY_END: return LV_KEY_END;
        case KEY_PAGEUP: return kKeyPageUp;
        case KEY_PAGEDOWN: return kKeyPageDown;
        case KEY_SYSRQ: return kKeyPrintScreen;
        case KEY_HELP: return kKeyHelp;
        case KEY_SPACE: return ' ';

        case KEY_1: return '1';
        case KEY_2: return '2';
        case KEY_3: return '3';
        case KEY_4: return '4';
        case KEY_5: return '5';
        case KEY_6: return '6';
        case KEY_7: return '7';
        case KEY_8: return '8';
        case KEY_9: return '9';
        case KEY_0: return '0';

        case KEY_A: return letter('a', shifted);
        case KEY_B: return letter('b', shifted);
        case KEY_C: return letter('c', shifted);
        case KEY_D: return letter('d', shifted);
        case KEY_E: return letter('e', shifted);
        case KEY_F: return letter('f', shifted);
        case KEY_G: return letter('g', shifted);
        case KEY_H: return letter('h', shifted);
        case KEY_I: return letter('i', shifted);
        case KEY_J: return letter('j', shifted);
        case KEY_K: return letter('k', shifted);
        case KEY_L: return letter('l', shifted);
        case KEY_M: return letter('m', shifted);
        case KEY_N: return letter('n', shifted);
        case KEY_O: return letter('o', shifted);
        case KEY_P: return letter('p', shifted);
        case KEY_Q: return letter('q', shifted);
        case KEY_R: return letter('r', shifted);
        case KEY_S: return letter('s', shifted);
        case KEY_T: return letter('t', shifted);
        case KEY_U: return letter('u', shifted);
        case KEY_V: return letter('v', shifted);
        case KEY_W: return letter('w', shifted);
        case KEY_X: return letter('x', shifted);
        case KEY_Y: return letter('y', shifted);
        case KEY_Z: return letter('z', shifted);
        default: return 0;
    }
}

void handle_evdev_event(EvdevKeyboard& keyboard, const input_event& input) {
    if (input.code == KEY_LEFTSHIFT) {
        keyboard.left_shift = input.value != 0;
        return;
    }
    if (input.code == KEY_RIGHTSHIFT) {
        keyboard.right_shift = input.value != 0;
        return;
    }

    const auto key = translate_evdev_key(input.code, keyboard.left_shift || keyboard.right_shift);
    if (!key) {
        return;
    }

    if (input.value == 2) {
        return;  // kernel autorepeat (if any): repeats are generated in software
    }

    const bool pressed = input.value == 1;
    keyboard.last_key = key;
    keyboard.last_pressed = pressed;
    route_key(key, pressed);
}

void evdev_read_cb(lv_indev_t* indev, lv_indev_data_t* data) {
    auto* keyboard = static_cast<EvdevKeyboard*>(lv_indev_get_driver_data(indev));
    data->continue_reading = false;
    if (!keyboard) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    // Keys are routed straight from here rather than through LVGL focus
    // groups: screens handle keys themselves (see app::KeyDispatcher).
    input_event input{};
    while (read(keyboard->fd, &input, sizeof(input)) == sizeof(input)) {
        if (input.type == EV_KEY) {
            handle_evdev_event(*keyboard, input);
        }
    }

    data->key = keyboard->last_key;
    data->state = keyboard->last_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void evdev_delete_cb(lv_event_t* event) {
    auto* indev = static_cast<lv_indev_t*>(lv_event_get_target(event));
    auto* keyboard = static_cast<EvdevKeyboard*>(lv_indev_get_driver_data(indev));
    if (!keyboard) {
        return;
    }
    if (keyboard->fd >= 0) {
        close(keyboard->fd);
    }
    delete keyboard;
}

bool is_keyboard(int fd) {
    unsigned long key_bits[(KEY_MAX / (sizeof(unsigned long) * 8)) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0) {
        return false;
    }
    const auto has_key = [&](int code) {
        const auto bits_per_word = static_cast<int>(sizeof(unsigned long) * 8);
        return (key_bits[code / bits_per_word] & (1UL << (code % bits_per_word))) != 0;
    };
    // A real keyboard has letters and Esc. This skips the IR receiver and
    // HDMI-CEC devices, which also report a few key codes.
    return has_key(KEY_ESC) && has_key(KEY_A) && has_key(KEY_Z) && has_key(KEY_ENTER);
}

lv_indev_t* try_open_keyboard(const char* path, lv_display_t* display) {
    const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        LV_LOG_WARN("failed to open input device %s: %s", path, strerror(errno));
        return nullptr;
    }
    if (!is_keyboard(fd)) {
        close(fd);
        return nullptr;
    }

    auto* keyboard = new EvdevKeyboard;
    keyboard->fd = fd;

    auto* indev = lv_indev_create();
    if (!indev) {
        delete keyboard;
        close(fd);
        return nullptr;
    }
    lv_indev_set_type(indev, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(indev, evdev_read_cb);
    lv_indev_set_driver_data(indev, keyboard);
    lv_indev_add_event_cb(indev, evdev_delete_cb, LV_EVENT_DELETE, nullptr);
    lv_indev_set_display(indev, display);
    LV_LOG_INFO("using keyboard %s", path);
    return indev;
}

void discover_keyboards(lv_display_t* display) {
    const char* configured = APP_KEY_INPUT_DEVICE;
    if (configured[0] != '\0') {
        try_open_keyboard(configured, display);
        return;
    }

    auto* dir = opendir("/dev/input");
    if (!dir) {
        LV_LOG_WARN("failed to open /dev/input: %s", strerror(errno));
        return;
    }
    while (auto* entry = readdir(dir)) {
        if (std::strncmp(entry->d_name, "event", 5) != 0) {
            continue;
        }
        const std::string path = std::string("/dev/input/") + entry->d_name;
        try_open_keyboard(path.c_str(), display);
    }
    closedir(dir);
}
#endif

} // namespace

void init_key_input(lv_display_t* display) {
#if !USE_DESKTOP
    discover_keyboards(display);
#else
    LV_UNUSED(display);
#endif
}

void attach_key_router(lv_indev_t* indev) {
    if (indev && lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD) {
        lv_indev_add_event_cb(indev, key_event_cb, LV_EVENT_KEY, nullptr);
    }
}

void route_key(uint32_t key, bool pressed) {
    if (pressed) {
        if (held_key == key) {
            return;  // duplicate press report
        }
        held_key = key;
        held_since = lv_tick_get();
        next_repeat_ms = kRepeatDelayMs;
        long_press_sent = false;
        start_hold_timer();
        emit(key, KeyPhase::Press);
        return;
    }

    if (held_key != key) {
        return;
    }
    held_key = 0;
    if (hold_timer) {
        lv_timer_pause(hold_timer);
    }
    if (key_release_listener) {
        key_release_listener(key, key_release_listener_user_data);
    }
}

void set_key_listener(KeyListener listener, void* user_data) {
    key_listener = listener;
    key_listener_user_data = user_data;
}

void clear_key_listener(KeyListener listener, void* user_data) {
    if (key_listener == listener && key_listener_user_data == user_data) {
        key_listener = nullptr;
        key_listener_user_data = nullptr;
    }
}

void set_key_release_listener(KeyReleaseListener listener, void* user_data) {
    key_release_listener = listener;
    key_release_listener_user_data = user_data;
}

void clear_key_release_listener(KeyReleaseListener listener, void* user_data) {
    if (key_release_listener == listener && key_release_listener_user_data == user_data) {
        key_release_listener = nullptr;
        key_release_listener_user_data = nullptr;
    }
}

const char* describe_key(uint32_t key) {
    switch (key) {
        case LV_KEY_ESC: return "Esc";
        case LV_KEY_ENTER: return "Enter";
        case LV_KEY_BACKSPACE: return "Backspace";
        case LV_KEY_DEL: return "Delete";
        case LV_KEY_UP: return "Up";
        case LV_KEY_DOWN: return "Down";
        case LV_KEY_LEFT: return "Left";
        case LV_KEY_RIGHT: return "Right";
        case LV_KEY_HOME: return "Home";
        case LV_KEY_END: return "End";
        case kKeyTab: return "Tab";
        case kKeyShiftTab: return "Shift+Tab";
        case kKeyPageUp: return "PageUp";
        case kKeyPageDown: return "PageDown";
        case kKeyPrintScreen: return "PrintScreen";
        case kKeyHelp: return "Help";
        default: break;
    }

    static char buffer[16];
    if (is_printable(key)) {
        std::snprintf(buffer, sizeof(buffer), "%c", static_cast<char>(key));
    } else {
        std::snprintf(buffer, sizeof(buffer), "Key_%u", key);
    }
    return buffer;
}

} // namespace platform
