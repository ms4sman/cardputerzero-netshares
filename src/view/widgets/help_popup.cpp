/*
 * SPDX-License-Identifier: MIT
 */

#include "help_popup.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "theme.h"

namespace view::widgets {
namespace {

constexpr int32_t kPanelWidth  = 300;
constexpr int32_t kPanelHeight = 158;
constexpr int32_t kRowHeight   = 15;
constexpr int32_t kKeyWidth    = 96;

} // namespace

HelpPopup::HelpPopup(lv_obj_t* parent,
                     viewmodel::BaseViewModel& view_model,
                     app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void HelpPopup::build() {
    if (core_obj_ || !parent_) {
        return;
    }

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(core_obj_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_60, 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);

    panel_ = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(panel_);
    lv_obj_set_size(panel_, kPanelWidth, kPanelHeight);
    lv_obj_center(panel_);
    lv_obj_set_style_radius(panel_, 8, 0);
    lv_obj_set_style_bg_opa(panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel_, 1, 0);
    lv_obj_clear_flag(panel_, LV_OBJ_FLAG_SCROLLABLE);

    title_ = lv_label_create(panel_);
    lv_obj_set_style_text_font(title_, assets_.load_standard_font(14, app::StandardFontWeight::Bold), 0);
    lv_obj_align(title_, LV_ALIGN_TOP_LEFT, 12, 7);

    auto* rows = lv_obj_create(panel_);
    lv_obj_remove_style_all(rows);
    lv_obj_set_size(rows, kPanelWidth - 24, kRowHeight * static_cast<int32_t>(kMaxRows));
    lv_obj_align(rows, LV_ALIGN_TOP_MID, 0, 28);
    lv_obj_set_flex_flow(rows, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(rows, LV_OBJ_FLAG_SCROLLABLE);

    auto* key_font = assets_.load_standard_font(12, app::StandardFontWeight::Bold);
    auto* action_font = assets_.load_standard_font(12);
    for (auto& widgets : rows_) {
        widgets.row = lv_obj_create(rows);
        lv_obj_remove_style_all(widgets.row);
        lv_obj_set_size(widgets.row, LV_PCT(100), kRowHeight);
        lv_obj_clear_flag(widgets.row, LV_OBJ_FLAG_SCROLLABLE);

        widgets.key = lv_label_create(widgets.row);
        lv_obj_set_width(widgets.key, kKeyWidth);
        lv_obj_set_style_text_font(widgets.key, key_font, 0);
        lv_obj_align(widgets.key, LV_ALIGN_LEFT_MID, 0, 0);

        widgets.action = lv_label_create(widgets.row);
        lv_obj_set_size(widgets.action, kPanelWidth - 24 - kKeyWidth, kRowHeight);  // one line, never wraps
        lv_label_set_long_mode(widgets.action, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(widgets.action, action_font, 0);
        lv_obj_align(widgets.action, LV_ALIGN_LEFT_MID, kKeyWidth, 0);
    }

    footer_ = lv_label_create(panel_);
    lv_label_set_text(footer_, "Fn+H or Esc to close");
    lv_obj_set_style_text_font(footer_, assets_.load_standard_font(11), 0);
    lv_obj_align(footer_, LV_ALIGN_BOTTOM_LEFT, 12, -6);

    apply_theme();
    hide();
}

void HelpPopup::show(const HelpContent& content) {
    if (!core_obj_) {
        build();
    }
    if (!core_obj_) {
        return;
    }
    lv_label_set_text(title_, content.title.c_str());
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (i >= content.rows.size()) {
            lv_obj_add_flag(rows_[i].row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(rows_[i].row, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(rows_[i].key, content.rows[i].key.c_str());
        lv_label_set_text(rows_[i].action, content.rows[i].action.c_str());
    }
    apply_theme();
    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void HelpPopup::hide() {
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool HelpPopup::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) && !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void HelpPopup::apply_theme() {
    if (!panel_) {
        return;
    }
    const auto colors = view::palette(view_model_.is_dark_mode());
    lv_obj_set_style_bg_color(panel_, colors.bar, 0);
    lv_obj_set_style_border_color(panel_, colors.border, 0);
    lv_obj_set_style_text_color(title_, colors.text, 0);
    lv_obj_set_style_text_color(footer_, colors.text_disabled, 0);
    for (auto& row : rows_) {
        lv_obj_set_style_text_color(row.key, colors.primary, 0);
        lv_obj_set_style_text_color(row.action, colors.text, 0);
    }
}

} // namespace view::widgets
