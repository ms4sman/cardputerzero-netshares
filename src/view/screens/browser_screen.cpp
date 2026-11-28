/*
 * SPDX-License-Identifier: MIT
 */

#include "browser_screen.h"

#include "connection.h"
#include "listing.h"
#include "theme.h"
#include "toast.h"
#include "ui_const.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace screen {
namespace {

std::string lower_extension(const std::string& name) {
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0) {
        return {};
    }
    std::string ext = name.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext;
}

const char* icon_for(const remote::Entry& entry) {
    if (entry.is_dir) {
        return view::ICON_FOLDER;
    }
    static const struct {
        const char* icon;
        std::vector<std::string> extensions;
    } kTypes[] = {
        {view::ICON_FILE_IMAGE, {"jpg", "jpeg", "png", "gif", "bmp", "webp", "heic", "tif", "tiff", "svg"}},
        {view::ICON_FILE_AUDIO, {"mp3", "flac", "wav", "ogg", "opus", "m4a", "aac", "wma"}},
        {view::ICON_FILE_VIDEO, {"mp4", "mkv", "avi", "mov", "webm", "m4v", "wmv", "ts"}},
        {view::ICON_FILE_ZIP, {"zip", "7z", "rar", "tar", "gz", "xz", "bz2", "zst", "iso", "deb"}},
        {view::ICON_FILE_TEXT, {"txt", "md", "log", "csv", "json", "xml", "yaml", "yml", "ini", "conf", "pdf"}},
    };
    const std::string ext = lower_extension(entry.name);
    for (const auto& type : kTypes) {
        if (std::find(type.extensions.begin(), type.extensions.end(), ext) != type.extensions.end()) {
            return type.icon;
        }
    }
    return view::ICON_FILE;
}

remote::SortKey sort_key(model::SortOrder order) {
    switch (order) {
        case model::SortOrder::Size: return remote::SortKey::Size;
        case model::SortOrder::Date: return remote::SortKey::Date;
        case model::SortOrder::Name:
        default: return remote::SortKey::Name;
    }
}

} // namespace

BrowserScreen::BrowserScreen(ScreenContext context) : BaseScreen(context) {}

BrowserScreen::~BrowserScreen() {
    // Leaving mid-download stops it; the engine removes the partial file.
    if (progress_) {
        progress_->cancel = true;
    }
    if (progress_timer_) {
        lv_timer_delete(progress_timer_);
    }
    transfer_panel_.reset();
    list_.reset();
}

void BrowserScreen::build_content(lv_obj_t* content) {
    list_ = std::make_unique<view::widgets::ListView>(
        content, view_model(), assets(), 0, 0, view::kScreenWidth, view::kContentHeight);
    list_->build();
    // Over the whole screen, title bar included.
    transfer_panel_ = std::make_unique<view::widgets::TransferPanel>(lv_obj_get_screen(content), view_model(), assets());
    transfer_panel_->build();
    download_dir_ = remote::default_download_dir();
    load();
}

void BrowserScreen::update_title() {
    view_model().set_title(remote::location_title(view_model().active_share(), path_).c_str());
}

void BrowserScreen::load(const std::string& select_name) {
    state_ = State::Loading;
    update_title();
    list_->set_items({});
    list_->set_empty_message("Loading...", "");
    update_key_bar();

    const auto params = connect_params(view_model().active_server(), view_model().active_share());
    const std::string path = remote::join_path(path_);
    const uint32_t generation = ++generation_;

    worker().post([params, path, generation, select_name, alive = alive_token(), this](remote::RemoteFs& fs) {
        std::vector<remote::Entry> entries;
        std::string error;
        bool ok = fs.connected_to(params) || fs.connect(params, error);
        if (ok && !fs.list_dir(path, entries, error)) {
            // Servers drop idle sessions: reconnect once and try again.
            std::string retry_error;
            ok = fs.connect(params, retry_error) && fs.list_dir(path, entries, retry_error);
            if (!ok && !retry_error.empty()) {
                error = retry_error;
            }
        }
        return [this, alive, generation, ok, error, select_name, entries = std::move(entries)]() mutable {
            if (alive.expired() || generation != generation_) {
                return;  // screen gone, or the user has moved on
            }
            if (ok) {
                show_entries(std::move(entries), select_name);
            } else {
                show_error(error);
            }
        };
    });
}

void BrowserScreen::show_entries(std::vector<remote::Entry> entries, const std::string& select_name) {
    state_ = State::Loaded;
    all_entries_ = std::move(entries);
    apply_view(select_name);
}

// Sorts and filters the listing for display, keeping `select_name` selected.
void BrowserScreen::apply_view(const std::string& select_name) {
    entries_ = all_entries_;
    remote::filter_hidden(entries_, view_model().show_hidden());
    const auto order = view_model().sort_order();
    remote::sort_entries(entries_, sort_key(order));

    std::vector<view::widgets::ListItem> items;
    items.reserve(entries_.size());
    std::size_t selected = 0;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const auto& entry = entries_[i];
        std::string detail;
        if (order == model::SortOrder::Date) {
            detail = remote::format_date(entry.modified);
        } else if (!entry.is_dir) {
            detail = remote::format_size(entry.size);
        }
        items.push_back({icon_for(entry), entry.name, detail});
        if (!select_name.empty() && entry.name == select_name) {
            selected = i;
        }
    }
    list_->set_items(std::move(items), selected);

    const bool all_hidden = entries_.empty() && !all_entries_.empty();
    list_->set_empty_message("This folder is empty",
                             all_hidden ? "Only hidden files here (Tab to show them)" : "");
    update_key_bar();
}

void BrowserScreen::show_error(const std::string& message) {
    state_ = State::Failed;
    all_entries_.clear();
    entries_.clear();
    list_->set_items({});
    list_->set_empty_message("Couldn't open this folder", message.c_str());
    update_key_bar();
}

void BrowserScreen::update_key_bar() {
    if (state_ == State::Failed) {
        key_bar().set_hints({{"Enter", "Retry"}, {"Esc", "Back"}});
        return;
    }
    // Upload, new folder, rename and delete arrive in later phases; shown
    // now so the layout is final.
    key_bar().set_actions({
        {'4', view::ICON_DOWNLOAD, state_ == State::Loaded && !list_->empty()},
        {'5', view::ICON_UPLOAD, false},
        {'6', view::ICON_FOLDER_PLUS, false},
        {'7', view::ICON_EDIT, false},
        {'8', view::ICON_TRASH, false},
    });
}

const remote::Entry* BrowserScreen::selected_entry() const {
    if (state_ != State::Loaded || list_->empty() || list_->selected() >= entries_.size()) {
        return nullptr;
    }
    return &entries_[list_->selected()];
}

bool BrowserScreen::handle_key(uint32_t key, platform::KeyPhase phase) {
    if (phase == platform::KeyPhase::LongPress) {
        return false;
    }
    const bool press = phase == platform::KeyPhase::Press;

    // While preparing or downloading, only Esc (cancel) does anything.
    if (busy_ != Busy::None) {
        if (key == LV_KEY_ESC && press) {
            cancel_transfer();
        }
        return true;
    }

    if (key == LV_KEY_ESC || platform::is_left(key, false)) {
        if (press) {
            go_up();
        }
        return true;
    }
    if (state_ == State::Loaded && list_->handle_key(key)) {
        return true;
    }
    if (!press) {
        return false;
    }

    switch (key) {
        case LV_KEY_ENTER:
            if (state_ == State::Failed) {
                load();
            } else {
                open_selected();
            }
            return true;
        case LV_KEY_RIGHT:
        case 'c':
        case 'C':
            if (const auto* entry = selected_entry(); entry && entry->is_dir) {
                open_selected();
            }
            return true;
        case platform::kKeyTab:
            if (state_ == State::Loaded) {
                show_actions();
            }
            return true;
        case 'r':
        case 'R':
            if (state_ != State::Loading) {
                const auto* entry = selected_entry();
                load(entry ? entry->name : std::string{});
            }
            return true;
        case '4':
            start_download();
            return true;
        case '5':
        case '6':
        case '7':
        case '8':
            toast().show("This file operation isn't built yet", view::widgets::ToastTone::Warning);
            return true;
        default:
            return false;
    }
}

void BrowserScreen::open_selected() {
    const auto* entry = selected_entry();
    if (!entry) {
        return;
    }
    if (entry->is_dir) {
        path_.push_back(entry->name);
        load();
    } else {
        start_download();
    }
}

namespace {

// "~/Downloads/NetShares" for messages.
std::string display_path(const std::string& path) {
    const char* home = std::getenv("HOME");
    if (home && *home && path.rfind(home, 0) == 0) {
        return "~" + path.substr(std::strlen(home));
    }
    return path;
}

std::string summary(const remote::DownloadPlan& plan) {
    const std::string size = remote::format_size(plan.total_bytes);
    if (plan.files.size() == 1) {
        return size;
    }
    return std::to_string(plan.files.size()) + " files, " + size;
}

} // namespace

void BrowserScreen::start_download() {
    const auto* entry = selected_entry();
    if (!entry) {
        return;
    }
    busy_ = Busy::Preparing;
    progress_ = std::make_shared<remote::TransferProgress>();
    transfer_panel_->show({"Preparing...", entry->name});

    auto plan = std::make_shared<remote::DownloadPlan>();
    const auto params = connect_params(view_model().active_server(), view_model().active_share());
    const std::string remote_dir = remote::join_path(path_);
    const std::vector<remote::Entry> selection{*entry};
    const std::string name = entry->name;
    const std::string dest = download_dir_;  // copied: the job must not touch `this`

    worker().post([=, progress = progress_, alive = alive_token()](remote::RemoteFs& fs) {
        std::string error;
        bool ok = ensure_connected(fs, params, error) &&
                  remote::plan_download(fs, remote_dir, selection, dest, *plan, error, &progress->cancel);
        if (!ok && !progress->cancel) {
            // The server may have dropped an idle connection: retry once.
            error.clear();
            ok = fs.connect(params, error) &&
                 remote::plan_download(fs, remote_dir, selection, dest, *plan, error, &progress->cancel);
        }
        return [=]() {
            if (alive.expired()) {
                return;
            }
            transfer_panel_->hide();
            busy_ = Busy::None;
            if (progress->cancel) {
                toast().show("Download cancelled");
                return;
            }
            if (!ok) {
                inform("Couldn't start the download: " + error, name);
                return;
            }
            offer_download(plan, name);
        };
    });
}

void BrowserScreen::offer_download(std::shared_ptr<remote::DownloadPlan> plan, const std::string& name) {
    if (plan->files.empty()) {
        inform("Nothing to download: the folder is empty", name);
        return;
    }
    const uint64_t free = remote::free_space(download_dir_);
    if (free > 0 && plan->total_bytes > free) {
        inform("Not enough space: needs " + remote::format_size(plan->total_bytes) + ", " +
                   remote::format_size(free) + " free",
               name);
        return;
    }

    if (plan->conflicts == 0) {
        confirm("Download " + summary(*plan) + "?", name, "Download", false,
                [this, plan]() { begin_transfer(plan, remote::ConflictPolicy::Replace); });
        return;
    }

    // Some files already exist in the download folder: ask once for all.
    const std::string title = plan->conflicts == 1 ? std::string("Already downloaded")
                                                   : std::to_string(plan->conflicts) + " files already exist";
    std::vector<view::widgets::MenuItem> items;
    items.push_back({view::ICON_COPY, "Keep both", "", [this, plan]() {
                         begin_transfer(plan, remote::ConflictPolicy::KeepBoth);
                     }});
    items.push_back({view::ICON_REFRESH, "Replace", "", [this, plan]() {
                         begin_transfer(plan, remote::ConflictPolicy::Replace);
                     }});
    if (plan->files.size() > plan->conflicts) {
        items.push_back({view::ICON_SKIP, "Skip existing", "", [this, plan]() {
                             begin_transfer(plan, remote::ConflictPolicy::Skip);
                         }});
    }
    items.push_back({view::ICON_CANCEL, "Cancel", "", nullptr});
    show_menu(title, std::move(items));
}

void BrowserScreen::begin_transfer(std::shared_ptr<remote::DownloadPlan> plan, remote::ConflictPolicy policy) {
    busy_ = Busy::Downloading;
    progress_ = std::make_shared<remote::TransferProgress>();
    progress_->bytes_total = plan->total_bytes;
    progress_->files_total = static_cast<uint32_t>(plan->files.size());
    speed_ = 0;
    speed_last_bytes_ = 0;
    speed_last_tick_ = lv_tick_get();
    transfer_panel_->show(transfer_status());
    if (!progress_timer_) {
        progress_timer_ = lv_timer_create(progress_timer_cb, 200, this);
    }
    lv_timer_resume(progress_timer_);

    const auto params = connect_params(view_model().active_server(), view_model().active_share());
    const std::string dest = download_dir_;

    worker().post([=, progress = progress_, alive = alive_token()](remote::RemoteFs& fs) {
        remote::DownloadResult result;
        std::string error;
        if (!ensure_connected(fs, params, error)) {
            result.error = error;
        } else {
            result = remote::run_download(fs, *plan, dest, policy, *progress);
        }
        return [=]() {
            if (alive.expired()) {
                return;
            }
            lv_timer_pause(progress_timer_);
            transfer_panel_->hide();
            busy_ = Busy::None;
            progress_.reset();

            if (result.ok) {
                std::string message = "Saved to " + display_path(dest);
                if (result.skipped > 0) {
                    message += " (" + std::to_string(result.skipped) + " skipped)";
                }
                toast().show(message, view::widgets::ToastTone::Success, 3500);
            } else if (result.cancelled) {
                toast().show("Download cancelled");
            } else {
                inform("Download failed: " + result.error, result.failed_item);
            }
        };
    });
}

void BrowserScreen::cancel_transfer() {
    if (progress_) {
        progress_->cancel = true;
    }
    update_transfer_panel();
}

view::widgets::TransferStatus BrowserScreen::transfer_status() const {
    view::widgets::TransferStatus status;
    if (!progress_) {
        return status;
    }
    status.title = busy_ == Busy::Preparing ? "Preparing..." : "Downloading";
    status.current = progress_->current();
    status.bytes_done = progress_->bytes_done;
    status.bytes_total = progress_->bytes_total;
    status.files_done = progress_->files_done;
    status.files_total = progress_->files_total;
    status.bytes_per_second = speed_;
    status.cancelling = progress_->cancel;
    return status;
}

void BrowserScreen::update_transfer_panel() {
    if (!progress_ || busy_ != Busy::Downloading) {
        return;
    }
    // Speed over roughly the last second, smoothed so it doesn't jump around.
    const uint32_t elapsed = lv_tick_elaps(speed_last_tick_);
    if (elapsed >= 1000) {
        const uint64_t bytes = progress_->bytes_done;
        const double instant = static_cast<double>(bytes - speed_last_bytes_) * 1000.0 / elapsed;
        speed_ = speed_ > 0 ? speed_ * 0.5 + instant * 0.5 : instant;
        speed_last_bytes_ = bytes;
        speed_last_tick_ = lv_tick_get();
    }
    transfer_panel_->update(transfer_status());
}

void BrowserScreen::progress_timer_cb(lv_timer_t* timer) {
    static_cast<BrowserScreen*>(lv_timer_get_user_data(timer))->update_transfer_panel();
}

void BrowserScreen::go_up() {
    if (path_.empty()) {
        view_model().back_to_shares();
        return;
    }
    const std::string left = path_.back();
    path_.pop_back();
    load(left);  // select the folder we came out of
}

void BrowserScreen::show_actions() {
    const auto order = view_model().sort_order();
    const auto sort_item = [this, order](const char* label, model::SortOrder item_order) {
        view::widgets::MenuItem item;
        item.icon = view::ICON_SORT;
        item.label = label;
        item.state = order == item_order ? "current" : "";
        item.action = [this, item_order]() {
            const auto* entry = selected_entry();
            const std::string keep = entry ? entry->name : std::string{};
            view_model().set_sort_order(item_order);
            apply_view(keep);
        };
        return item;
    };

    std::vector<view::widgets::MenuItem> items;
    if (selected_entry()) {
        items.push_back({view::ICON_INFO, "Details", "", [this]() { show_info(); }});
    }
    items.push_back(sort_item("Sort by name", model::SortOrder::Name));
    items.push_back(sort_item("Sort by size", model::SortOrder::Size));
    items.push_back(sort_item("Sort by date", model::SortOrder::Date));
    const bool hidden = view_model().show_hidden();
    items.push_back({hidden ? view::ICON_EYE : view::ICON_EYE_SLASH, "Show hidden files", hidden ? "on" : "off",
                     [this, hidden]() {
                         const auto* entry = selected_entry();
                         const std::string keep = entry ? entry->name : std::string{};
                         view_model().set_show_hidden(!hidden);
                         apply_view(keep);
                     }});
    items.push_back({view::ICON_REFRESH, "Refresh", "", [this]() {
                         const auto* entry = selected_entry();
                         load(entry ? entry->name : std::string{});
                     }});
    show_menu(remote::location_title(view_model().active_share(), path_), std::move(items));
}

void BrowserScreen::show_info() {
    const auto* entry = selected_entry();
    if (!entry) {
        return;
    }
    std::string summary = entry->is_dir ? "Folder" : remote::format_size(entry->size);
    const std::string modified = remote::format_time(entry->modified);
    if (!modified.empty()) {
        summary += "  \xC2\xB7  " + modified;  // middle dot
    }
    inform(summary, entry->name);
}

view::widgets::HelpContent BrowserScreen::help() const {
    return {"Browsing",
            {
                {"Enter / C", "Open folder / download file"},
                {"4", "Download file or folder"},
                {"Esc / Z", "Up a folder (or to shares)"},
                {"Tab", "Sort, hidden files, details"},
                {"R", "Refresh"},
                {"PgUp / PgDn", "Page through long folders"},
                {"5 to 8", "More file operations (coming)"},
            }};
}

} // namespace screen
