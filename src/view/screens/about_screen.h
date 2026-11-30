/*
 * SPDX-License-Identifier: MIT
 *
 * About NetShares (from the Settings page): version, license, author, the
 * libraries and assets it uses, and a QR code for the source repository.
 * Esc goes back to Settings.
 */

#pragma once

#include "base_screen.h"

namespace screen {

class AboutScreen : public BaseScreen {
public:
    explicit AboutScreen(ScreenContext context);

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;
};

} // namespace screen
