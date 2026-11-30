/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"

#include "application_config.h"
#include "asset_manager.h"
#include "help_popup.h"
#include "logger.h"
#include "linux_input.h"
#include "screenshot_service.h"
#include "screen_manager.h"
#include "base_viewmodel.h"
#include "server_store.h"
#include "settings.h"
#include "known_hosts.h"
#include "download.h"
#include "theme.h"
#include "toast.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if USE_DESKTOP
#include "desktop_key_script.h"
#include "desktop_simulator_frame.h"
#include "desktop_throttle.h"
#endif

#if !USE_DESKTOP
#if APP_USE_DRM
#include "src/drivers/display/drm/lv_linux_drm.h"
#else
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif
#endif

#ifndef APP_FRAMEBUFFER_DEVICE
#define APP_FRAMEBUFFER_DEVICE "/dev/fb0"
#endif

#ifndef APP_DRM_DEVICE
#define APP_DRM_DEVICE "/dev/dri/card0"
#endif

#ifndef APP_DRM_CONNECTOR_ID
#define APP_DRM_CONNECTOR_ID -1
#endif

#ifndef APP_CONFIG_FILE
#define APP_CONFIG_FILE "netshares.conf"
#endif

namespace app {
namespace {

void quit_requested_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* running = static_cast<bool*>(lv_observer_get_user_data(observer));
    if (running && lv_subject_get_int(subject)) {
        *running = false;
    }
}

struct DarkModePersistence {
    std::string config_path;
    bool last_dark_mode;
};

std::string writable_config_path() {
#if USE_DESKTOP
    return APP_CONFIG_FILE;
#else
    if (const char* xdg_config_home = std::getenv("XDG_CONFIG_HOME")) {
        const std::filesystem::path root(xdg_config_home);
        if (!root.empty() && root.is_absolute()) {
            return (root / "netshares" / "netshares.conf").string();
        }
    }
    if (const char* home = std::getenv("HOME")) {
        const std::filesystem::path root(home);
        if (!root.empty() && root.is_absolute()) {
            return (root / ".config" / "netshares" / "netshares.conf").string();
        }
    }
    return APP_CONFIG_FILE;
#endif
}

void persist_dark_mode_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* persistence = static_cast<DarkModePersistence*>(lv_observer_get_user_data(observer));
    if (!persistence) {
        return;
    }
    const bool dark_mode = lv_subject_get_int(subject) != 0;
    if (dark_mode == persistence->last_dark_mode) {
        return;
    }
    persistence->last_dark_mode = dark_mode;

    ApplicationConfig config;
    config.dark_mode = dark_mode;
    std::string error;
    if (save_application_config(persistence->config_path, config, error)) {
        LOG_INFO("saved config: {} (dark_mode={})",
                 persistence->config_path,
                 config.dark_mode ? "yes" : "no");
    } else {
        LOG_WARN("failed to save config {}: {}", persistence->config_path, error);
    }
}

// Receives every key from the input router. Handles the app-wide keys
// (screenshot, help, hold-Esc-to-exit) and passes the rest to the current
// screen.
class KeyDispatcher {
public:
    KeyDispatcher(viewmodel::BaseViewModel& view_model,
                  ScreenManager& screens,
                  view::widgets::Toast& toast,
                  view::widgets::HelpPopup& help)
        : view_model_(view_model), screens_(screens), toast_(toast), help_(help) {
        platform::set_key_listener(key_listener, this);
        platform::set_key_release_listener(key_release_listener, this);
    }

    ~KeyDispatcher() {
        platform::clear_key_release_listener(key_release_listener, this);
        platform::clear_key_listener(key_listener, this);
    }

    KeyDispatcher(const KeyDispatcher&) = delete;
    KeyDispatcher& operator=(const KeyDispatcher&) = delete;

private:
    using Phase = platform::KeyPhase;

    bool handle_key(uint32_t key, Phase phase) {
        if (key == platform::kKeyPrintScreen) {
            if (phase == Phase::Press) {
                take_screenshot();
            }
            return true;
        }

        auto* screen = screens_.current_screen();

        if (key == platform::kKeyHelp) {
            if (phase == Phase::Press) {
                toast_.hide();
                if (help_.visible()) {
                    help_.hide();
                } else if (screen) {
                    help_.show(screen->help());
                }
            }
            return true;
        }

        if (help_.visible()) {
            if (key == LV_KEY_ESC && phase == Phase::Press) {
                help_.hide();
            }
            return true;
        }

        if (key == LV_KEY_ESC) {
            return handle_escape(screen, phase);
        }

        return screen && screen->dispatch_key(key, phase);
    }

    // Short Esc goes back (the screen decides what that means). On the home
    // screen, where there is nothing to go back to, holding Esc exits.
    bool handle_escape(screen::BaseScreen* screen, Phase phase) {
        if (phase == Phase::Press) {
            exit_armed_ = false;
            if (screen && screen->dispatch_key(LV_KEY_ESC, phase)) {
                return true;
            }
            if (screen && screen->is_home()) {
                exit_armed_ = true;
                toast_.show_persistent_highlighted("Hold ", "Esc", " to exit", view::widgets::ToastTone::Warning);
            }
            return true;
        }
        if (phase == Phase::LongPress && exit_armed_) {
            exit_armed_ = false;
            toast_.hide();
            view_model_.request_quit();
        }
        return true;
    }

    void handle_release(uint32_t key) {
        if (key == LV_KEY_ESC && exit_armed_) {
            exit_armed_ = false;
            toast_.hide();
        }
    }

    void take_screenshot() {
        const auto result = platform::screenshot::capture_active_screen();
        if (result.success) {
            LOG_INFO("screenshot saved: {}", result.path);
            toast_.show_highlighted("Saved to ", result.path, "", view::widgets::ToastTone::Success, 5200, true);
        } else {
            LOG_WARN("screenshot failed: {}", result.error);
            toast_.show("Screenshot failed: " + result.error, view::widgets::ToastTone::Error, 3200);
        }
    }

    static bool key_listener(uint32_t key, platform::KeyPhase phase, void* user_data) {
        auto* dispatcher = static_cast<KeyDispatcher*>(user_data);
        return dispatcher && dispatcher->handle_key(key, phase);
    }

    static void key_release_listener(uint32_t key, void* user_data) {
        auto* dispatcher = static_cast<KeyDispatcher*>(user_data);
        if (dispatcher) {
            dispatcher->handle_release(key);
        }
    }

    viewmodel::BaseViewModel& view_model_;
    ScreenManager& screens_;
    view::widgets::Toast& toast_;
    view::widgets::HelpPopup& help_;
    bool exit_armed_{false};
};

#if !USE_DESKTOP
lv_display_t* init_device_display() {
#if APP_USE_DRM
    auto* display = lv_linux_drm_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_drm_set_file(display, APP_DRM_DEVICE, APP_DRM_CONNECTOR_ID) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#else
    auto* display = lv_linux_fbdev_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_fbdev_set_file(display, APP_FRAMEBUFFER_DEVICE) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#endif
}
#endif

} // namespace

int Application::run() {
    logger::Logger::init();
    logger::Logger::set_tag("netshares");

    lv_init();

    AssetManager assets;
    for (const auto& root : assets.roots()) {
        LOG_INFO("asset root: {}", root.string());
    }

    viewmodel::BaseViewModel view_model;
    const std::string user_config_path = writable_config_path();
    std::string loaded_config_path = APP_CONFIG_FILE;
    if (user_config_path != APP_CONFIG_FILE) {
        std::error_code filesystem_error;
        if (std::filesystem::is_regular_file(user_config_path, filesystem_error)) {
            loaded_config_path = user_config_path;
        }
    }

    ApplicationConfig config;
    std::string config_error;
    if (load_application_config(loaded_config_path, config, config_error)) {
        view_model.set_dark_mode(config.dark_mode);
        LOG_INFO("loaded config: {} (dark_mode={})",
                 loaded_config_path,
                 config.dark_mode ? "yes" : "no");
    } else {
        LOG_WARN("failed to load config {}: {}; using defaults", loaded_config_path, config_error);
    }

#if USE_DESKTOP
    DesktopSimulatorFrame simulator_frame(assets);
    auto* display = simulator_frame.display();
#else
    auto* display = init_device_display();
#endif
    if (!display) {
        LOG_ERROR("failed to initialize display");
        return 1;
    }

    auto* standard_font = assets.load_standard_font(14);
    view::apply_lvgl_theme(display,
                           view_model.is_dark_mode(),
                           standard_font ? standard_font : LV_FONT_DEFAULT);

#if USE_DESKTOP
    simulator_frame.bind_dark_mode(view_model.dark_mode_subject());
#endif

    // Overlays live on the top layer so they survive screen changes.
    view::widgets::Toast toast(lv_layer_top(), view_model, assets);
    toast.build();
    view::widgets::HelpPopup help(lv_layer_top(), view_model, assets);
    help.build();

    const std::string server_store = model::default_server_store_path();
    if (const auto error = view_model.load_servers(server_store); !error.empty()) {
        LOG_WARN("failed to load servers: {}", error);
        toast.show("Couldn't load saved servers", view::widgets::ToastTone::Error, 4000);
    } else {
        LOG_INFO("loaded {} servers from {}", view_model.servers().size(), server_store);
    }
    const std::string settings_path = model::default_settings_path();
    if (const auto error = view_model.load_settings(settings_path); !error.empty()) {
        LOG_WARN("failed to load settings: {}", error);
        toast.show("Couldn't load settings", view::widgets::ToastTone::Error, 4000);
    }

    // SFTP server keys: trusted ones are saved in our own known_hosts; the
    // user's ~/.ssh/known_hosts counts too, but is never changed.
    remote::SftpOptions sftp_options;
    sftp_options.known_hosts = model::known_hosts_path();
    sftp_options.user_known_hosts = model::user_known_hosts_path();
    // WebDAV certificates not from a known authority, once the user trusts them.
    remote::WebDavOptions webdav_options;
    webdav_options.trusted_certs = model::trusted_certs_path();

    // All network I/O runs on this worker's thread; its results are applied
    // on the UI thread by the pump timer.
#if USE_DESKTOP
    remote::Worker worker(maybe_throttle(remote::make_remote_fs(sftp_options, webdav_options)));  // NETSHARES_TEST_THROTTLE_KBPS
#else
    remote::Worker worker(remote::make_remote_fs(sftp_options, webdav_options));
#endif
    lv_timer_t* worker_pump = lv_timer_create(
        [](lv_timer_t* timer) { static_cast<remote::Worker*>(lv_timer_get_user_data(timer))->pump(); },
        20,
        &worker);

    // If the app was killed mid-download, a "*.netshares-part" file was left
    // behind. Remove those first: jobs run in order, so this finishes before
    // any download can start writing new ones.
    {
        std::vector<std::string> folders{model::default_download_dir()};
        if (view_model.download_dir() != folders.front()) {
            folders.push_back(view_model.download_dir());
        }
        worker.post([folders](remote::RemoteFs&) -> remote::Worker::Completion {
            for (const auto& folder : folders) {
                if (const std::size_t removed = remote::remove_partial_files(folder); removed > 0) {
                    LOG_INFO("removed {} unfinished download(s) from {}", removed, folder);
                }
            }
            return nullptr;
        });
    }

    ScreenManager screen_manager(screen::ScreenContext{view_model, assets, toast, worker});
    screen_manager.start();
    KeyDispatcher key_dispatcher(view_model, screen_manager, toast, help);
#if USE_DESKTOP
    DesktopKeyScript key_script(simulator_frame, view_model);  // no-op unless NETSHARES_TEST_KEYS is set
#endif

    DarkModePersistence dark_mode_persistence{user_config_path, view_model.is_dark_mode()};
    auto* dark_mode_observer = lv_subject_add_observer(view_model.dark_mode_subject(),
                                                        persist_dark_mode_observer,
                                                        &dark_mode_persistence);

    bool running = true;
    auto* quit_observer = lv_subject_add_observer(view_model.quit_requested_subject(),
                                                  quit_requested_observer,
                                                  &running);

    LOG_INFO("LVGL app started at {}x{}", lv_display_get_horizontal_resolution(display),
             lv_display_get_vertical_resolution(display));
#if !USE_DESKTOP
    // Without a delay callback LVGL's lv_delay_ms() busy-waits, which kept a
    // whole core at 100% on the device even when idle. Sleep for real.
    lv_delay_set_cb([](uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); });
#endif

    // Sleep until LVGL's next timer is due (animations, input polling, the
    // worker pump), but at most 10 ms so keys stay responsive.
    constexpr uint32_t kMaxIdleMs = 10;
    while (running
#if USE_DESKTOP
           && simulator_frame.process_events()
#endif
    ) {
        const uint32_t until_next = lv_timer_handler();
        lv_delay_ms(std::clamp<uint32_t>(until_next, 1, kMaxIdleMs));
    }

    lv_timer_delete(worker_pump);
    if (quit_observer) {
        lv_observer_remove(quit_observer);
    }
    if (dark_mode_observer) {
        lv_observer_remove(dark_mode_observer);
    }

    return 0;
}

} // namespace app
