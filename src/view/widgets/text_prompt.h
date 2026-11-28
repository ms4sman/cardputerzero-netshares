/*
 * SPDX-License-Identifier: MIT
 *
 * Modal one-line text entry (e.g. "Password for michael@tower"), styled like
 * ConfirmDialog. Enter submits, Esc cancels.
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

class TextPrompt : public BaseWidgets {
public:
    TextPrompt(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    void build() override;
    void show(const std::string& prompt, bool password, std::function<void(const std::string&)> on_submit,
              const std::string& initial = {});
    void hide();
    bool visible() const;
    // While visible the prompt takes every key.
    bool handle_key(uint32_t key);

private:
    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    lv_obj_t* prompt_{nullptr};
    lv_obj_t* input_{nullptr};
    std::function<void(const std::string&)> on_submit_;
};

} // namespace view::widgets
