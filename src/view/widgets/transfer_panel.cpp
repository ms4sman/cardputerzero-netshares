/*
 * SPDX-License-Identifier: MIT
 */

#include "transfer_panel.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "listing.h"
#include "theme.h"

#include <algorithm>
#include <cstdio>

namespace view::widgets {
namespace {

constexpr int32_t kPanelWidth  = 284;
constexpr int32_t kPanelHeight = 112;
constexpr int32_t kInnerWidth  = kPanelWidth - 28;
constexpr uint32_t kPanelColor = 0x474747;

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color) {
    auto* label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, "");
    return label;
}

} // namespace

TransferPanel::TransferPanel(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void TransferPanel::build() {
    if (core_obj_) {
        return;
    }
    const auto colors = palette(view_model_.is_dark_mode());

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, kScreenWidth, kScreenHeight);
    lv_obj_set_style_bg_color(core_obj_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_60, 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);

    auto* panel = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, kPanelWidth, kPanelHeight);
    lv_obj_center(panel);
    lv_obj_set_style_radius(panel, 14, 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(kPanelColor), 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    auto* bold = assets_.load_standard_font(13, app::StandardFontWeight::Bold);
    auto* regular = assets_.load_standard_font(12);
    auto* mono = assets_.load_mono_font(11);

    title_ = make_label(panel, bold, colors.text);
    lv_obj_set_pos(title_, 14, 10);

    count_ = make_label(panel, mono, colors.text_disabled);
    lv_obj_align(count_, LV_ALIGN_TOP_RIGHT, -14, 12);

    current_ = make_label(panel, regular, lv_color_hex(0xDDDDDD));
    lv_obj_set_size(current_, kInnerWidth, lv_font_get_line_height(regular));
    lv_label_set_long_mode(current_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_pos(current_, 14, 32);

    bar_ = lv_bar_create(panel);
    lv_obj_remove_style_all(bar_);
    lv_obj_set_size(bar_, kInnerWidth, 8);
    lv_obj_set_pos(bar_, 14, 54);
    lv_obj_set_style_radius(bar_, 4, 0);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar_, colors.bar, 0);
    lv_obj_set_style_radius(bar_, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar_, colors.primary, LV_PART_INDICATOR);
    lv_bar_set_range(bar_, 0, 1000);

    bytes_ = make_label(panel, mono, colors.text_disabled);
    lv_obj_set_pos(bytes_, 14, 66);

    speed_ = make_label(panel, mono, colors.text_disabled);
    lv_obj_align(speed_, LV_ALIGN_TOP_RIGHT, -14, 66);

    hint_ = make_label(panel, assets_.load_standard_font(12, app::StandardFontWeight::Bold), colors.primary);
    lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -8);

    hide();
}

void TransferPanel::show(const TransferStatus& status) {
    if (!core_obj_) {
        build();
    }
    shown_current_.clear();
    update(status);
    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void TransferPanel::update(const TransferStatus& status) {
    if (!core_obj_) {
        return;
    }
    lv_label_set_text(title_, status.title.c_str());

    if (status.files_total > 1) {
        // The file being worked on, counting from 1.
        const uint32_t shown = std::min(status.files_done + 1, status.files_total);
        lv_label_set_text_fmt(count_, "%u of %u", shown, status.files_total);
    } else {
        lv_label_set_text(count_, "");
    }
    lv_obj_align(count_, LV_ALIGN_TOP_RIGHT, -14, 12);

    // Only reset the label when the name changes, so long names keep scrolling.
    if (status.current != shown_current_) {
        shown_current_ = status.current;
        lv_label_set_text(current_, status.current.c_str());
    }

    const int32_t permille = status.bytes_total > 0
                                 ? static_cast<int32_t>(status.bytes_done * 1000 / status.bytes_total)
                                 : 0;
    lv_bar_set_value(bar_, std::clamp<int32_t>(permille, 0, 1000), LV_ANIM_OFF);

    if (status.bytes_total > 0) {
        const std::string text = remote::format_size(status.bytes_done) + " of " + remote::format_size(status.bytes_total);
        lv_label_set_text(bytes_, text.c_str());
    } else {
        lv_label_set_text(bytes_, "");
    }

    if (status.bytes_per_second > 0) {
        const std::string text = remote::format_size(static_cast<uint64_t>(status.bytes_per_second)) + "/s";
        lv_label_set_text(speed_, text.c_str());
    } else {
        lv_label_set_text(speed_, "");
    }
    lv_obj_align(speed_, LV_ALIGN_TOP_RIGHT, -14, 66);

    lv_label_set_text(hint_, status.cancelling ? "Cancelling..." : "Esc: Cancel");
}

void TransferPanel::hide() {
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool TransferPanel::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) && !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

} // namespace view::widgets
