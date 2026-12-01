/*
 * SPDX-License-Identifier: MIT
 *
 * File browser inside a share. Navigates folders in place: Enter opens a
 * folder, Esc goes up a level, and at the top returns to the share list.
 *
 * it). For one download, "Download to..." (Tab), or Tab in the download
 * dialog, switches the list to a folder picker on the device instead.
 * Uploads (5) switch the list to a picker over the device's home folder;
 * the chosen file or folder is uploaded into the remote folder the picker was opened from.
 */

#pragma once

#include "base_screen.h"
#include "list_view.h"
#include "remote_fs.h"
#include "transfer.h"
#include "transfer_panel.h"
#include "upload.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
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
    enum class Busy { None, Preparing, Transferring };

    // Listing (remote folder, or local folder while picking an upload).
    void load(const std::string& select_name = {});
    void load_local(const std::string& select_name = {});
    void reload_current();
    void show_entries(std::vector<remote::Entry> entries, const std::string& select_name);
    void show_error(const std::string& message);
    void handle_host_key(const remote::HostKeyProblem& problem, const std::string& select_name);
    void handle_certificate(const remote::HostKeyProblem& problem, const std::string& select_name);
    // The title for the current remote folder ("media/Music", "pi/Music").
    std::string location();
    remote::Protocol protocol();  // of the server being browsed
    void apply_view(const std::string& select_name);
    void update_title();
    void report_cleanup(const remote::LeftoverCleanup& cleanup);
    void update_key_bar();
    void open_selected();
    void go_up();
    void show_actions();
    void show_info();
    const remote::Entry* selected_entry() const;
    std::string selected_name() const;

    // Marking several items (Space): the marked entries in list order, or
    // the one under the cursor when nothing is marked.
    std::vector<remote::Entry> chosen_entries() const;
    void toggle_mark();
    void mark_all();
    void clear_marks();
    // "photo.jpg", or "3 items" when several are chosen.
    static std::string describe(const std::vector<remote::Entry>& entries);
    // "a.jpg, b.jpg and 3 more".
    static std::string describe_list(const std::vector<remote::Entry>& entries);

    // Upload picker.
    void enter_picker();
    void leave_picker(const std::string& select_remote = {});
    std::string local_dir() const;

    // Download folder picker: the same local list, folders only, for one
    // download of `selection` (5 saves there).
    void choose_download_folder(std::vector<remote::Entry> selection);
    void leave_folder_picker(bool download_here);
    void new_local_folder();

    // Transfers.
    using TransferJob = std::function<remote::TransferResult(remote::RemoteFs&, remote::TransferProgress&)>;
    using PrepareJob = std::function<bool(remote::RemoteFs&, const std::atomic<bool>& cancel, std::string& error)>;
    // Runs `job` on the worker behind a busy panel titled `title`; Esc
    // cancels. On failure shows "<fail_prefix>: <error>".
    void prepare(const std::string& name, PrepareJob job, std::function<void()> on_ready,
                 const std::string& title = "Preparing...", const std::string& fail_prefix = "Couldn't start");
    void new_folder();
    void rename_selected();
    void delete_selected();
    void delete_marked();
    void ask_conflicts(std::size_t conflicts, std::size_t files, const std::string& question, const std::string& name,
                       const std::string& verb, std::function<void(remote::ConflictPolicy)> go,
                       std::function<void()> elsewhere = nullptr);  // offered too, if set
    void run_transfer(const std::string& title, TransferJob job,
                      std::function<void(const remote::TransferResult&)> on_done);
    void start_download();  // the cursor item or the marked ones, to the download folder
    void download_to(std::vector<remote::Entry> selection, const std::string& dest);
    void start_upload();
    void cancel_transfer();
    void update_transfer_panel();
    view::widgets::TransferStatus transfer_status() const;
    static void progress_timer_cb(lv_timer_t* timer);

    std::unique_ptr<view::widgets::ListView> list_;
    std::unique_ptr<view::widgets::TransferPanel> transfer_panel_;
    State state_{State::Loading};
    std::vector<std::string> path_;           // remote folders below the share root
    std::vector<remote::Entry> all_entries_;  // as listed, before filtering
    std::vector<remote::Entry> entries_;      // as shown
    std::set<std::string> marked_;            // names marked in this folder
    uint32_t generation_{0};                  // ignores results of superseded loads

    bool picking_{false};
    std::vector<std::string> local_path_;     // local folders below the home folder
    std::string picker_root_;  // where the upload picker opened (Settings), absolute
    std::string remote_selection_;            // restored when leaving the picker
    bool choosing_folder_{false};             // the picker is choosing a download folder
    std::vector<remote::Entry> folder_for_;   // ...for these remote items
    std::set<std::string> saved_marks_;       // the remote marks, back when it closes

    Busy busy_{Busy::None};
    std::string transfer_title_;
    std::shared_ptr<remote::TransferProgress> progress_;
    lv_timer_t* progress_timer_{nullptr};
    std::string download_dir_;
    uint64_t speed_last_bytes_{0};
    uint32_t speed_last_tick_{0};
    double speed_{0};
};

} // namespace screen
