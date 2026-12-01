/*
 * SPDX-License-Identifier: MIT
 *
 * Modal "Esc: Cancel / Enter: OK" dialog, styled after the Files app.
 */

#pragma once

#include "base_widget.h"

#include <cstdint>
#include <functional>
#include <string>

namespace app {
class AssetManager;
}
namespace viewmodel {
class BaseViewModel;
}

namespace view::widgets {

class ConfirmDialog : public BaseWidgets {
public:
    ConfirmDialog(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    void build() override;

    // destructive: red confirm button (delete); otherwise the accent colour.
    // show_cancel: false for information boxes, which only need OK.
    void show(const std::string& prompt,
              const std::string& subject,
              const std::string& confirm_label,
              bool destructive,
              std::function<void()> on_confirm,
              bool show_cancel = true);
    // Like show(), with `code` (e.g. a key fingerprint, at most two lines,
    // broken with a newline) in monospace in place of the subject.
    void show_code(const std::string& prompt,
                   const std::string& code,
                   const std::string& confirm_label,
                   bool destructive,
                   std::function<void()> on_confirm,
                   bool show_cancel = true);
    // After show(): a third choice on Tab. `detail` (may be empty, e.g. "To
    // ~/Downloads") and `hint` ("Tab: change folder") each get a line under the
    // subject. show() clears it.
    void set_alternative(const std::string& detail, const std::string& hint, std::function<void()> on_tab);

    void hide();
    bool visible() const;

    // While visible the dialog takes every key: Enter confirms, Esc cancels,
    // Tab takes the alternative if there is one.
    bool handle_key(uint32_t key);

private:
    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    lv_obj_t* prompt_{nullptr};
    lv_obj_t* subject_{nullptr};
    lv_obj_t* code_{nullptr};
    lv_obj_t* alternative_detail_{nullptr};
    lv_obj_t* alternative_{nullptr};
    lv_obj_t* cancel_button_{nullptr};
    lv_obj_t* confirm_button_{nullptr};
    lv_obj_t* confirm_label_{nullptr};
    std::function<void()> on_confirm_;
    std::function<void()> on_alternative_;
};

} // namespace view::widgets
