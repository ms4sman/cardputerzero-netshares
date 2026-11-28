/*
 * SPDX-License-Identifier: MIT
 *
 * Add or edit a server.
 */

#pragma once

#include "base_screen.h"

#include <array>
#include <cstddef>
#include <string>

namespace screen {

class ServerEditScreen : public BaseScreen {
public:
    explicit ServerEditScreen(ScreenContext context);

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    // Order on screen. Guest comes before the login fields it switches off.
    enum Field : std::size_t {
        Name,
        Host,
        Share,
        Guest,
        Username,
        Password,
        RememberPassword,
        Domain,
        FieldCount,
    };

    struct FieldWidgets {
        lv_obj_t* row{nullptr};
        lv_obj_t* label{nullptr};  // field name, or the tickbox text
        lv_obj_t* input{nullptr};  // textarea, or the tickbox icon
        bool checkbox{false};
        bool checked{false};
    };

    void build_text_field(lv_obj_t* form, Field field, const char* label, const char* placeholder,
                          const std::string& value, bool password);
    void build_checkbox(lv_obj_t* form, Field field, const char* text, bool checked);
    void set_checked(Field field, bool checked);
    bool field_enabled(std::size_t field) const;
    void refresh_enabled();
    void move_focus(int direction);
    void focus(std::size_t field);
    void save();
    bool edit_text(lv_obj_t* textarea, uint32_t key);

    std::array<FieldWidgets, FieldCount> fields_{};
    std::size_t focused_{Host};
};

} // namespace screen
