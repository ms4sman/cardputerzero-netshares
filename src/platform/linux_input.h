/*
 * SPDX-License-Identifier: MIT
 *
 * Keyboard input routing. Device builds read the CardputerZero keyboard via
 * evdev; desktop builds feed keys in from the SDL simulator. Both end up in
 * the same router, which reports presses, auto-repeats and long presses to a
 * single listener (the app's key dispatcher).
 */

#pragma once

#include "keys.h"

#include "lvgl.h"

#include <cstdint>

namespace platform {

// Return true if the key was handled.
using KeyListener = bool (*)(uint32_t key, KeyPhase phase, void* user_data);
using KeyReleaseListener = void (*)(uint32_t key, void* user_data);

void init_key_input(lv_display_t* display);

// Desktop: route LV_EVENT_KEY from an LVGL keypad indev into the router.
void attach_key_router(lv_indev_t* indev);

// Feed a key into the router directly. While a key is held, the router sends
// its own repeats (for navigation and typing keys) and a long press.
void route_key(uint32_t key, bool pressed);

void set_key_listener(KeyListener listener, void* user_data);
void clear_key_listener(KeyListener listener, void* user_data);
void set_key_release_listener(KeyReleaseListener listener, void* user_data);
void clear_key_release_listener(KeyReleaseListener listener, void* user_data);

const char* describe_key(uint32_t key);

} // namespace platform
