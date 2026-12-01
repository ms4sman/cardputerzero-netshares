/*
 * SPDX-License-Identifier: MIT
 *
 * Keyboard-driven list with a selection cursor. Only the visible rows exist
 * as LVGL objects; they are re-bound as the list scrolls, so large folders
 * stay cheap.
 */

#pragma once

#include "base_widget.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace app {
class AssetManager;
}
namespace viewmodel {
class BaseViewModel;
}

namespace view::widgets {

struct ListItem {
    const char* icon = nullptr;  // Phosphor icon, or nullptr
    std::string text;
    std::string detail;          // right-aligned, muted (size, host, ...)
    bool marked = false;         // ticked for an action on several items (drawn with a ticked box)
};

class ListView : public BaseWidgets {
public:
    ListView(lv_obj_t* parent,
             viewmodel::BaseViewModel& view_model,
             app::AssetManager& assets,
             int32_t x,
             int32_t y,
             int32_t width,
             int32_t height);

    void build() override;

    void set_items(std::vector<ListItem> items, std::size_t selected = 0);
    // For lists drawn on a panel whose colour matches the default highlight.
    void set_selection_color(lv_color_t color);
    void set_empty_message(const char* title, const char* subtitle);

    std::size_t count() const { return items_.size(); }
    bool empty() const { return items_.empty(); }
    std::size_t selected() const { return selected_; }
    void set_selected(std::size_t index);

    // Ticks or unticks one item (see ListItem::marked) without resetting the list.
    void set_marked(std::size_t index, bool marked);
    bool marked(std::size_t index) const { return index < items_.size() && items_[index].marked; }

    // Moves the selection for Up/Down (and F/X), PageUp/PageDown, Home/End.
    // Returns true if the key was a navigation key.
    bool handle_key(uint32_t key);

private:
    struct Row {
        lv_obj_t* box{nullptr};
        lv_obj_t* icon{nullptr};
        lv_obj_t* text{nullptr};
        lv_obj_t* detail{nullptr};
        std::size_t bound_index{static_cast<std::size_t>(-1)};
        bool bound_selected{false};
        bool bound_marked{false};
    };

    bool move_for_key(uint32_t key);
    void render();
    void bind_row(Row& row, std::size_t index);
    void update_scrollbar();
    std::size_t visible_rows() const;

    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    int32_t x_;
    int32_t y_;
    int32_t width_;
    int32_t height_;

    std::vector<ListItem> items_;
    std::size_t selected_{0};
    std::size_t first_visible_{0};
    std::vector<Row> rows_;
    lv_obj_t* scroll_track_{nullptr};
    lv_obj_t* scroll_thumb_{nullptr};
    lv_obj_t* empty_box_{nullptr};
    lv_obj_t* empty_title_{nullptr};
    lv_obj_t* empty_subtitle_{nullptr};
};

} // namespace view::widgets
