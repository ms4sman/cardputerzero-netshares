/*
 * SPDX-License-Identifier: MIT
 */

#include "base_screen.h"

#include "asset_manager.h"
#include "bindings.h"
#include "system_sounds.h"
#include "theme.h"
#include "toast.h"

namespace screen {

BaseScreen::BaseScreen(ScreenContext context) : context_(context) {}

BaseScreen::~BaseScreen() {
    alive_.reset();  // expire pending worker completions first
    // Widgets next: they delete their own LVGL objects, then the root goes.
    menu_.reset();
    prompt_.reset();
    dialog_.reset();
    key_bar_.reset();
    title_bar_.reset();
    if (root_ && lv_obj_is_valid(root_)) {
        lv_obj_delete(root_);
    }
}

void BaseScreen::init() {
    if (root_) {
        return;
    }

    root_ = lv_obj_create(nullptr);
    lv_obj_remove_style_all(root_);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(root_, view::kScreenWidth, view::kScreenHeight);
    reactive::bind_theme(root_, context_.view_model.dark_mode_subject(), reactive::ThemeRole::Screen);

    title_bar_ = std::make_unique<view::widgets::TitleBar>(root_, context_.view_model, context_.assets);
    title_bar_->build();

    auto* content = lv_obj_create(root_);
    lv_obj_remove_style_all(content);
    lv_obj_set_pos(content, 0, view::kContentTop);
    lv_obj_set_size(content, view::kScreenWidth, view::kContentHeight);
    lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    key_bar_ = std::make_unique<view::widgets::KeyBar>(root_, context_.view_model, context_.assets);
    key_bar_->build();

    build_content(content);

    // Last, so it sits above everything else on the screen.
    dialog_ = std::make_unique<view::widgets::ConfirmDialog>(root_, context_.view_model, context_.assets);
    dialog_->build();
    menu_ = std::make_unique<view::widgets::ActionMenu>(root_, context_.view_model, context_.assets);
    menu_->build();
    prompt_ = std::make_unique<view::widgets::TextPrompt>(root_, context_.view_model, context_.assets);
    prompt_->build();
}

lv_obj_t* BaseScreen::root() const {
    return root_;
}

bool BaseScreen::dispatch_key(uint32_t key, platform::KeyPhase phase) {
    // Gh0st's feedback sounds for the keys every screen shares (list moves
    // tick in ListView; Space and form rows in their screens). Decided before
    // the key acts, while the key bar still shows what it does.
    if (phase == platform::KeyPhase::Press) {
        const bool overlay = (prompt_ && prompt_->visible()) || (dialog_ && dialog_->visible()) ||
                             (menu_ && menu_->visible());
        if (key == LV_KEY_ENTER) {
            platform::play_sound(platform::Sound::Select);
        } else if (key == LV_KEY_ESC && (overlay || !is_home())) {
            platform::play_sound(platform::Sound::Back);
        } else if (!overlay && key_bar_ && key_bar_->offers(key)) {
            platform::play_sound(platform::Sound::Select);
        }
    }
    return route_key(key, phase);
}

bool BaseScreen::route_key(uint32_t key, platform::KeyPhase phase) {
    if (prompt_ && prompt_->visible()) {
        if (phase != platform::KeyPhase::LongPress) {
            prompt_->handle_key(key);
        }
        return true;
    }
    if (dialog_ && dialog_->visible()) {
        if (phase == platform::KeyPhase::Press) {
            dialog_->handle_key(key);
        }
        return true;
    }
    if (menu_ && menu_->visible()) {
        if (phase != platform::KeyPhase::LongPress) {
            menu_->handle_key(key);
        }
        return true;
    }
    return handle_key(key, phase);
}

viewmodel::BaseViewModel& BaseScreen::view_model() { return context_.view_model; }
app::AssetManager& BaseScreen::assets() { return context_.assets; }
view::widgets::Toast& BaseScreen::toast() { return context_.toast; }
view::widgets::KeyBar& BaseScreen::key_bar() { return *key_bar_; }

void BaseScreen::confirm(const std::string& prompt,
                         const std::string& subject,
                         const std::string& confirm_label,
                         bool destructive,
                         std::function<void()> on_confirm,
                         const std::string& alternative_detail,
                         const std::string& alternative_hint,
                         std::function<void()> on_alternative) {
    context_.toast.hide();
    dialog_->show(prompt, subject, confirm_label, destructive, std::move(on_confirm));
    if (on_alternative) {
        dialog_->set_alternative(alternative_detail, alternative_hint, std::move(on_alternative));
    }
}

void BaseScreen::confirm_code(const std::string& prompt,
                              const std::string& code,
                              const std::string& confirm_label,
                              bool destructive,
                              std::function<void()> on_confirm,
                              bool show_cancel) {
    context_.toast.hide();
    dialog_->show_code(prompt, code, confirm_label, destructive, std::move(on_confirm), show_cancel);
}

void BaseScreen::inform(const std::string& line, const std::string& subject) {
    context_.toast.hide();
    dialog_->show(line, subject, "OK", false, nullptr, false);
}

void BaseScreen::ask_text(const std::string& prompt,
                          bool password,
                          std::function<void(const std::string&)> on_submit,
                          const std::string& initial) {
    context_.toast.hide();
    prompt_->show(prompt, password, std::move(on_submit), initial);
}

void BaseScreen::show_menu(const std::string& title, std::vector<view::widgets::MenuItem> items) {
    context_.toast.hide();
    menu_->show(title, std::move(items));
}

remote::Worker& BaseScreen::worker() { return context_.worker; }

} // namespace screen
