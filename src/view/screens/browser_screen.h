/*
 * SPDX-License-Identifier: MIT
 *
 * File browser inside a share. Navigates folders in place: Enter opens a
 * folder, Esc goes up a level, and at the top returns to the share list.
 */

#pragma once

#include "base_screen.h"
#include "download.h"
#include "list_view.h"
#include "remote_fs.h"
#include "transfer_panel.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace screen {

class BrowserScreen : public BaseScreen {
public:
    explicit BrowserScreen(ScreenContext context);
    ~BrowserScreen() override;

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    enum class State { Loading, Failed, Loaded };

    // Loads the current folder; selects `select_name` afterwards if found.
    void load(const std::string& select_name = {});
    void show_entries(std::vector<remote::Entry> entries, const std::string& select_name);
    void show_error(const std::string& message);
    void apply_view(const std::string& select_name);
    void update_title();
    void update_key_bar();
    void open_selected();
    void go_up();
    void show_actions();
    void show_info();
    const remote::Entry* selected_entry() const;

    // Downloads: plan (walk folders, check conflicts), confirm, transfer.
    enum class Busy { None, Preparing, Downloading };
    void start_download();
    void offer_download(std::shared_ptr<remote::DownloadPlan> plan, const std::string& name);
    void begin_transfer(std::shared_ptr<remote::DownloadPlan> plan, remote::ConflictPolicy policy);
    void update_transfer_panel();
    void cancel_transfer();
    view::widgets::TransferStatus transfer_status() const;
    static void progress_timer_cb(lv_timer_t* timer);

    std::unique_ptr<view::widgets::ListView> list_;
    std::unique_ptr<view::widgets::TransferPanel> transfer_panel_;
    Busy busy_{Busy::None};
    std::shared_ptr<remote::TransferProgress> progress_;
    lv_timer_t* progress_timer_{nullptr};
    std::string download_dir_;
    uint64_t speed_last_bytes_{0};
    uint32_t speed_last_tick_{0};
    double speed_{0};
    State state_{State::Loading};
    std::vector<std::string> path_;           // folders below the share root
    std::vector<remote::Entry> all_entries_;  // as listed, before filtering
    std::vector<remote::Entry> entries_;      // as shown
    uint32_t generation_{0};                  // ignores results of superseded loads
};

} // namespace screen
