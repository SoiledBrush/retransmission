// SPDX-License-Identifier: MIT
#include "Destinations.h"
#if GTKMM_CHECK_VERSION(4, 0, 0)
#include "PathButton.h"

#include <libtransmission-app/prefs.h>
#include <libtransmission-app/session-source.h>
#include <libtransmission-app/torrent-list.h>

#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/dropdown.h>
#include <gtkmm/entry.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>

#include <glibmm/base64.h>
#include <glibmm/i18n.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include <fmt/format.h>

#include <algorithm>
#include <set>

using Session = tr::app::Session;
namespace
{
constexpr size_t HistoryLimit = 20;
std::string folder_name(std::string const& path)
{
    auto const end = path.find_last_not_of("/\\");
    if (end == std::string::npos) {
        return path;
    }
    auto const start = path.find_last_of("/\\", end) + 1;
    return path.substr(start, end + 1 - start);
}
} // namespace
Destinations::Destinations(Session& core, tr::app::Prefs const& prefs)
    : core_(core)
    , prefs_(prefs)
    , filename_(Glib::build_filename(core.config_dir(), "destinations.ini"))
{
    if (g_file_test(filename_.c_str(), G_FILE_TEST_EXISTS)) {
        try {
            file_->load_from_file(filename_);
        } catch (Glib::Error const& e) {
            g_warning("Cannot load destinations: %s", std::string{ e.what() }.c_str());
        }
    }
    load();
    source_ = core.source_changed.connect_scoped([this] { load(); });
    used_ = core.destination_used.connect_scoped(&Destinations::used, this);
}

void Destinations::load()
{
    auto const s = tr::app::SessionSource::from_prefs(prefs_).normalized();
    group_ = s.remote ?
        Glib::Base64::encode(fmt::format("{}://[{}]:{}{}", s.https ? "https" : "http", s.host, s.port, s.url_base_path)) :
        "embedded";
    favorites_.clear();
    recent_.clear();
    last_.clear();
    associations_.clear();
    mode_ = Default::Last;
    automatic_ = false;
    if (!file_->has_group(group_)) {
        return;
    }
    try {
        auto read = [this](char const* key, Paths& paths) {
            for (auto const& path : file_->get_string_list(group_, key)) {
                if (!path.empty()) {
                    paths.push_back(path.raw());
                }
            }
        };
        read("favorites", favorites_);
        read("recent", recent_);
        last_ = file_->get_string(group_, "last").raw();
        mode_ = static_cast<Default>(std::clamp(file_->get_integer(group_, "default"), 0, 2));
        automatic_ = file_->get_boolean(group_, "suggest-labels");
        auto const pairs = file_->get_string_list(group_, "associations");
        for (size_t i = 1; i < pairs.size(); i += 2) {
            associations_[pairs[i - 1].raw()] = pairs[i].raw();
        }
    } catch (Glib::Error const& e) {
        g_warning("Cannot read destinations: %s", std::string{ e.what() }.c_str());
    }
}

void Destinations::save()
{
    try {
        file_->set_string_list(group_, "favorites", std::vector<Glib::ustring>(favorites_.begin(), favorites_.end()));
        file_->set_string_list(group_, "recent", std::vector<Glib::ustring>(recent_.begin(), recent_.end()));
        file_->set_string(group_, "last", last_);
        file_->set_integer(group_, "default", static_cast<int>(mode_));
        file_->set_boolean(group_, "suggest-labels", automatic_);
        std::vector<Glib::ustring> pairs;
        for (auto const& [path, labels] : associations_) {
            pairs.emplace_back(path);
            pairs.emplace_back(labels);
        }
        file_->set_string_list(group_, "associations", pairs);
        file_->save_to_file(filename_);
    } catch (Glib::Error const& e) {
        g_warning("Cannot save destinations: %s", std::string{ e.what() }.c_str());
    }
}

void Destinations::used(std::string const& path, Session::DestinationUse use)
{
    if (path.empty()) {
        return;
    }
    std::erase(recent_, path);
    recent_.insert(recent_.begin(), path);
    if (recent_.size() > HistoryLimit) {
        recent_.resize(HistoryLimit);
    }
    if (use == Session::DestinationUse::Add) {
        last_ = path;
    }
    save();
}

std::string Destinations::initial(std::string const& sidebar) const
{
    if (mode_ == Default::Sidebar && !sidebar.empty()) {
        return sidebar;
    }
    if (mode_ == Default::Last && !last_.empty()) {
        return last_;
    }
    return prefs_.get<std::string>(TR_KEY_download_dir);
}

bool Destinations::favorite(std::string const& path) const
{
    return std::ranges::find(favorites_, path) != favorites_.end();
}

void Destinations::toggle(std::string const& path)
{
    if (path.empty()) {
        return;
    }
    if (!std::erase(favorites_, path)) {
        favorites_.push_back(path);
    }
    save();
}

std::string Destinations::suggestion(std::string const& path) const
{
    if (!automatic_ || path.empty()) {
        return {};
    }
    if (auto it = associations_.find(path); it != associations_.end()) {
        return it->second;
    }
    auto const name = folder_name(path);
    return name.find_first_of(",/\\") == std::string::npos ? name : std::string{};
}

void Destinations::remember_labels(std::string const& path, std::string const& labels)
{
    if (path.empty()) {
        return;
    }
    if (labels == folder_name(path)) {
        associations_.erase(path);
    } else {
        associations_[path] = labels;
    }
    save();
}

namespace
{
class DirectoryList final : public Gtk::Box
{
public:
    DirectoryList(Destinations& store, Gtk::Popover& popup, PathButton& field)
        : Gtk::Box(Gtk::Orientation::VERTICAL, 6)
        , store_(store)
        , popup_(popup)
        , field_(field)
    {
        search_.set_placeholder_text(_("Search directories…"));
        search_.set_icon_from_icon_name("system-search-symbolic");
        append(search_);
        scroll_.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
        scroll_.set_size_request(-1, 260);
        scroll_.set_child(list_);
        append(scroll_);
        list_.set_selection_mode(Gtk::SelectionMode::SINGLE);
        list_.signal_row_activated().connect([this](Gtk::ListBoxRow* row) { choose(row); });
        search_.signal_changed().connect([this] { render(); });
        search_.signal_activate().connect([this] { choose(list_.get_selected_row()); });
        auto keys = Gtk::EventControllerKey::create();
        keys->signal_key_pressed().connect(
            [this](guint key, guint, Gdk::ModifierType) {
                if (key != GDK_KEY_Down && key != GDK_KEY_Up) {
                    return false;
                }
                auto* row = list_.get_selected_row();
                int const delta = key == GDK_KEY_Down ? 1 : -1;
                for (int i = row ? row->get_index() + delta : 0; i >= 0; i += delta) {
                    auto* next = list_.get_row_at_index(i);
                    if (!next) {
                        break;
                    }
                    if (next->get_selectable()) {
                        list_.select_row(*next);
                        next->grab_focus();
                        break;
                    }
                }
                return true;
            },
            false);
        search_.add_controller(keys);
    }
    void add(char const* group, std::string const& path)
    {
        if (path.empty() || !seen_.insert(path).second) {
            return;
        }
        items_.push_back({ group, path, Glib::ustring{ path }.casefold() });
    }
    void focus_search()
    {
        search_.grab_focus();
    }
    void render()
    {
        pending_.disconnect();
        while (auto* row = list_.get_row_at_index(0)) {
            list_.remove(*row);
        }
        rows_.clear();
        query_ = search_.get_text().casefold();
        previous_ = {};
        cursor_ = 0;
        if (append_batch()) {
            pending_ = Glib::signal_idle().connect(sigc::mem_fun(*this, &DirectoryList::append_batch));
        }
    }

private:
    // Yield between batches so typing can narrow a long list before every row is built.
    bool append_batch()
    {
        auto const limit = rows_.size() + 32;
        for (; cursor_ < items_.size(); ++cursor_) {
            if (rows_.size() >= limit) {
                return true;
            }
            auto const& item = items_[cursor_];
            if (item.folded.find(query_) == Glib::ustring::npos) {
                continue;
            }
            if (previous_ != item.group) {
                previous_ = item.group;
                auto* heading = Gtk::make_managed<Gtk::Label>(item.group);
                heading->set_xalign(0);
                heading->add_css_class("heading");
                heading->set_margin_top(5);
                list_.append(*heading);
                auto* row = list_.get_row_at_index(static_cast<int>(rows_.size()));
                row->set_selectable(false);
                row->set_activatable(false);
                row->set_focusable(false);
                rows_.push_back({});
            }
            auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
            auto* star = Gtk::make_managed<Gtk::Button>();
            star->set_has_frame(false);
            auto update = [this, star, path = item.path] {
                bool const pinned = store_.favorite(path);
                star->set_icon_name(pinned ? "starred-symbolic" : "non-starred-symbolic");
                star->set_tooltip_text(pinned ? _("Remove from favorites") : _("Add to favorites"));
            };
            update();
            star->signal_clicked().connect([this, path = item.path, update] {
                store_.toggle(path);
                update();
            });
            box->append(*star);
            auto* label = Gtk::make_managed<Gtk::Label>(item.path);
            label->set_xalign(0);
            label->set_hexpand(true);
            label->set_ellipsize(Pango::EllipsizeMode::START);
            label->set_tooltip_text(item.path);
            box->append(*label);
            list_.append(*box);
            if (rows_.size() == 1) {
                list_.select_row(*list_.get_row_at_index(1));
            }
            rows_.push_back(item.path);
        }
        if (rows_.empty()) {
            list_.append(*Gtk::make_managed<Gtk::Label>(_("No matching directories")));
            list_.get_row_at_index(0)->set_sensitive(false);
        }
        return false;
    }

    void choose(Gtk::ListBoxRow* row)
    {
        if (!row || rows_.empty()) {
            return;
        }
        auto const path = rows_.at(row->get_index());
        if (!path.empty()) {
            field_.set_filename(path);
            popup_.popdown();
        }
    }
    struct Item {
        char const* group;
        std::string path;
        Glib::ustring folded;
    };
    Destinations& store_;
    Gtk::Popover& popup_;
    PathButton& field_;
    Gtk::Entry search_;
    Gtk::ScrolledWindow scroll_;
    Gtk::ListBox list_;
    std::set<std::string> seen_;
    std::vector<Item> items_;
    Destinations::Paths rows_;
    sigc::connection pending_;
    Glib::ustring query_;
    std::string_view previous_;
    size_t cursor_ = 0;
};
} // namespace

void Destinations::popup(Gtk::Popover& popover, PathButton& field, Paths const& reported, bool adding)
{
    auto* menu = Gtk::make_managed<DirectoryList>(*this, popover, field);
    for (auto const& path : favorites_) {
        menu->add(_("Favorites"), path);
    }
    for (auto const& path : recent_) {
        menu->add(_("Recent"), path);
    }
    auto dirs = std::set<std::string>(reported.begin(), reported.end());
    dirs.insert(field.get_filename());
    dirs.insert(prefs_.get<std::string>(TR_KEY_download_dir));
    for (auto const& tor : core_.torrents().torrents()) {
        dirs.emplace(tor.download_dir().sv());
    }
    for (auto const& path : dirs) {
        menu->add(_("All directories"), path);
    }
    menu->render();
    if (adding) {
        menu->append(*Gtk::make_managed<Gtk::Separator>());
        auto* line = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        line->append(*Gtk::make_managed<Gtk::Label>(_("New torrents")));
        auto* mode = Gtk::make_managed<Gtk::DropDown>(
            std::vector<Glib::ustring>{ _("Last used directory"), _("Server default"), _("Sidebar directory") });
        mode->set_hexpand(true);
        mode->set_selected(static_cast<guint>(mode_));
        mode->property_selected().signal_changed().connect([this, mode] {
            mode_ = static_cast<Default>(mode->get_selected());
            save();
        });
        line->append(*mode);
        menu->append(*line);
        auto* automatic = Gtk::make_managed<Gtk::CheckButton>(_("Suggest labels from directory names"));
        automatic->set_active(automatic_);
        automatic->signal_toggled().connect([this, automatic] {
            automatic_ = automatic->get_active();
            save();
            preferences_changed.emit();
        });
        menu->append(*automatic);
    }
    popover.set_child(*menu);
    // Keep the button as the popover parent, but center the list on the entire path control.
    auto& button = *popover.get_parent();
    double x = 0;
    double y = 0;
    if (field.translate_coordinates(button, field.get_width() / 2.0, 0, x, y)) {
        popover.set_offset(static_cast<int>(x - button.get_width() / 2.0), 0);
    }
    popover.set_has_arrow(false);
    popover.popup();
    // GTK reports zero for a hidden popover. Subtract theme padding before the first frame.
    int minimum, natural, baseline, natural_baseline;
    popover.measure(Gtk::Orientation::HORIZONTAL, -1, minimum, natural, baseline, natural_baseline);
    int child_minimum;
    menu->measure(Gtk::Orientation::HORIZONTAL, -1, child_minimum, natural, baseline, natural_baseline);
    menu->set_size_request(field.get_width() - (minimum - child_minimum), -1);
    menu->focus_search();
}
#endif
