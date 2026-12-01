/*
 * SPDX-License-Identifier: MIT
 */

#include "list_view.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "keys.h"
#include "system_sounds.h"
#include "theme.h"
#include "ui_const.h"

#include <algorithm>
#include <utility>

namespace view::widgets {
namespace {

constexpr int32_t kScrollbarWidth  = 3;
constexpr int32_t kScrollbarGap    = 3;
constexpr int32_t kRowSideMargin   = 4;
constexpr int32_t kIconX           = 6;
constexpr int32_t kIconWidth       = 18;
constexpr int32_t kTextX           = 30;
constexpr int32_t kDetailMaxWidth  = 96;
constexpr int32_t kMinThumbHeight  = 12;
constexpr std::size_t kNoIndex     = static_cast<std::size_t>(-1);

} // namespace

ListView::ListView(lv_obj_t* parent,
                   viewmodel::BaseViewModel& view_model,
                   app::AssetManager& assets,
                   int32_t x,
                   int32_t y,
                   int32_t width,
                   int32_t height)
    : BaseWidgets(parent),
      view_model_(view_model),
      assets_(assets),
      x_(x),
      y_(y),
      width_(width),
      height_(height) {}

void ListView::build() {
    if (core_obj_) {
        return;
    }
    const auto colors = palette(view_model_.is_dark_mode());

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_pos(core_obj_, x_, y_);
    lv_obj_set_size(core_obj_, width_, height_);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);

    auto* icon_font = assets_.load_icon_font(16);
    auto* text_font = assets_.load_standard_font(13);
    auto* detail_font = assets_.load_mono_font(11);

    const int32_t row_width = width_ - kScrollbarWidth - kScrollbarGap - kRowSideMargin * 2;
    const std::size_t count = static_cast<std::size_t>(height_ / kListRowHeight);
    const int32_t top_pad = (height_ - static_cast<int32_t>(count) * kListRowHeight) / 2;
    rows_.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto& row = rows_[i];
        row.box = lv_obj_create(core_obj_);
        lv_obj_remove_style_all(row.box);
        lv_obj_set_pos(row.box, kRowSideMargin, top_pad + static_cast<int32_t>(i) * kListRowHeight);
        lv_obj_set_size(row.box, row_width, kListRowHeight - 1);
        lv_obj_set_style_radius(row.box, 5, 0);
        lv_obj_set_style_bg_color(row.box, colors.selection, 0);
        lv_obj_clear_flag(row.box, LV_OBJ_FLAG_SCROLLABLE);

        row.icon = lv_label_create(row.box);
        lv_obj_set_style_text_font(row.icon, icon_font, 0);
        lv_obj_set_width(row.icon, kIconWidth);
        lv_obj_set_style_text_align(row.icon, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(row.icon, LV_ALIGN_LEFT_MID, kIconX, 0);

        // Labels get a fixed one-line height: with automatic height, LVGL
        // wraps long text onto a second line instead of cutting it off.
        row.detail = lv_label_create(row.box);
        lv_obj_set_height(row.detail, lv_font_get_line_height(detail_font));
        lv_obj_set_style_text_font(row.detail, detail_font, 0);
        lv_obj_set_style_text_color(row.detail, colors.text_disabled, 0);
        lv_label_set_long_mode(row.detail, LV_LABEL_LONG_DOT);
        lv_obj_set_style_max_width(row.detail, kDetailMaxWidth, 0);
        lv_obj_set_width(row.detail, LV_SIZE_CONTENT);
        lv_obj_align(row.detail, LV_ALIGN_RIGHT_MID, -6, 0);

        row.text = lv_label_create(row.box);
        lv_obj_set_height(row.text, lv_font_get_line_height(text_font));
        lv_obj_set_style_text_font(row.text, text_font, 0);
        lv_obj_align(row.text, LV_ALIGN_LEFT_MID, kTextX, 0);
    }

    scroll_track_ = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(scroll_track_);
    lv_obj_set_pos(scroll_track_, width_ - kScrollbarWidth - kScrollbarGap, top_pad);
    lv_obj_set_size(scroll_track_, kScrollbarWidth, static_cast<int32_t>(count) * kListRowHeight);
    lv_obj_set_style_radius(scroll_track_, kScrollbarWidth, 0);
    lv_obj_set_style_bg_opa(scroll_track_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scroll_track_, colors.bar, 0);
    lv_obj_clear_flag(scroll_track_, LV_OBJ_FLAG_SCROLLABLE);

    scroll_thumb_ = lv_obj_create(scroll_track_);
    lv_obj_remove_style_all(scroll_thumb_);
    lv_obj_set_width(scroll_thumb_, kScrollbarWidth);
    lv_obj_set_style_radius(scroll_thumb_, kScrollbarWidth, 0);
    lv_obj_set_style_bg_opa(scroll_thumb_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scroll_thumb_, colors.text_disabled, 0);

    empty_box_ = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(empty_box_);
    lv_obj_set_size(empty_box_, width_, height_);
    lv_obj_set_flex_flow(empty_box_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(empty_box_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(empty_box_, 4, 0);
    lv_obj_clear_flag(empty_box_, LV_OBJ_FLAG_SCROLLABLE);

    empty_title_ = lv_label_create(empty_box_);
    lv_obj_set_style_text_font(empty_title_, assets_.load_standard_font(14, app::StandardFontWeight::Bold), 0);
    lv_obj_set_style_text_color(empty_title_, colors.text, 0);
    lv_label_set_text(empty_title_, "Nothing here");

    empty_subtitle_ = lv_label_create(empty_box_);
    lv_obj_set_width(empty_subtitle_, width_ - 32);  // error messages can be long: wrap them
    lv_label_set_long_mode(empty_subtitle_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(empty_subtitle_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(empty_subtitle_, assets_.load_standard_font(12), 0);
    lv_obj_set_style_text_color(empty_subtitle_, colors.text_disabled, 0);
    lv_label_set_text(empty_subtitle_, "");

    render();
}

void ListView::set_items(std::vector<ListItem> items, std::size_t selected) {
    items_ = std::move(items);
    for (auto& row : rows_) {
        row.bound_index = kNoIndex;  // force re-bind: contents may differ at the same index
    }
    first_visible_ = 0;
    selected_ = 0;
    set_selected(selected);
}

void ListView::set_marked(std::size_t index, bool marked) {
    if (index >= items_.size() || items_[index].marked == marked) {
        return;
    }
    items_[index].marked = marked;
    render();
}

void ListView::set_selection_color(lv_color_t color) {
    for (auto& row : rows_) {
        lv_obj_set_style_bg_color(row.box, color, 0);
    }
}

void ListView::set_empty_message(const char* title, const char* subtitle) {
    if (empty_title_) {
        lv_label_set_text(empty_title_, title ? title : "");
        lv_label_set_text(empty_subtitle_, subtitle ? subtitle : "");
        if (!subtitle || !*subtitle) {
            lv_obj_add_flag(empty_subtitle_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(empty_subtitle_, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void ListView::set_selected(std::size_t index) {
    if (items_.empty()) {
        selected_ = 0;
        first_visible_ = 0;
        render();
        return;
    }
    selected_ = std::min(index, items_.size() - 1);

    const std::size_t rows = visible_rows();
    if (selected_ < first_visible_) {
        first_visible_ = selected_;
    } else if (rows > 0 && selected_ >= first_visible_ + rows) {
        first_visible_ = selected_ - rows + 1;
    }
    render();
}

bool ListView::handle_key(uint32_t key) {
    const std::size_t before = selected_;
    const bool used = move_for_key(key);
    if (used && selected_ != before) {
        platform::play_sound(platform::Sound::Move);
    }
    return used;
}

bool ListView::move_for_key(uint32_t key) {
    if (platform::is_up(key, false)) {
        if (!items_.empty()) {
            // Wrap from the top to the bottom, like the Files app.
            set_selected(selected_ == 0 ? items_.size() - 1 : selected_ - 1);
        }
        return true;
    }
    if (platform::is_down(key, false)) {
        if (!items_.empty()) {
            set_selected(selected_ + 1 >= items_.size() ? 0 : selected_ + 1);
        }
        return true;
    }
    const std::size_t page = std::max<std::size_t>(1, visible_rows() - 1);
    switch (key) {
        case platform::kKeyPageUp:
            set_selected(selected_ > page ? selected_ - page : 0);
            return true;
        case platform::kKeyPageDown:
            set_selected(selected_ + page);
            return true;
        case LV_KEY_HOME:
            set_selected(0);
            return true;
        case LV_KEY_END:
            if (!items_.empty()) {
                set_selected(items_.size() - 1);
            }
            return true;
        default:
            return false;
    }
}

std::size_t ListView::visible_rows() const {
    return rows_.size();
}

void ListView::render() {
    if (!core_obj_) {
        return;
    }

    if (items_.empty()) {
        lv_obj_remove_flag(empty_box_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(empty_box_, LV_OBJ_FLAG_HIDDEN);
    }

    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const std::size_t index = first_visible_ + i;
        if (index >= items_.size()) {
            lv_obj_add_flag(rows_[i].box, LV_OBJ_FLAG_HIDDEN);
            rows_[i].bound_index = kNoIndex;
            continue;
        }
        lv_obj_remove_flag(rows_[i].box, LV_OBJ_FLAG_HIDDEN);
        bind_row(rows_[i], index);
    }
    update_scrollbar();
}

void ListView::bind_row(Row& row, std::size_t index) {
    const bool selected = index == selected_;
    if (row.bound_index == index && row.bound_selected == selected && row.bound_marked == items_[index].marked) {
        return;  // unchanged: avoid restarting the long-name scroll animation
    }
    const auto colors = palette(view_model_.is_dark_mode());
    const auto& item = items_[index];

    // A marked item shows a ticked box instead of its type icon.
    lv_label_set_text(row.icon, item.marked ? ICON_CHECKBOX_ON : item.icon ? item.icon : "");
    lv_label_set_text(row.detail, item.detail.c_str());
    lv_label_set_text(row.text, item.text.c_str());

    // Give the name whatever space the detail text leaves.
    lv_obj_update_layout(row.detail);
    const int32_t row_width = lv_obj_get_width(row.box);
    const int32_t detail_width = item.detail.empty() ? 0 : lv_obj_get_width(row.detail) + 10;
    lv_obj_set_width(row.text, row_width - kTextX - 6 - detail_width);

    // Selected: highlighted row, white text, accent icon, long names scroll.
    // Others: muted text, as in the Files app. Marked items keep the accent
    // tick and white text, so they stand out from the rest.
    lv_obj_set_style_bg_opa(row.box, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(row.text, selected || item.marked ? colors.text : colors.text_disabled, 0);
    lv_obj_set_style_text_color(row.icon, selected || item.marked ? colors.primary : colors.text_disabled, 0);
    lv_label_set_long_mode(row.text, selected ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);

    row.bound_index = index;
    row.bound_selected = selected;
    row.bound_marked = item.marked;
}

void ListView::update_scrollbar() {
    const std::size_t rows = visible_rows();
    if (items_.size() <= rows || rows == 0) {
        lv_obj_add_flag(scroll_track_, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(scroll_track_, LV_OBJ_FLAG_HIDDEN);

    const int32_t track = lv_obj_get_height(scroll_track_);
    const auto total = static_cast<int32_t>(items_.size());
    const int32_t thumb = std::max(kMinThumbHeight, track * static_cast<int32_t>(rows) / total);
    const int32_t max_first = total - static_cast<int32_t>(rows);
    const int32_t offset = (track - thumb) * static_cast<int32_t>(first_visible_) / std::max(1, max_first);
    lv_obj_set_height(scroll_thumb_, thumb);
    lv_obj_set_y(scroll_thumb_, offset);
}

} // namespace view::widgets
