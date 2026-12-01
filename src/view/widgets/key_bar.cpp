/*
 * SPDX-License-Identifier: MIT
 */

#include "key_bar.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "bindings.h"
#include "theme.h"

namespace view::widgets {
namespace {

constexpr int kIndicatorWidth  = 2;
constexpr int kIndicatorHeight = 5;

} // namespace

KeyBar::KeyBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void KeyBar::build() {
    if (core_obj_) {
        return;
    }

    const auto colors = palette(view_model_.is_dark_mode());

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_pos(core_obj_, 0, kKeyBarTop);
    lv_obj_set_size(core_obj_, kScreenWidth, kKeyBarHeight);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(core_obj_, view_model_.dark_mode_subject(), reactive::ThemeRole::Screen);

    auto* icon_font = assets_.load_icon_font(kKeyIconSize);
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        const int center_x = kKeySlotCenterX[i];

        auto* icon = lv_label_create(core_obj_);
        lv_obj_set_style_text_font(icon, icon_font, 0);
        lv_label_set_text(icon, "");
        lv_obj_set_size(icon, kKeyIconSize + 4, kKeyIconSize + 2);
        lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(icon, center_x - (kKeyIconSize + 4) / 2, kKeyIconCenterY - kKeyBarTop - kKeyIconSize / 2);

        auto* indicator = lv_obj_create(core_obj_);
        lv_obj_remove_style_all(indicator);
        lv_obj_set_size(indicator, kIndicatorWidth, kIndicatorHeight);
        lv_obj_set_pos(indicator, center_x - kIndicatorWidth / 2, kKeyBarHeight - kIndicatorHeight);
        lv_obj_set_style_bg_opa(indicator, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(indicator, colors.text_disabled, 0);

        slots_[i] = {icon, indicator};
    }

    hint_row_ = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(hint_row_);
    lv_obj_set_size(hint_row_, kScreenWidth, kKeyBarHeight);
    lv_obj_set_flex_flow(hint_row_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hint_row_, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(hint_row_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(hint_row_, LV_OBJ_FLAG_HIDDEN);

    set_actions({});
}

void KeyBar::set_actions(const std::vector<KeyAction>& actions) {
    if (!core_obj_) {
        return;
    }
    const auto colors = palette(view_model_.is_dark_mode());
    lv_obj_add_flag(hint_row_, LV_OBJ_FLAG_HIDDEN);
    live_keys_.clear();

    for (std::size_t i = 0; i < slots_.size(); ++i) {
        const char key = static_cast<char>('4' + i);
        const KeyAction* action = nullptr;
        for (const auto& candidate : actions) {
            if (candidate.key == key) {
                action = &candidate;
            }
        }

        auto& slot = slots_[i];
        if (!action) {
            lv_obj_add_flag(slot.icon, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(slot.indicator, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        if (action->enabled) {
            live_keys_ += key;
        }
        lv_label_set_text(slot.icon, action->icon);
        lv_obj_set_style_text_color(slot.icon, action->enabled ? colors.text : colors.border, 0);
        lv_obj_remove_flag(slot.icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(slot.indicator, LV_OBJ_FLAG_HIDDEN);
    }
}

bool KeyBar::offers(uint32_t key) const {
    return key >= '4' && key <= '8' && live_keys_.find(static_cast<char>(key)) != std::string::npos;
}

void KeyBar::set_hints(const std::vector<KeyHint>& hints) {
    if (!core_obj_) {
        return;
    }
    const auto colors = palette(view_model_.is_dark_mode());
    for (auto& slot : slots_) {
        lv_obj_add_flag(slot.icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(slot.indicator, LV_OBJ_FLAG_HIDDEN);
    }

    live_keys_.clear();
    for (const auto& hint : hints) {
        if (hint.key.size() == 1 && hint.key[0] >= '4' && hint.key[0] <= '8') {
            live_keys_ += hint.key;
        }
    }

    lv_obj_clean(hint_row_);
    auto* key_font = assets_.load_standard_font(12, app::StandardFontWeight::Bold);
    auto* label_font = assets_.load_standard_font(12);
    for (const auto& hint : hints) {
        auto* item = lv_obj_create(hint_row_);
        lv_obj_remove_style_all(item);
        lv_obj_set_size(item, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(item, 4, 0);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_SCROLLABLE);

        auto* key = lv_label_create(item);
        lv_label_set_text(key, hint.key.c_str());
        lv_obj_set_style_text_font(key, key_font, 0);
        lv_obj_set_style_text_color(key, colors.primary, 0);

        auto* label = lv_label_create(item);
        lv_label_set_text(label, hint.label.c_str());
        lv_obj_set_style_text_font(label, label_font, 0);
        lv_obj_set_style_text_color(label, colors.text_disabled, 0);
    }
    lv_obj_remove_flag(hint_row_, LV_OBJ_FLAG_HIDDEN);
}

} // namespace view::widgets
