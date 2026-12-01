/*
 * SPDX-License-Identifier: MIT
 *
 * Soft feedback sounds on Gh0st, the community OS for the CardputerZero.
 *
 * NetShares plays no audio itself. Gh0st gives each app it starts one end of
 * a socket to its shell (the fd number is in GH0ST_SHELL_FD) and plays its own
 * system sounds when the app in front asks: "sound<TAB>move" and so on. So
 * the sounds match the rest of the system, follow its volume and mute, and
 * stay quiet while the screen is off. The app checks the user's System sounds
 * switch (gh0st.sounds in ~/.config/cardputerzero/config.json) before asking.
 *
 * Without GH0ST_SHELL_FD (the stock OS, the desktop build) this does nothing.
 * Sending never blocks.
 */

#pragma once

namespace platform {

enum class Sound {
    Move,    // the selection moved
    Select,  // Enter, a key-bar action, a command
    Back,    // a step back: Esc
    Notice,  // a transfer finished
    Error,   // something failed
};

void play_sound(Sound sound);

} // namespace platform
