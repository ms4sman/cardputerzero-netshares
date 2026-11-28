/*
 * SPDX-License-Identifier: MIT
 *
 * Add or edit a server.
 */

#pragma once

#include "base_screen.h"

#include <array>
#include <cstddef>

namespace screen {

class ServerEditScreen : public BaseScreen {
public:
    explicit ServerEditScreen(ScreenContext context);

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    enum Field : std::size_t { Name, Host, Share, Username, Password, Domain, Guest, FieldCount };

    struct FieldWidgets {
        lv_obj_t* row{nullptr};
        lv_obj_t* label{nullptr};
        lv_obj_t* input{nullptr};  // textarea; for Guest, the checkbox icon
    };

    void build_text_field(lv_obj_t* form, Field field, const char* label, const char* placeholder,
                          const std::string& value, bool password);
    void build_guest_field(lv_obj_t* form);
    bool field_enabled(std::size_t field) const;
    void move_focus(int direction);
    void focus(std::size_t field);
    void set_guest(bool guest);
    void save();
    bool edit_text(lv_obj_t* textarea, uint32_t key);

    std::array<FieldWidgets, FieldCount> fields_{};
    std::size_t focused_{Host};
    bool guest_{false};
    lv_obj_t* guest_text_{nullptr};
};

} // namespace screen
