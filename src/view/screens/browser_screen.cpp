/*
 * SPDX-License-Identifier: MIT
 */

#include "browser_screen.h"

#include "connection.h"
#include "download.h"
#include "file_ops.h"
#include "listing.h"
#include "settings.h"
#include "system_sounds.h"
#include "theme.h"
#include "toast.h"
#include "ui_const.h"
#include "upload.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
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

// "~/Downloads/NetShares" for messages.
std::string display_path(const std::string& path) {
    return model::display_path(path, model::home_dir());
}

// "37 files, 1.2 GB" or just "3.5 MB" for one file.
std::string summary(std::size_t files, uint64_t bytes) {
    const std::string size = remote::format_size(bytes);
    return files == 1 ? size : std::to_string(files) + " files, " + size;
}

} // namespace

BrowserScreen::BrowserScreen(ScreenContext context) : BaseScreen(context) {}

BrowserScreen::~BrowserScreen() {
    // Leaving mid-transfer stops it; the engine removes the partial file.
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
    download_dir_ = view_model().download_dir();
    load();
}

// --- Listing ------------------------------------------------------------------

void BrowserScreen::update_title() {
    // "3 selected · Photos" while items are marked: the count first, since a
    // long title is cut off or scrolls.
    const std::string marks =
        marked_.empty() ? std::string() : std::to_string(marked_.size()) + " selected  \xC2\xB7  ";
    const std::string remote_location = location();
    if (!picking_) {
        view_model().set_title((marks + remote_location).c_str());
        return;
    }
    if (choosing_folder_) {
        view_model().set_title(("Save in " + display_path(local_dir())).c_str());
        return;
    }
    // "~/Downloads → media/Music": where from, and where to.
    const std::string local = display_path(local_dir());
    view_model().set_title((marks + local + " \xE2\x86\x92 " + remote_location).c_str());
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
        bool ok = ensure_connected(fs, params, error);
        if (ok && !fs.list_dir(path, entries, error)) {
            // Servers drop idle sessions: reconnect once and try again.
            std::string retry_error;
            ok = fs.connect(params, retry_error) && fs.list_dir(path, entries, retry_error);
            if (!ok && !retry_error.empty()) {
                error = retry_error;
            }
        }
        // Leftovers of uploads interrupted earlier (the app was killed): tidy
        // them up before showing the folder.
        remote::LeftoverCleanup cleanup;
        if (ok) {
            cleanup = remote::clean_up_leftovers(fs, path, entries, static_cast<int64_t>(std::time(nullptr)));
        }
        const remote::HostKeyProblem problem = ok ? remote::HostKeyProblem{} : fs.host_key_problem();
        return [this, alive, generation, ok, error, problem, select_name, cleanup,
                entries = std::move(entries)]() mutable {
            if (alive.expired() || generation != generation_) {
                return;  // screen gone, or the user has moved on
            }
            if (ok) {
                show_entries(std::move(entries), select_name);
                report_cleanup(cleanup);
            } else if (problem.kind != remote::HostKeyProblem::Kind::None) {
                handle_host_key(problem, select_name);
            } else {
                show_error(error);
            }
        };
    });
}

// Says what clean_up_leftovers() did, if anything.
void BrowserScreen::report_cleanup(const remote::LeftoverCleanup& cleanup) {
    if (!cleanup.restored.empty()) {
        const std::string what = cleanup.restored.size() == 1
                                     ? cleanup.restored.front()
                                     : std::to_string(cleanup.restored.size()) + " files";
        toast().show("Restored " + what + " after an interrupted replace", view::widgets::ToastTone::Warning, 4500);
    } else if (cleanup.removed > 0) {
        toast().show("Cleaned up " + std::to_string(cleanup.removed) +
                     (cleanup.removed == 1 ? " unfinished upload" : " unfinished uploads"));
    }
}

namespace {

// "ssh-ed25519" -> "ED25519", as `ssh-keygen -l` shows it.
std::string key_type_name(const std::string& type) {
    if (type == "ssh-ed25519") return "ED25519";
    if (type.rfind("ecdsa", 0) == 0) return "ECDSA";
    if (type == "ssh-rsa" || type.rfind("rsa-", 0) == 0) return "RSA";
    return type;
}

// "SHA256:<43 characters>" (an SSH key) or 64 hex digits (a certificate,
// as browsers show it) on two lines for the dialog.
std::string fingerprint_lines(const std::string& fingerprint) {
    if (fingerprint.size() <= 32) {
        return fingerprint;
    }
    const bool ssh = fingerprint.rfind("SHA256:", 0) == 0;
    const std::size_t split = ssh ? 7 + (fingerprint.size() - 7) / 2  // after "SHA256:" and half the rest
                                  : fingerprint.size() / 2;
    return fingerprint.substr(0, split) + "\n" + fingerprint.substr(split);
}

} // namespace

std::string BrowserScreen::location() {
    // An SFTP server opened at the home folder has no share name, and a
    // WebDAV path ("remote.php/dav/files/me") means nothing to the user: use
    // the server's name.
    const std::string& share = view_model().active_share();
    const auto& server = view_model().active_server();
    return remote::location_title(share.empty() || server.is_webdav() ? server.display_name() : share, path_);
}

remote::Protocol BrowserScreen::protocol() {
    return protocol_of(view_model().active_server());
}

// The SFTP server's key, or the WebDAV server's certificate, is unknown (ask
// whether to trust it) or has changed (refuse, with a warning). See
// docs/SFTP.md, "Host keys", and docs/WEBDAV.md, "Security".
void BrowserScreen::handle_host_key(const remote::HostKeyProblem& problem, const std::string& select_name) {
    const std::string host = view_model().active_server().display_name();
    const bool certificate = problem.key_type == "certificate";
    if (certificate) {
        handle_certificate(problem, select_name);
        return;
    }
    const std::string type = key_type_name(problem.key_type);
    if (problem.kind == remote::HostKeyProblem::Kind::Unknown) {
        show_error("Not connected: the server's key isn't trusted yet");
        confirm_code("First connection to " + host + ". Trust its " + type + " key?",
                     fingerprint_lines(problem.fingerprint), "Trust", false,
                     [this, fingerprint = problem.fingerprint, select_name]() {
                         view_model().accept_host_key(fingerprint);
                         load(select_name);
                     });
        return;
    }
    show_error("Not connected: the server's key has changed");
    confirm_code(host + "'s key has changed! This may not be your server.",
                 fingerprint_lines(problem.fingerprint), "OK", true,
                 [this]() {
                     view_model().back_to_shares();
                     toast().show("If the server was reinstalled, edit it (6) and forget its saved key",
                                  view::widgets::ToastTone::Warning, 6000);
                 },
                 false);
}

// A WebDAV server's certificate isn't from a known authority (self-signed):
// ask whether to trust it. Or it changed since the user trusted it: refuse.
void BrowserScreen::handle_certificate(const remote::HostKeyProblem& problem, const std::string& select_name) {
    const std::string host = view_model().active_server().display_name();
    if (problem.kind == remote::HostKeyProblem::Kind::Unknown) {
        show_error("Not connected: the certificate isn't trusted yet");
        confirm_code(host + "'s certificate isn't from a known authority. Trust this one?",
                     fingerprint_lines(problem.fingerprint), "Trust", false,
                     [this, fingerprint = problem.fingerprint, select_name]() {
                         view_model().accept_host_key(fingerprint);
                         load(select_name);
                     });
        return;
    }
    show_error("Not connected: the certificate has changed");
    confirm_code(host + "'s certificate has changed! This may not be your server.",
                 fingerprint_lines(problem.fingerprint), "OK", true,
                 [this]() {
                     view_model().back_to_shares();
                     toast().show("If the certificate was replaced, edit the server (6) and forget it",
                                  view::widgets::ToastTone::Warning, 6000);
                 },
                 false);
}

std::string BrowserScreen::local_dir() const {
    std::filesystem::path dir(picker_root_);
    for (const auto& part : local_path_) {
        dir /= part;
    }
    return dir.string();
}

// The device's own storage is local and fast, so it's listed directly.
void BrowserScreen::load_local(const std::string& select_name) {
    ++generation_;  // drop any remote listing still on its way
    update_title();
    std::vector<remote::Entry> entries;
    std::string error;
    if (remote::list_local_dir(local_dir(), entries, error)) {
        show_entries(std::move(entries), select_name);
    } else {
        show_error(error);
    }
}

void BrowserScreen::reload_current() {
    const std::string keep = selected_name();
    if (picking_) {
        load_local(keep);
    } else {
        load(keep);
    }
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
    if (choosing_folder_) {
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                      [](const remote::Entry& entry) { return !entry.is_dir; }),
                       entries_.end());
    }
    const auto order = view_model().sort_order();
    remote::sort_entries(entries_, sort_key(order));

    // Marks are kept by name across a refresh or a new sort; one that's no
    // longer shown (deleted, or a hidden file now filtered out) is dropped.
    std::set<std::string> still_marked;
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
        const bool marked = marked_.count(entry.name) > 0;
        if (marked) {
            still_marked.insert(entry.name);
        }
        items.push_back({icon_for(entry), entry.name, detail, marked});
        if (!select_name.empty() && entry.name == select_name) {
            selected = i;
        }
    }
    marked_ = std::move(still_marked);
    list_->set_items(std::move(items), selected);
    update_title();

    const bool all_hidden = entries_.empty() && !all_entries_.empty();
    if (choosing_folder_) {
        list_->set_empty_message("No folders here", "5 saves here, 6 makes a new folder");
    } else {
        list_->set_empty_message("This folder is empty",
                                 all_hidden ? "Only hidden files here (Tab to show them)" : "");
    }
    update_key_bar();
}

void BrowserScreen::show_error(const std::string& message) {
    platform::play_sound(platform::Sound::Error);
    state_ = State::Failed;
    all_entries_.clear();
    entries_.clear();
    list_->set_items({});
    list_->set_empty_message("Couldn't open this folder", message.c_str());
    update_key_bar();
}

void BrowserScreen::update_key_bar() {
    if (choosing_folder_) {
        if (state_ == State::Loaded) {
            key_bar().set_hints(
                {{"5", "Save here"}, {"6", "New folder"}, {"Esc", local_path_.empty() ? "Cancel" : "Up"}});
        } else {
            key_bar().set_hints({{"Esc", "Back"}});
        }
        return;
    }
    if (picking_) {
        if (state_ == State::Loaded && !list_->empty()) {
            key_bar().set_hints({{"5", "Upload"}, {"Enter", "Open"}, {"Esc", "Back"}});
        } else {
            key_bar().set_hints({{"Esc", "Back"}});
        }
        return;
    }
    if (state_ == State::Failed) {
        key_bar().set_hints({{"Enter", "Retry"}, {"Esc", "Back"}});
        return;
    }
    const bool loaded = state_ == State::Loaded;
    const bool any = loaded && !list_->empty();
    key_bar().set_actions({
        {'4', view::ICON_DOWNLOAD, any},
        {'5', view::ICON_UPLOAD, loaded},
        {'6', view::ICON_FOLDER_PLUS, loaded},
        {'7', view::ICON_EDIT, any},
        {'8', view::ICON_TRASH, any},
    });
}

const remote::Entry* BrowserScreen::selected_entry() const {
    if (state_ != State::Loaded || list_->empty() || list_->selected() >= entries_.size()) {
        return nullptr;
    }
    return &entries_[list_->selected()];
}

std::string BrowserScreen::selected_name() const {
    const auto* entry = selected_entry();
    return entry ? entry->name : std::string{};
}

std::vector<remote::Entry> BrowserScreen::chosen_entries() const {
    std::vector<remote::Entry> chosen;
    if (marked_.empty()) {
        if (const auto* entry = selected_entry()) {
            chosen.push_back(*entry);
        }
        return chosen;
    }
    for (const auto& entry : entries_) {
        if (marked_.count(entry.name)) {
            chosen.push_back(entry);
        }
    }
    return chosen;
}

std::string BrowserScreen::describe(const std::vector<remote::Entry>& entries) {
    if (entries.size() == 1) {
        return entries.front().name;
    }
    return std::to_string(entries.size()) + " items";
}

// Space: marks or unmarks the item under the cursor, then moves down, so a
// run of items is Space, Space, Space.
void BrowserScreen::toggle_mark() {
    const auto* entry = selected_entry();
    if (!entry) {
        return;
    }
    const std::size_t index = list_->selected();
    const bool mark = marked_.count(entry->name) == 0;
    if (mark) {
        marked_.insert(entry->name);
    } else {
        marked_.erase(entry->name);
    }
    list_->set_marked(index, mark);
    if (index + 1 < list_->count()) {
        list_->set_selected(index + 1);
    }
    update_title();
}

void BrowserScreen::mark_all() {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        marked_.insert(entries_[i].name);
        list_->set_marked(i, true);
    }
    update_title();
}

void BrowserScreen::clear_marks() {
    if (marked_.empty()) {
        return;
    }
    marked_.clear();
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        list_->set_marked(i, false);
    }
    update_title();
}

// --- Keys and navigation --------------------------------------------------------

bool BrowserScreen::handle_key(uint32_t key, platform::KeyPhase phase) {
    if (phase == platform::KeyPhase::LongPress) {
        return false;
    }
    const bool press = phase == platform::KeyPhase::Press;

    // While preparing or transferring, only Esc (cancel) does anything.
    if (busy_ != Busy::None) {
        if (key == LV_KEY_ESC && press) {
            cancel_transfer();
        }
        return true;
    }

    if (key == LV_KEY_ESC || platform::is_left(key, false)) {
        if (press) {
            if (!marked_.empty()) {
                // Back out of the selection first, like a phone's Back.
                clear_marks();
                toast().show("Selection cleared");
            } else {
                go_up();
            }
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
        case ' ':
            if (state_ == State::Loaded && !list_->empty() && !choosing_folder_) {
                platform::play_sound(platform::Sound::Select);
                toggle_mark();
            }
            return true;
        case LV_KEY_ENTER:
            if (state_ == State::Failed && !picking_) {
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
                platform::play_sound(platform::Sound::Select);
                show_actions();
            }
            return true;
        case 'r':
        case 'R':
            if (state_ != State::Loading) {
                reload_current();
            }
            return true;
        case '4':
            if (!picking_) {
                start_download();
            }
            return true;
        case '5':
            if (choosing_folder_) {
                if (state_ == State::Loaded) {
                    leave_folder_picker(true);
                }
            } else if (picking_) {
                start_upload();
            } else if (state_ == State::Loaded) {
                enter_picker();
            }
            return true;
        case '6':
            if (choosing_folder_ && state_ == State::Loaded) {
                new_local_folder();
            } else if (!picking_ && state_ == State::Loaded) {
                new_folder();
            }
            return true;
        case '7':
            if (!picking_) {
                rename_selected();
            }
            return true;
        case '8':
            if (!picking_) {
                delete_selected();
            }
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
        marked_.clear();  // marks belong to the folder they were made in
        if (picking_) {
            local_path_.push_back(entry->name);
            load_local();
        } else {
            path_.push_back(entry->name);
            load();
        }
    } else if (choosing_folder_) {
        return;  // only folders are listed
    } else if (picking_) {
        start_upload();
    } else {
        start_download();
    }
}

void BrowserScreen::go_up() {
    marked_.clear();
    if (picking_) {
        if (local_path_.empty()) {
            if (choosing_folder_) {
                leave_folder_picker(false);
            } else {
                leave_picker();
            }
            return;
        }
        const std::string left = local_path_.back();
        local_path_.pop_back();
        load_local(left);
        return;
    }
    if (path_.empty()) {
        view_model().back_to_shares();
        return;
    }
    const std::string left = path_.back();
    path_.pop_back();
    load(left);  // select the folder we came out of
}

void BrowserScreen::enter_picker() {
    remote_selection_ = selected_name();
    marked_.clear();
    picking_ = true;
    picker_root_ = view_model().upload_dir();  // the setting, or the home folder
    local_path_.clear();
    load_local();
}

void BrowserScreen::leave_picker(const std::string& select_remote) {
    picking_ = false;
    marked_.clear();
    load(select_remote.empty() ? remote_selection_ : select_remote);
}

void BrowserScreen::choose_download_folder(std::vector<remote::Entry> selection) {
    if (selection.empty()) {
        return;
    }
    folder_for_ = std::move(selection);
    saved_marks_ = marked_;
    remote_selection_ = selected_name();
    marked_.clear();
    picking_ = true;
    choosing_folder_ = true;
    // Open in the usual download folder, below the home folder (or /) so Esc
    // can climb out of it.
    const std::filesystem::path dest = std::filesystem::path(download_dir_).lexically_normal();
    const char* home_env = std::getenv("HOME");
    const std::filesystem::path home =
        std::filesystem::path(home_env && *home_env ? home_env : "/").lexically_normal();
    const auto below_home = dest.lexically_relative(home);
    const bool in_home = !below_home.empty() && *below_home.begin() != "..";
    picker_root_ = in_home ? home.string() : "/";
    local_path_.clear();
    for (const auto& part : in_home ? below_home : dest.relative_path()) {
        if (!part.empty() && part != ".") {
            local_path_.push_back(part.string());
        }
    }
    // The download folder may not exist yet: start in the nearest one that does.
    while (!local_path_.empty() && !std::filesystem::is_directory(local_dir())) {
        local_path_.pop_back();
    }
    load_local();
}

void BrowserScreen::leave_folder_picker(bool download_here) {
    const std::string dest = local_dir();
    auto selection = std::move(folder_for_);
    folder_for_.clear();
    picking_ = false;
    choosing_folder_ = false;
    marked_ = std::move(saved_marks_);
    saved_marks_.clear();
    load(remote_selection_);
    if (download_here) {
        download_to(std::move(selection), dest);
    }
}

void BrowserScreen::new_local_folder() {
    const std::string dir = local_dir();
    ask_text("New folder in " + display_path(dir), false, [this, dir](const std::string& name) {
        if (const auto problem = remote::validate_name(name, remote::Protocol::Sftp); !problem.empty()) {
            inform(problem, name);
            return;
        }
        std::error_code error;
        const auto path = std::filesystem::path(dir) / name;
        if (std::filesystem::exists(path, error)) {
            inform("There's already something with that name", name);
            return;
        }
        if (!std::filesystem::create_directory(path, error)) {
            inform("Couldn't create the folder: " + error.message(), name);
            return;
        }
        toast().show("Folder created", view::widgets::ToastTone::Success);
        local_path_.push_back(name);  // straight into it: 5 then saves there
        load_local();
    });
}

void BrowserScreen::show_actions() {
    const auto order = view_model().sort_order();
    const auto sort_item = [this, order](const char* label, model::SortOrder item_order) {
        view::widgets::MenuItem item;
        item.icon = view::ICON_SORT;
        item.label = label;
        item.state = order == item_order ? "current" : "";
        item.action = [this, item_order]() {
            const std::string keep = selected_name();
            view_model().set_sort_order(item_order);
            apply_view(keep);
        };
        return item;
    };

    std::vector<view::widgets::MenuItem> items;
    if (!picking_ && selected_entry()) {
        auto chosen = chosen_entries();
        const std::string count = marked_.empty() ? "" : std::to_string(chosen.size());
        items.push_back({view::ICON_DOWNLOAD, "Download to...", count,
                         [this, chosen]() { choose_download_folder(chosen); }});
    }
    if (selected_entry()) {
        items.push_back({view::ICON_INFO, "Details", "", [this]() { show_info(); }});
    }
    items.push_back(sort_item("Sort by name", model::SortOrder::Name));
    items.push_back(sort_item("Sort by size", model::SortOrder::Size));
    items.push_back(sort_item("Sort by date", model::SortOrder::Date));
    const bool hidden = view_model().show_hidden();
    items.push_back({hidden ? view::ICON_EYE : view::ICON_EYE_SLASH, "Show hidden files", hidden ? "on" : "off",
                     [this, hidden]() {
                         const std::string keep = selected_name();
                         view_model().set_show_hidden(!hidden);
                         apply_view(keep);
                     }});
    if (!choosing_folder_ && !entries_.empty() && marked_.size() < entries_.size()) {
        items.push_back({view::ICON_CHECKBOX_ON, "Select all", "", [this]() { mark_all(); }});
    }
    if (!marked_.empty()) {
        items.push_back({view::ICON_CHECKBOX_OFF, "Clear selection", std::to_string(marked_.size()),
                         [this]() { clear_marks(); }});
    }
    items.push_back({view::ICON_REFRESH, "Refresh", "", [this]() { reload_current(); }});
    const std::string title = choosing_folder_ ? "Save in " + display_path(local_dir())
                              : picking_       ? "Upload from " + display_path(local_dir())
                                               : location();
    show_menu(title, std::move(items));
}

void BrowserScreen::show_info() {
    const auto* entry = selected_entry();
    if (!entry) {
        return;
    }
    std::string summary_line = entry->is_dir ? "Folder" : remote::format_size(entry->size);
    const std::string modified = remote::format_time(entry->modified);
    if (!modified.empty()) {
        summary_line += "  \xC2\xB7  " + modified;  // middle dot
    }
    inform(summary_line, entry->name);
}

// --- Transfers ------------------------------------------------------------------

// Runs `job` (planning) on the worker with a "Preparing..." panel; Esc
// cancels. Calls `on_ready` on the UI thread if it succeeded.
void BrowserScreen::prepare(const std::string& name,
                            PrepareJob job,
                            std::function<void()> on_ready,
                            const std::string& title,
                            const std::string& fail_prefix) {
    busy_ = Busy::Preparing;
    transfer_title_ = title;
    progress_ = std::make_shared<remote::TransferProgress>();
    transfer_panel_->show({title, name});

    const auto params = connect_params(view_model().active_server(), view_model().active_share());
    // The job runs on the worker and must not touch `this`.
    worker().post([=, progress = progress_, alive = alive_token()](remote::RemoteFs& fs) {
        std::string error;
        bool ok = ensure_connected(fs, params, error) && job(fs, progress->cancel, error);
        if (!ok && !progress->cancel) {
            // The server may have dropped an idle connection: retry once.
            error.clear();
            ok = fs.connect(params, error) && job(fs, progress->cancel, error);
        }
        return [=]() {
            if (alive.expired()) {
                return;
            }
            transfer_panel_->hide();
            busy_ = Busy::None;
            progress_.reset();
            if (progress->cancel) {
                toast().show("Cancelled");
            } else if (!ok) {
                inform(fail_prefix + ": " + error, name);
            } else {
                on_ready();
            }
        };
    });
}

// Files already exist at the destination: one question for all of them,
// or, if Settings chose what to do, a confirmation that says so.
void BrowserScreen::ask_conflicts(std::size_t conflicts,
                                  std::size_t files,
                                  const std::string& question,
                                  const std::string& name,
                                  const std::string& verb,
                                  std::function<void(remote::ConflictPolicy)> go,
                                  std::function<void()> elsewhere) {
    const auto choice = view_model().existing_files();
    if (choice != model::ExistingFiles::Ask) {
        if (choice == model::ExistingFiles::Skip && conflicts >= files) {
            inform("Nothing to do: it's all already there (Settings: Skip)", name);
            return;
        }
        const auto policy = choice == model::ExistingFiles::KeepBoth ? remote::ConflictPolicy::KeepBoth
                            : choice == model::ExistingFiles::Skip   ? remote::ConflictPolicy::Skip
                                                                     : remote::ConflictPolicy::Replace;
        const char* what = choice == model::ExistingFiles::KeepBoth ? "keeping both"
                           : choice == model::ExistingFiles::Skip   ? "skipping"
                                                                    : "replacing";
        const std::string there =
            files == 1 ? "It's already there" : std::to_string(conflicts) + " already there";
        confirm(question + " " + there + ": " + what + ".", name, verb,
                choice == model::ExistingFiles::Replace, [go, policy]() { go(policy); },
                "", elsewhere ? "Tab: save somewhere else" : "", elsewhere);
        return;
    }
    const std::string title =
        conflicts == 1 ? std::string("Already there") : std::to_string(conflicts) + " files already exist";
    std::vector<view::widgets::MenuItem> items;
    items.push_back({view::ICON_COPY, "Keep both", "", [go]() { go(remote::ConflictPolicy::KeepBoth); }});
    items.push_back({view::ICON_REFRESH, "Replace", "", [go]() { go(remote::ConflictPolicy::Replace); }});
    if (files > conflicts) {
        items.push_back({view::ICON_SKIP, "Skip existing", "", [go]() { go(remote::ConflictPolicy::Skip); }});
    }
    if (elsewhere) {
        items.push_back({view::ICON_FOLDER, "Save somewhere else", "", elsewhere});
    }
    items.push_back({view::ICON_CANCEL, "Cancel", "", nullptr});
    show_menu(title, std::move(items));
}

// Runs a transfer on the worker with the progress panel; Esc cancels.
void BrowserScreen::run_transfer(const std::string& title,
                                 TransferJob job,
                                 std::function<void(const remote::TransferResult&)> on_done) {
    busy_ = Busy::Transferring;
    transfer_title_ = title;
    progress_ = std::make_shared<remote::TransferProgress>();
    speed_ = 0;
    speed_last_bytes_ = 0;
    speed_last_tick_ = lv_tick_get();
    transfer_panel_->show(transfer_status());
    if (!progress_timer_) {
        progress_timer_ = lv_timer_create(progress_timer_cb, 200, this);
    }
    lv_timer_resume(progress_timer_);

    const auto params = connect_params(view_model().active_server(), view_model().active_share());
    worker().post([=, progress = progress_, alive = alive_token()](remote::RemoteFs& fs) {
        remote::TransferResult result;
        std::string error;
        if (!ensure_connected(fs, params, error)) {
            result.error = error;
        } else {
            result = job(fs, *progress);
        }
        return [=]() {
            if (alive.expired()) {
                return;
            }
            lv_timer_pause(progress_timer_);
            transfer_panel_->hide();
            busy_ = Busy::None;
            progress_.reset();
            on_done(result);
        };
    });
}

void BrowserScreen::start_download() {
    download_to(chosen_entries(), download_dir_);
}

void BrowserScreen::download_to(std::vector<remote::Entry> selection, const std::string& dest) {
    if (selection.empty()) {
        return;
    }
    auto plan = std::make_shared<remote::DownloadPlan>();
    const std::string remote_dir = remote::join_path(path_);
    const std::string name = describe(selection);

    prepare(
        name,
        [=](remote::RemoteFs& fs, const std::atomic<bool>& cancel, std::string& error) {
            return remote::plan_download(fs, remote_dir, selection, dest, *plan, error, &cancel);
        },
        [this, plan, name, dest, selection]() {
            if (plan->files.empty()) {
                inform("Nothing to download: the folder is empty", name);
                return;
            }
            const uint64_t free = remote::free_space(dest);
            if (free > 0 && plan->total_bytes > free) {
                inform("Not enough space: needs " + remote::format_size(plan->total_bytes) + ", " +
                           remote::format_size(free) + " free",
                       name);
                return;
            }
            const auto go = [this, plan, dest](remote::ConflictPolicy policy) {
                run_transfer(
                    "Downloading",
                    [plan, dest, policy](remote::RemoteFs& fs, remote::TransferProgress& progress) {
                        return remote::run_download(fs, *plan, dest, policy, progress);
                    },
                    [this, dest](const remote::TransferResult& result) {
                        if (result.ok) {
                            clear_marks();  // done with this selection
                            std::string message = "Saved to " + display_path(dest);
                            if (result.skipped > 0) {
                                message += " (" + std::to_string(result.skipped) + " skipped)";
                            }
                            toast().show(message, view::widgets::ToastTone::Success, 3500);
                            platform::play_sound(platform::Sound::Notice);
                        } else if (result.cancelled) {
                            toast().show("Download cancelled");
                        } else {
                            platform::play_sound(platform::Sound::Error);
                            inform("Download failed: " + result.error, result.failed_item);
                        }
                    });
            };
            const std::string question = "Download " + summary(plan->files.size(), plan->total_bytes) + "?";
            const auto elsewhere = [this, selection]() { choose_download_folder(selection); };
            if (plan->conflicts == 0) {
                confirm(question, name, "Download", false, [go]() { go(remote::ConflictPolicy::Replace); },
                        "To " + display_path(dest), "Tab: change folder", elsewhere);
            } else {
                ask_conflicts(plan->conflicts, plan->files.size(), question, name, "Download", go, elsewhere);
            }
        });
}

void BrowserScreen::start_upload() {
    const std::vector<remote::Entry> selection = chosen_entries();
    if (selection.empty() || !picking_) {
        return;
    }
    auto plan = std::make_shared<remote::UploadPlan>();
    auto server_free = std::make_shared<uint64_t>(0);
    const std::string local = local_dir();
    const std::string remote_dir = remote::join_path(path_);
    const std::string name = describe(selection);
    const std::string destination = location();

    prepare(
        name,
        [=](remote::RemoteFs& fs, const std::atomic<bool>& cancel, std::string& error) {
            if (!remote::plan_upload(fs, local, selection, remote_dir, *plan, error, &cancel)) {
                return false;
            }
            *server_free = fs.free_space(remote_dir);
            return true;
        },
        [this, plan, server_free, name, remote_dir, destination]() {
            if (plan->files.empty()) {
                inform("Nothing to upload: the folder is empty", name);
                return;
            }
            if (*server_free > 0 && plan->total_bytes > *server_free) {
                inform("Not enough space on the server: needs " + remote::format_size(plan->total_bytes) + ", " +
                           remote::format_size(*server_free) + " free",
                       name);
                return;
            }
            const auto go = [this, plan, remote_dir, destination, name](remote::ConflictPolicy policy) {
                run_transfer(
                    "Uploading",
                    [plan, remote_dir, policy](remote::RemoteFs& fs, remote::TransferProgress& progress) {
                        return remote::run_upload(fs, *plan, remote_dir, policy, progress);
                    },
                    [this, destination, name](const remote::TransferResult& result) {
                        if (result.ok) {
                            std::string message = "Uploaded to " + destination;
                            if (result.skipped > 0) {
                                message += " (" + std::to_string(result.skipped) + " skipped)";
                            }
                            toast().show(message, view::widgets::ToastTone::Success, 3500);
                            platform::play_sound(platform::Sound::Notice);
                            leave_picker(name);  // back to the share, on the new item
                        } else if (result.cancelled) {
                            toast().show("Upload cancelled");
                        } else {
                            platform::play_sound(platform::Sound::Error);
                            inform("Upload failed: " + result.error, result.failed_item);
                        }
                    });
            };
            const std::string question =
                "Upload " + summary(plan->files.size(), plan->total_bytes) + " to " + destination + "?";
            if (plan->conflicts == 0) {
                confirm(question, name, "Upload", false, [go]() { go(remote::ConflictPolicy::Replace); });
            } else {
                ask_conflicts(plan->conflicts, plan->files.size(), question, name, "Upload", go);
            }
        });
}

// --- File management --------------------------------------------------------------

void BrowserScreen::new_folder() {
    const std::string dir = remote::join_path(path_);
    ask_text("New folder in " + location(), false,
             [this, dir](const std::string& name) {
                 if (const auto problem = remote::validate_name(name, protocol()); !problem.empty()) {
                     inform(problem, name);
                     return;
                 }
                 prepare(
                     name,
                     [dir, name](remote::RemoteFs& fs, const std::atomic<bool>&, std::string& error) {
                         return remote::create_folder(fs, dir, name, error);
                     },
                     [this, name]() {
                         toast().show("Folder created", view::widgets::ToastTone::Success);
                         load(name);
                     },
                     "Creating folder...", "Couldn't create the folder");
             });
}

void BrowserScreen::rename_selected() {
    const auto* entry = selected_entry();
    if (!entry) {
        return;
    }
    const std::string dir = remote::join_path(path_);
    const std::string old_name = entry->name;
    ask_text(
        std::string("Rename ") + (entry->is_dir ? "folder" : "file"), false,
        [this, dir, old_name](const std::string& new_name) {
            if (new_name == old_name) {
                return;
            }
            if (const auto problem = remote::validate_name(new_name, protocol()); !problem.empty()) {
                inform(problem, new_name);
                return;
            }
            prepare(
                old_name,
                [dir, old_name, new_name](remote::RemoteFs& fs, const std::atomic<bool>&, std::string& error) {
                    return remote::rename_item(fs, dir, old_name, new_name, error);
                },
                [this, new_name]() { load(new_name); },
                "Renaming...", "Couldn't rename");
        },
        old_name);
}

void BrowserScreen::delete_selected() {
    if (!marked_.empty()) {
        delete_marked();
        return;
    }
    const auto* entry = selected_entry();
    if (!entry) {
        return;
    }
    const std::string dir = remote::join_path(path_);
    const std::string path = dir.empty() ? entry->name : dir + "/" + entry->name;
    const std::string name = entry->name;
    const bool is_dir = entry->is_dir;

    // After deleting, keep the cursor where it was: on the next item, or the
    // previous one if this was the last.
    std::string neighbour;
    const std::size_t index = list_->selected();
    if (index + 1 < entries_.size()) {
        neighbour = entries_[index + 1].name;
    } else if (index > 0) {
        neighbour = entries_[index - 1].name;
    }

    confirm(is_dir ? "Delete this folder and everything in it?" : "Delete this file from the server?", name,
            "Delete", true, [this, path, name, is_dir, neighbour]() {
                prepare(
                    name,
                    [path, is_dir](remote::RemoteFs& fs, const std::atomic<bool>& cancel, std::string& error) {
                        const auto result = remote::delete_tree(fs, path, is_dir, &cancel);
                        if (!result.ok && !result.cancelled) {
                            error = result.error;
                            if (result.failed_item != path) {
                                error += " (" + result.failed_item + ")";
                            }
                        }
                        return result.ok;
                    },
                    [this, neighbour]() {
                        toast().show("Deleted");
                        load(neighbour);
                    },
                    "Deleting...", "Couldn't delete");
            });
}

// Deletes the marked items after one question; stops at the first failure.
void BrowserScreen::delete_marked() {
    const std::vector<remote::Entry> items = chosen_entries();
    if (items.empty()) {
        return;
    }
    const std::string dir = remote::join_path(path_);
    const bool any_folder =
        std::any_of(items.begin(), items.end(), [](const remote::Entry& entry) { return entry.is_dir; });

    // Afterwards, the cursor goes to the nearest item that wasn't marked.
    std::string neighbour;
    const std::size_t index = list_->selected();
    for (std::size_t i = index; i < entries_.size() && neighbour.empty(); ++i) {
        if (!marked_.count(entries_[i].name)) neighbour = entries_[i].name;
    }
    for (std::size_t i = index; i-- > 0 && neighbour.empty();) {
        if (!marked_.count(entries_[i].name)) neighbour = entries_[i].name;
    }

    const std::string count = std::to_string(items.size()) + " items";
    confirm(any_folder ? "Delete " + count + "? Folders go with everything in them." : "Delete " + count +
                                                                                       " from the server?",
            describe_list(items), "Delete", true, [this, dir, items, count, neighbour]() {
                prepare(
                    count,
                    [dir, items](remote::RemoteFs& fs, const std::atomic<bool>& cancel, std::string& error) {
                        const auto result = remote::delete_items(fs, dir, items, &cancel);
                        if (!result.ok && !result.cancelled) {
                            error = result.error + " (" + result.failed_item + ")";
                        }
                        return result.ok;
                    },
                    [this, count, neighbour]() {
                        marked_.clear();
                        toast().show("Deleted " + count);
                        load(neighbour);
                    },
                    "Deleting...", "Couldn't delete");
            });
}

// "a.jpg, b.jpg and 3 more" for the delete question.
std::string BrowserScreen::describe_list(const std::vector<remote::Entry>& entries) {
    std::string text;
    const std::size_t shown = std::min<std::size_t>(entries.size(), 2);
    for (std::size_t i = 0; i < shown; ++i) {
        text += (i > 0 ? ", " : "") + entries[i].name;
    }
    if (entries.size() > shown) {
        text += " and " + std::to_string(entries.size() - shown) + " more";
    }
    return text;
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
    status.title = transfer_title_;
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
    if (!progress_) {
        return;
    }
    if (busy_ == Busy::Transferring) {
        // Speed over roughly the last second, smoothed so it doesn't jump around.
        const uint32_t elapsed = lv_tick_elaps(speed_last_tick_);
        if (elapsed >= 1000) {
            const uint64_t bytes = progress_->bytes_done;
            const double instant = static_cast<double>(bytes - speed_last_bytes_) * 1000.0 / elapsed;
            speed_ = speed_ > 0 ? speed_ * 0.5 + instant * 0.5 : instant;
            speed_last_bytes_ = bytes;
            speed_last_tick_ = lv_tick_get();
        }
    }
    transfer_panel_->update(transfer_status());
}

void BrowserScreen::progress_timer_cb(lv_timer_t* timer) {
    static_cast<BrowserScreen*>(lv_timer_get_user_data(timer))->update_transfer_panel();
}

view::widgets::HelpContent BrowserScreen::help() const {
    if (choosing_folder_) {
        return {"Choose where to save",
                {
                    {"F / X", "Move up / down"},
                    {"Enter / C", "Open folder"},
                    {"5", "Save the download here"},
                    {"6", "New folder here"},
                    {"Esc / Z", "Up a folder; at the top, cancel"},
                    {"Tab", "Sort, hidden files"},
                    {"R", "Refresh"},
                }};
    }
    if (picking_) {
        return {"Choose what to upload",
                {
                    {"F / X", "Move up / down"},
                    {"Enter / C", "Open folder (file: upload)"},
                    {"5", "Upload file or folder"},
                    {"Space", "Mark several to upload"},
                    {"Esc / Z", "Clear marks, up a folder"},
                    {"Tab", "Sort, hidden, select all"},
                    {"R", "Refresh"},
                }};
    }
    return {"Browsing",
            {
                {"Enter / C", "Open folder / download file"},
                {"4 / 5", "Download / upload here"},
                {"6 / 7 / 8", "New folder / rename / delete"},
                {"Space", "Mark several (for 4 and 8)"},
                {"Esc / Z", "Clear marks, up a folder"},
                {"Tab", "Download to..., sort, more"},
                {"R", "Refresh"},
            }};
}

} // namespace screen
