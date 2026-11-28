/*
 * SPDX-License-Identifier: MIT
 */

#include "action_menu.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "keys.h"
#include "text_fit.h"
#include "theme.h"

#include <algorithm>
#include <utility>

namespace view::widgets {
namespace {

constexpr int32_t kPanelWidth   = 236;
constexpr int32_t kTitleHeight  = 22;
constexpr std::size_t kMaxRows  = 5;

} // namespace

ActionMenu::ActionMenu(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void ActionMenu::build() {
    if (core_obj_) {
        return;
    }
    const auto colors = palette(view_model_.is_dark_mode());

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, kScreenWidth, kScreenHeight);
    lv_obj_set_style_bg_color(core_obj_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_50, 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);

    panel_ = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(panel_);
    lv_obj_set_width(panel_, kPanelWidth);
    lv_obj_set_style_radius(panel_, 10, 0);
    lv_obj_set_style_bg_opa(panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(panel_, colors.bar, 0);
    lv_obj_set_style_border_width(panel_, 1, 0);
    lv_obj_set_style_border_color(panel_, colors.border, 0);
    lv_obj_clear_flag(panel_, LV_OBJ_FLAG_SCROLLABLE);

    title_ = lv_label_create(panel_);
    const auto* title_font = assets_.load_standard_font(12, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(title_, title_font, 0);
    lv_obj_set_style_text_color(title_, colors.text_disabled, 0);
    lv_obj_set_size(title_, kPanelWidth - 20, lv_font_get_line_height(title_font));
    lv_label_set_long_mode(title_, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(title_, 10, 4);

    hide();
}

void ActionMenu::show(const std::string& title, std::vector<MenuItem> items) {
    if (!core_obj_) {
        build();
    }
    items_ = std::move(items);
    set_text_keep_end(title_, title, kPanelWidth - 20);

    // The list is rebuilt for the number of rows needed.
    list_.reset();
    const std::size_t rows = std::min(items_.size(), kMaxRows);
    const int32_t list_height = static_cast<int32_t>(rows) * kListRowHeight + 4;
    lv_obj_set_height(panel_, kTitleHeight + list_height + 4);
    // Rises from the bottom over the key bar (as in the Files app), so five
    // rows fit below the title bar.
    lv_obj_align(panel_, LV_ALIGN_BOTTOM_RIGHT, -6, -3);

    list_ = std::make_unique<ListView>(panel_, view_model_, assets_, 0, kTitleHeight, kPanelWidth - 2, list_height);
    list_->build();
    list_->set_selection_color(palette(view_model_.is_dark_mode()).button);
    std::vector<ListItem> list_items;
    for (const auto& item : items_) {
        list_items.push_back({item.icon, item.label, item.state});
    }
    list_->set_items(std::move(list_items), 0);

    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void ActionMenu::hide() {
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool ActionMenu::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) && !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

bool ActionMenu::handle_key(uint32_t key) {
    if (!visible()) {
        return false;
    }
    if (key == LV_KEY_ESC || key == platform::kKeyTab || platform::is_left(key, false)) {
        hide();
        return true;
    }
    if (key == LV_KEY_ENTER) {
        const std::size_t index = list_ ? list_->selected() : 0;
        hide();
        if (index < items_.size() && items_[index].action) {
            auto action = items_[index].action;  // copy: the action may reopen the menu
            action();
        }
        return true;
    }
    if (list_) {
        list_->handle_key(key);
    }
    return true;
}

} // namespace view::widgets
