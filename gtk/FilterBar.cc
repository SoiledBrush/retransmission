// This file Copyright © Mnemosaic LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosaic LLC.
// License text can be found in the licenses/ folder.

#include "FilterBar.h"

#include "FilterListModel.hh"
#include "Prefs.h"
#include "TorrentFilter.h"
#include "TorrentListModel.h"
#include "Utils.h"

#include <libtransmission-app/session.h>
#include <libtransmission-app/torrent-list.h>

#include <gtkmm/checkbutton.h>
#include <gtkmm/entry.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/listboxrow.h>
#include <gtkmm/paned.h>

#include <glibmm/i18n.h>
#include <glibmm/keyfile.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <utility>

using tr::app::Prefs;
using tr::app::ShowMode;

namespace
{
struct Choice {
    std::string key;
    std::string title;
    char const* icon;
    size_t count;
};

struct Section {
    explicit Section(char const* name)
        : key(name)
    {
    }
    char const* key;
    Gtk::CheckButton* toggle = nullptr;
    Gtk::ListBox* list = nullptr;
    std::string selected;
    std::vector<std::string> keys;
    std::vector<Gtk::Label*> counts;
};

void append_widget(Gtk::Box& parent, Gtk::Widget& child)
{
#if GTKMM_CHECK_VERSION(4, 0, 0)
    parent.append(child);
#else
    parent.pack_start(child, child.get_hexpand(), true, 0);
#endif
    child.show();
}

void add_row(Section& section, Choice const& item)
{
    auto* box = Gtk::make_managed<Gtk::Box>(TR_GTK_ORIENTATION(HORIZONTAL), 7);
    auto* icon = Gtk::make_managed<Gtk::Image>();
#if GTKMM_CHECK_VERSION(4, 0, 0)
    icon->set_from_icon_name(item.icon);
#else
    icon->set_from_icon_name(item.icon, Gtk::ICON_SIZE_MENU);
#endif
    auto* label = Gtk::make_managed<Gtk::Label>(item.title);
    label->set_hexpand(true);
    label->set_xalign(0.F);
    label->set_ellipsize(item.title.starts_with('/') ? TR_PANGO_ELLIPSIZE_MODE(START) : TR_PANGO_ELLIPSIZE_MODE(END));
    box->set_tooltip_text(item.title);
    auto* count = Gtk::make_managed<Gtk::Label>();
    append_widget(*box, *icon);
    append_widget(*box, *label);
    append_widget(*box, *count);
    box->show();
    section.list->insert(*box, -1);
    section.keys.push_back(item.key);
    section.counts.push_back(count);
}

// Keep existing rows, focus and scroll position during ordinary count changes.
void display(Section& section, std::vector<Choice> const& choices)
{
    if (!std::ranges::equal(section.keys, choices, {}, std::identity{}, &Choice::key)) {
        while (auto* row = section.list->get_row_at_index(0)) {
            section.list->remove(*row);
        }
        section.keys.clear();
        section.counts.clear();
        for (auto const& item : choices) {
            add_row(section, item);
        }
    }
    for (size_t i = 0; i < choices.size(); ++i) {
        auto const& item = choices[i];
        gtr_label_set_text(*section.counts[i], fmt::format("({:L})", item.count));
        if (item.key == section.selected) {
            auto* row = section.list->get_row_at_index(static_cast<int>(i));
            if (row != section.list->get_selected_row()) {
                section.list->select_row(*row);
            }
        }
    }
}

using Counts = std::map<std::string, size_t>;
void display_group(Section& section, Counts counts, size_t total, char const* icon, size_t unlabeled = 0)
{
    auto choices = std::vector<Choice>{ { {}, _("All"), "folder-symbolic", total } };
    if (unlabeled || section.selected == "-") {
        choices.push_back({ "-", _("Unlabeled"), "rt-tag-symbolic", unlabeled });
    }
    // The saved choice can arrive late in a remote session's first update.
    if (section.selected.starts_with('=')) {
        counts.try_emplace(section.selected.substr(1), 0);
    }
    for (auto const& [name, count] : counts) {
        choices.push_back({ "=" + name, name, icon, count });
    }
    display(section, choices);
}

std::string value(Section const& section)
{
    return section.selected.starts_with('=') ? section.selected.substr(1) : std::string{};
}

auto settings()
{
#if GTKMM_CHECK_VERSION(4, 0, 0)
    return Glib::KeyFile::create();
#else
    return std::make_unique<Glib::KeyFile>();
#endif
}
} // namespace

class FilterBar::Impl : public sigc::trackable
{
public:
    Impl(FilterBar& widget, TorrentListModel& model, Prefs& prefs, tr::app::Session& core, Gtk::Paned& panes);
    ~Impl()
    {
        idle_.disconnect();
    }
    void clear();
    std::string selected_directory() const
    {
        return value(directories_);
    }
    Glib::RefPtr<FilterBar::Model> get_filter_model() const
    {
        return filtered_;
    }
    auto& signal_visible_count_changed()
    {
        return visible_;
    }

private:
    template<typename T>
    T* get_template_child(char const* name) const;
    void add_section(Gtk::Box& box, Section& section, char const* title, bool expanded);
    void apply();
    void refresh(bool all, Torrent::Fields fields);
    void schedule(bool all, Torrent::Fields fields = {});
    void save() const;
    FilterBar& widget_;
    TorrentListModel& model_;
    Prefs& prefs_;
    Gtk::Paned& panes_;
    std::string path_;
    Gtk::Entry* entry_;
    Section status_{ "status" };
    Section labels_{ "labels" };
    Section directories_{ "directories" };
    Section trackers_{ "trackers" };
    std::array<Section*, 4> sections_{ &status_, &labels_, &directories_, &trackers_ };
    Glib::RefPtr<TorrentFilter> filter_ = TorrentFilter::create(prefs_);
    Glib::RefPtr<FilterListModel<Torrent>> filtered_;
    sigc::signal<void(guint)> visible_;
    sigc::connection idle_;
    sigslot::scoped_connection save_tag_;
    Torrent::Fields pending_;
    bool all_ = false;
    bool refreshing_ = false;
};

void FilterBar::Impl::add_section(Gtk::Box& box, Section& section, char const* title, bool expanded)
{
    section.toggle = Gtk::make_managed<Gtk::CheckButton>(title);
    section.list = Gtk::make_managed<Gtk::ListBox>();
    section.list->set_selection_mode(TR_GTK_SELECTION_MODE(SINGLE));
    append_widget(box, *section.toggle);
    append_widget(box, *section.list);
    section.toggle->set_active(expanded);
    section.list->set_visible(expanded);
    section.toggle->signal_toggled().connect([&section] { section.list->set_visible(section.toggle->get_active()); });
    section.list->signal_row_selected().connect(
        sigc::track_object(
            [this, &section](Gtk::ListBoxRow* row) {
                if (refreshing_ || row == nullptr) {
                    return;
                }
                section.selected = section.keys.at(row->get_index());
                apply();
            },
            *this));
}

void FilterBar::Impl::apply()
{
    auto const mode = std::ranges::find(status_.keys, status_.selected);
    if (mode != status_.keys.end()) {
        prefs_.set(TR_KEY_show_mode, tr::app::ShowModes[mode - status_.keys.begin()]);
    }
    prefs_.set(TR_KEY_filter_trackers, value(trackers_));
    prefs_.set(TR_KEY_filter_text, entry_->get_text().raw());
    filter_->set_location_and_label(
        value(directories_),
        labels_.selected.empty() ? std::nullopt : std::optional{ value(labels_) });
}

void FilterBar::Impl::clear()
{
    for (auto* section : sections_) {
        section->selected.clear();
    }
    entry_->set_text({});
    apply();
    refresh(true, {});
}

void FilterBar::Impl::refresh(bool all, Torrent::Fields fields)
{
    refreshing_ = true;
    auto const& torrents = model_.torrents();
    auto const total = std::size(torrents);
    using Row = tr::app::Torrent;
    if (all || (fields & tr::app::show_mode_fields()).any()) {
        auto const counts = tr::app::count_torrents_per_mode(torrents);
        auto const titles = std::array{ _("All"),    _("Active"),   _("Downloading"), _("Seeding"),
                                        _("Paused"), _("Finished"), _("Checking"),    _("Errored") };
        static constexpr auto Icons = std::array{
            "folder-symbolic",       "media-playback-start-symbolic", "go-down-symbolic",
            "go-up-symbolic",        "media-playback-pause-symbolic", "rt-finished-symbolic",
            "view-refresh-symbolic", "dialog-error-symbolic"
        };
        auto choices = std::vector<Choice>{};
        for (auto mode : tr::app::ShowModes) {
            auto const i = static_cast<size_t>(mode);
            choices.push_back(
                { i == 0 ? std::string{} : std::to_string(i), titles[i], Icons[i], static_cast<size_t>(counts[i]) });
        }
        display(status_, choices);
    }
    if (all || (fields & Row::fields<TR_KEY_labels>()).any()) {
        Counts labels;
        size_t unlabeled = 0;
        for (auto const& tor : torrents.torrents()) {
            if (tor.labels().empty()) {
                ++unlabeled;
            }
            for (auto const& label : tor.labels()) {
                ++labels[std::string{ label.sv() }];
            }
        }
        display_group(labels_, std::move(labels), total, "rt-tag-symbolic", unlabeled);
    }
    if (all || (fields & Row::fields<TR_KEY_download_dir>()).any()) {
        Counts dirs;
        for (auto const& tor : torrents.torrents()) {
            if (!tor.download_dir().empty()) {
                ++dirs[std::string{ tor.download_dir().sv() }];
            }
        }
        display_group(directories_, std::move(dirs), total, "folder-symbolic");
    }
    if (all || (fields & Row::fields<TR_KEY_trackers>()).any()) {
        Counts sites;
        for (auto const& [site, count] : tr::app::count_torrents_per_sitename(torrents)) {
            sites.emplace(site.sv(), count);
        }
        display_group(trackers_, std::move(sites), total, "network-server-symbolic");
    }
    refreshing_ = false;
}

void FilterBar::Impl::schedule(bool all, Torrent::Fields fields)
{
    all_ |= all;
    pending_ |= fields;
    if (!idle_.connected()) {
        idle_ = Glib::signal_idle().connect([this] {
            auto const changes = std::exchange(pending_, {});
            refresh(std::exchange(all_, false), changes);
            filter_->update(changes);
            visible_.emit(filtered_->get_n_items());
            return pending_.any() || all_;
        });
    }
}

void FilterBar::Impl::save() const
{
    auto const file = settings();
    file->set_integer("sidebar", "width", panes_.get_position());
    file->set_string("sidebar", "search", entry_->get_text());
    for (auto const* section : sections_) {
        file->set_boolean(section->key, "expanded", section->toggle->get_active());
        file->set_string(section->key, "selected", section->selected);
    }
    try {
        file->save_to_file(path_);
    } catch (Glib::Error const& error) {
        g_warning("Cannot save sidebar: %s", std::string{ error.what() }.c_str());
    }
}

FilterBar::Impl::Impl(FilterBar& widget, TorrentListModel& model, Prefs& prefs, tr::app::Session& core, Gtk::Paned& panes)
    : widget_(widget)
    , model_(model)
    , prefs_(prefs)
    , panes_(panes)
    , path_(Glib::build_filename(core.config_dir(), "torrent-sidebar.ini"))
    , entry_(get_template_child<Gtk::Entry>("text_entry"))
{
    auto* box = get_template_child<Gtk::Box>("sections");
    add_section(*box, status_, _("STATUS"), true);
    add_section(*box, labels_, _("LABELS"), true);
    add_section(*box, directories_, _("DIRECTORIES"), false);
    add_section(*box, trackers_, _("TRACKERS"), false);
    auto const mode = prefs_.get<ShowMode>(TR_KEY_show_mode);
    if (mode != ShowMode::ShowAll) {
        status_.selected = std::to_string(static_cast<int>(mode));
    }
    if (auto const site = prefs_.get<std::string>(TR_KEY_filter_trackers); !site.empty()) {
        trackers_.selected = "=" + site;
        trackers_.toggle->set_active(true);
    }
    if (g_file_test(path_.c_str(), G_FILE_TEST_EXISTS)) {
        try {
            auto const file = settings();
            file->load_from_file(path_);
            panes_.set_position(std::max(155, file->get_integer("sidebar", "width")));
            entry_->set_text(file->get_string("sidebar", "search"));
            for (auto* section : sections_) {
                section->selected = file->get_string(section->key, "selected").raw();
                section->toggle->set_active(file->get_boolean(section->key, "expanded"));
            }
        } catch (Glib::Error const& error) {
            g_warning("Cannot read sidebar: %s", std::string{ error.what() }.c_str());
        }
    }
    refresh(true, {});
    apply();
    filtered_ = FilterListModel<Torrent>::create(model_.get_sorted_model(), filter_);
    save_tag_ = core.stopping.connect_scoped([this] { save(); });
    model_.get_model()->signal_items_changed().connect(
        sigc::track_object([this](guint, guint, guint) { schedule(true); }, *this));
    model_.signal_torrents_changed().connect(
        sigc::track_object([this](Torrent::Fields const& fields) { schedule(false, fields); }, *this));
    filter_->signal_changed().connect(sigc::track_object([this](auto) { schedule(false); }, *this));
    entry_->signal_icon_release().connect([this](auto icon, auto&&...) {
        if (static_cast<int>(icon) == 1) {
            entry_->set_text({});
        }
    });
    entry_->signal_changed().connect([this] { prefs_.set(TR_KEY_filter_text, entry_->get_text().raw()); });
    schedule(false);
}

FilterBarExtraInit::FilterBarExtraInit()
    : ExtraClassInit(&FilterBarExtraInit::class_init, nullptr, &FilterBarExtraInit::instance_init)
{
}

void FilterBarExtraInit::class_init(void* klass, void* /*user_data*/)
{
    auto* const widget_klass = GTK_WIDGET_CLASS(klass);

    gtk_widget_class_set_template_from_resource(widget_klass, gtr_get_full_resource_path("FilterBar.ui").c_str());

    gtk_widget_class_bind_template_child_full(widget_klass, "sections", FALSE, 0);
    gtk_widget_class_bind_template_child_full(widget_klass, "text_entry", FALSE, 0);
}

void FilterBarExtraInit::instance_init(GTypeInstance* instance, void* /*klass*/)
{
    gtk_widget_init_template(GTK_WIDGET(instance));
}

FilterBar::FilterBar()
    : Glib::ObjectBase(typeid(FilterBar))
{
}

FilterBar::FilterBar(
    BaseObjectType* cast_item,
    Glib::RefPtr<Gtk::Builder> const& builder,
    TorrentListModel& model,
    Prefs& prefs,
    tr::app::Session& core)
    : Glib::ObjectBase(typeid(FilterBar))
    , Gtk::Box(cast_item)
    , impl_(std::make_unique<Impl>(*this, model, prefs, core, *gtr_get_widget<Gtk::Paned>(builder, "sidebar_panes")))
{
}

FilterBar::~FilterBar() = default;

Glib::RefPtr<FilterBar::Model> FilterBar::get_filter_model() const
{
    return impl_->get_filter_model();
}

std::string FilterBar::selected_directory() const
{
    return impl_->selected_directory();
}

void FilterBar::clear()
{
    impl_->clear();
}

sigc::signal<void(guint)>& FilterBar::signal_visible_count_changed()
{
    return impl_->signal_visible_count_changed();
}

template<typename T>
T* FilterBar::Impl::get_template_child(char const* name) const
{
    auto full_type_name = std::string("gtkmm__CustomObject_");
    Glib::append_canonical_typename(full_type_name, typeid(FilterBar).name());

    return Glib::wrap(G_TYPE_CHECK_INSTANCE_CAST(
        gtk_widget_get_template_child(GTK_WIDGET(widget_.gobj()), g_type_from_name(full_type_name.c_str()), name),
        T::get_base_type(),
        typename T::BaseObjectType));
}
