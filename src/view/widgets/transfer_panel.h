/*
 * SPDX-License-Identifier: MIT
 *
 * Progress panel for a running transfer: current file, a bar, bytes done of
 * total, speed, and "file 3 of 37". Esc cancels (handled by the screen).
 */

#pragma once

#include "base_widget.h"

#include <cstdint>
#include <string>

namespace app {
class AssetManager;
}
namespace viewmodel {
class BaseViewModel;
}

namespace view::widgets {

struct TransferStatus {
    std::string title;       // "Downloading", "Preparing..."
    std::string current;     // current file name
    uint64_t bytes_done = 0;
    uint64_t bytes_total = 0;
    uint32_t files_done = 0;
    uint32_t files_total = 0;
    double bytes_per_second = 0;
    bool cancelling = false;
};

class TransferPanel : public BaseWidgets {
public:
    TransferPanel(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    void build() override;
    void show(const TransferStatus& status);
    void update(const TransferStatus& status);
    void hide();
    bool visible() const;

private:
    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    lv_obj_t* title_{nullptr};
    lv_obj_t* count_{nullptr};
    lv_obj_t* current_{nullptr};
    lv_obj_t* bar_{nullptr};
    lv_obj_t* bytes_{nullptr};
    lv_obj_t* speed_{nullptr};
    lv_obj_t* hint_{nullptr};
    std::string shown_current_;
};

} // namespace view::widgets
