// This file Copyright © Retransmission authors and contributors.
// It may be used under the MIT (SPDX: MIT) license.
// License text can be found in the licenses/ folder.

#include "GtkCompat.h"

#if GTKMM_CHECK_VERSION(4, 0, 0)
#include "SorterBase.hh"
#include "TorrentColumns.h"
#include "TorrentListModel.h"
#include "Utils.h"

#include <libtransmission-app/session.h>

#include <gtkmm/adjustment.h>
#include <gtkmm/box.h>
#include <gtkmm/columnviewcolumn.h>
#include <gtkmm/columnviewsorter.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/listitem.h>
#include <gtkmm/progressbar.h>
#include <gtkmm/signallistitemfactory.h>

#include <giomm/menu.h>
#include <giomm/simpleaction.h>
#include <giomm/simpleactiongroup.h>

#include <glibmm/datetime.h>
#include <glibmm/i18n.h>
#include <glibmm/keyfile.h>
#include <glibmm/miscutils.h>

#include <algorithm>
#include <ranges>
#include <vector>

namespace
{
using Row = tr::app::Torrent;
using FormatCell = Glib::ustring (*)(Torrent const&);

struct Status {
    char const* label;
    char const* icon;
};

Status status(Row const& row)
{
    if (row.has_error()) {
        return { _("Error"), "dialog-error-symbolic" };
    }
    if (row.is_downloading()) {
        return { _("Downloading"), "go-down-symbolic" };
    }
    if (row.is_seeding()) {
        return { _("Seeding"), "go-up-symbolic" };
    }
    if (row.is_verifying()) {
        return { _("Checking"), "view-refresh-symbolic" };
    }
    if (row.is_paused()) {
        return { _("Paused"), "media-playback-pause-symbolic" };
    }
    return { _("Queued"), "appointment-soon-symbolic" };
}

class Cell : public Gtk::Box
{
public:
    enum class Kind : uint8_t { Name, Progress, Text };
    Cell(Kind kind, FormatCell text)
        : Gtk::Box(
              kind == Kind::Progress ? Gtk::Orientation::VERTICAL : Gtk::Orientation::HORIZONTAL,
              kind == Kind::Name ? 6 : 0)
        , text_(text)
    {
        set_valign(Gtk::Align::CENTER);
        if (kind == Kind::Name) {
            icon_ = Gtk::make_managed<Gtk::Image>();
            append(*icon_);
        }
        label_.set_ellipsize(Pango::EllipsizeMode::END);
        label_.set_hexpand(true);
        label_.set_xalign(kind == Kind::Progress ? 0.5F : 0.F);
        append(label_);
        if (kind == Kind::Progress) {
            bar_ = Gtk::make_managed<Gtk::ProgressBar>();
            append(*bar_);
        }
    }

    void bind(Torrent& torrent)
    {
        auto refresh = [this, &torrent] {
            auto const& row = torrent.get_shared();
            auto const text = text_(torrent);
            if (label_.get_text() != text) {
                label_.set_text(text);
            }
            if (icon_ != nullptr) {
                icon_->set_from_icon_name(status(row).icon);
                icon_->set_css_classes(torrent.get_css_classes());
                set_tooltip_text(torrent.get_long_status_text());
            }
            if (bar_ != nullptr) {
                bar_->set_fraction(torrent.get_percent_done_fraction());
            }
        };
        changed_ = torrent.signal_row_changed().connect(sigc::track_object(refresh, *this));
        refresh();
    }

    void unbind()
    {
        changed_.disconnect();
    }

private:
    FormatCell text_;
    Gtk::Label label_;
    Gtk::Image* icon_ = nullptr;
    Gtk::ProgressBar* bar_ = nullptr;
    sigc::connection changed_;
};

class ColumnSorter final : public SorterBase<Torrent>
{
public:
    using Compare = int (*)(Torrent const&, Torrent const&);
    explicit ColumnSorter(Compare compare_rows)
        : Glib::ObjectBase(typeid(ColumnSorter))
        , compare_(compare_rows)
    {
    }
    int compare(Torrent const& a, Torrent const& b) const override
    {
        return compare_(a, b);
    }
    void refresh()
    {
        changed(Change::DIFFERENT);
    }

private:
    Compare compare_;
};

struct Column {
    Glib::ustring id;
    Glib::RefPtr<Gtk::ColumnViewColumn> widget;
};

using Columns = std::vector<Column>;

void save_layout(Gtk::ColumnView& view, Columns const& columns, std::string const& path)
{
    auto const file = Glib::KeyFile::create();
    auto order = std::vector<Glib::ustring>{};
    auto sort = std::vector<Glib::ustring>{};
    auto const model = view.get_columns();
    for (guint i = 0; i < model->get_n_items(); ++i) {
        auto const widget = std::dynamic_pointer_cast<Gtk::ColumnViewColumn>(model->get_object(i));
        auto const it = std::ranges::find(columns, widget, &Column::widget);
        if (it != columns.end()) {
            order.push_back(it->id);
            file->set_integer(it->id, "width", widget->get_fixed_width());
            file->set_boolean(it->id, "visible", widget->get_visible());
        }
    }
    file->set_string_list("table", "order", order);
    auto const sorter = std::dynamic_pointer_cast<Gtk::ColumnViewSorter>(view.get_sorter());
    for (guint i = 0; i < sorter->get_n_sort_columns(); ++i) {
        auto const [widget, direction] = sorter->get_nth_sort_column(i);
        auto const it = std::ranges::find(columns, widget, &Column::widget);
        if (it != columns.end()) {
            sort.push_back(it->id);
            file->set_boolean(it->id, "descending", direction == Gtk::SortType::DESCENDING);
        }
    }
    if (!sort.empty()) {
        file->set_string_list("table", "sort", sort);
    }
    try {
        file->save_to_file(path);
    } catch (Glib::Error const& error) {
        g_warning("Cannot save torrent columns: %s", error.what());
    }
}

void restore_layout(Gtk::ColumnView& view, Columns& columns, std::string const& path)
{
    auto const file = Glib::KeyFile::create();
    auto sort = std::vector<Glib::ustring>{};
    if (g_file_test(path.c_str(), G_FILE_TEST_EXISTS)) {
        try {
            file->load_from_file(path);
            auto const order = file->get_string_list("table", "order");
            std::stable_sort(columns.begin(), columns.end(), [&order](auto const& a, auto const& b) {
                return std::ranges::find(order, a.id) < std::ranges::find(order, b.id);
            });
            for (auto const& [id, widget] : columns) {
                if (file->has_group(id)) {
                    auto const width = file->get_integer(id, "width");
                    if (width > 0 && width <= 32768) {
                        widget->set_fixed_width(width);
                    }
                    widget->set_visible(file->get_boolean(id, "visible"));
                }
            }
            if (file->has_key("table", "sort")) {
                sort = file->get_string_list("table", "sort");
            }
        } catch (Glib::Error const& error) {
            g_warning("Cannot read torrent columns: %s", error.what());
        }
    }
    if (std::ranges::none_of(columns, [](auto const& c) { return c.widget->get_visible(); })) {
        columns.front().widget->set_visible(true);
    }
    for (auto const& column : columns) {
        view.append_column(column.widget);
    }
    // GTK promotes each sorted column to primary. Apply tie breakers first.
    for (auto const& id : sort | std::views::reverse) {
        auto const it = std::ranges::find(columns, id, &Column::id);
        if (it != columns.end()) {
            auto const desc = g_key_file_get_boolean(file->gobj(), id.c_str(), "descending", nullptr);
            view.sort_by_column(it->widget, desc ? Gtk::SortType::DESCENDING : Gtk::SortType::ASCENDING);
        }
    }
}

void add_header_menu(Gtk::ColumnView& view, Columns const& columns)
{
    auto const actions = Gio::SimpleActionGroup::create();
    auto const menu = Gio::Menu::create();
    auto const update = [group = actions.get(), columns] {
        auto const count = std::ranges::count_if(columns, [](auto const& c) { return c.widget->get_visible(); });
        for (auto const& [id, widget] : columns) {
            auto const action = std::dynamic_pointer_cast<Gio::SimpleAction>(group->lookup_action(id));
            action->set_enabled(count > 1 || !widget->get_visible());
        }
    };
    for (auto const& [id, widget] : columns) {
        auto const action = Gio::SimpleAction::create_bool(id, widget->get_visible());
        action->signal_activate().connect([widget = widget, toggle = action.get(), update](auto const&) {
            widget->set_visible(!widget->get_visible());
            toggle->set_state(Glib::Variant<bool>::create(widget->get_visible()));
            update();
        });
        actions->add_action(action);
        menu->append(widget->get_title(), "columns." + id);
        auto const header = Gio::Menu::create();
        auto const moves = Gio::Menu::create();
        for (auto const step : { -1, 1 }) {
            auto const key = (step < 0 ? "left-" : "right-") + id;
            auto const move = Gio::SimpleAction::create(key);
            move->signal_activate().connect([&view, column = widget, step](auto const&) {
                auto const model = view.get_columns();
                auto const count = static_cast<int>(model->get_n_items());
                auto index = 0;
                while (index < count && model->get_object(index) != column) {
                    ++index;
                }
                for (index += step; index >= 0 && index < count; index += step) {
                    auto const neighbor = std::dynamic_pointer_cast<Gtk::ColumnViewColumn>(model->get_object(index));
                    if (neighbor->get_visible()) {
                        view.insert_column(index, column);
                        break;
                    }
                }
            });
            actions->add_action(move);
            moves->append(step < 0 ? _("Move Left") : _("Move Right"), "columns." + key);
        }
        header->append_section(moves);
        header->append_section(menu);
        widget->set_header_menu(header);
    }
    view.insert_action_group("columns", actions);
    update();
}
} // namespace

sigslot::scoped_connection setup_torrent_columns(Gtk::ColumnView& view, TorrentListModel& model, tr::app::Session& core)
{
    using Kind = Cell::Kind;
    view.add_css_class("torrent-table");
    view.set_reorderable(true);
    auto columns = Columns{};
    auto add = [&columns,
                &model](char const* id, char const* title, int width, FormatCell text, auto key, Kind kind = Kind::Text) {
        auto factory = Gtk::SignalListItemFactory::create();
        factory->signal_setup().connect([kind, text](auto const& item) {
            auto* cell = Gtk::make_managed<Cell>(kind, text);
            g_object_set_data(G_OBJECT(cell->gobj()), "torrent-item", item->gobj());
            item->set_child(*cell);
        });
        factory->signal_bind().connect([](auto const& item) {
            dynamic_cast<Cell&>(*item->get_child()).bind(*gtr_ptr_dynamic_cast<Torrent>(item->get_item()));
        });
        factory->signal_unbind().connect([](auto const& item) { dynamic_cast<Cell&>(*item->get_child()).unbind(); });
        auto column = Gtk::ColumnViewColumn::create(title, factory);
        column->set_fixed_width(width);
        column->set_resizable(true);
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
        auto sorter = Glib::make_refptr_for_instance(new ColumnSorter([](Torrent const& a, Torrent const& b) {
            auto const lhs = decltype(key){}(a);
            auto const rhs = decltype(key){}(b);
            return int(rhs < lhs) - int(lhs < rhs);
        }));
        model.signal_torrents_changed().connect(sigc::hide(sigc::mem_fun(*sorter, &ColumnSorter::refresh)));
        column->set_sorter(sorter);
        columns.push_back({ id, column });
        return column;
    };
    auto const name = add(
        "name",
        _("Name"),
        285,
        [](Torrent const& t) { return t.get_name(); },
        [](Torrent const& t) { return std::string_view{ t.get_name_collate_key() }; },
        Kind::Name);
    add(
        "size",
        _("Total Size"),
        108,
        [](Torrent const& t) { return tr_strlsize(t.get_shared().total_size()); },
        [](Torrent const& t) { return t.get_shared().total_size(); });
    add(
        "progress",
        _("Progress"),
        110,
        [](Torrent const& t) { return t.get_percent_done_text(); },
        [](Torrent const& t) { return t.get_percent_done_fraction(); },
        Kind::Progress);
    add(
        "status",
        _("Status"),
        125,
        [](Torrent const& t) -> Glib::ustring { return status(t.get_shared()).label; },
        [](Torrent const& t) { return std::pair{ t.get_shared().has_error(), t.get_shared().activity() }; });
    add(
        "added",
        _("Added on"),
        135,
        [](Torrent const& t) {
            auto const date = t.get_shared().added_date();
            return date ? Glib::DateTime::create_now_local(date).format("%x %H:%M") : Glib::ustring{};
        },
        [](Torrent const& t) { return t.get_shared().added_date(); });
    add(
        "eta",
        _("ETA"),
        100,
        [](Torrent const& t) -> Glib::ustring {
            auto const eta = t.get_shared().eta();
            return eta ? tr_format_time_left(*eta) : "∞";
        },
        [](Torrent const& t) { return t.get_shared().eta().value_or(std::numeric_limits<time_t>::max()); });
    add(
        "down-speed",
        _("Down Speed"),
        125,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().download_speed().to_string(); },
        [](Torrent const& t) { return t.get_shared().download_speed(); });
    add(
        "up-speed",
        _("Up Speed"),
        115,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().upload_speed().to_string(); },
        [](Torrent const& t) { return t.get_shared().upload_speed(); });
    add(
        "down-peers",
        _("Down Peers"),
        115,
        [](Torrent const& t) -> Glib::ustring { return std::to_string(t.get_shared().peers_sending_to_us()); },
        [](Torrent const& t) { return t.get_shared().peers_sending_to_us(); });
    add(
        "up-peers",
        _("Up Peers"),
        100,
        [](Torrent const& t) -> Glib::ustring { return std::to_string(t.get_shared().peers_getting_from_us()); },
        [](Torrent const& t) { return t.get_shared().peers_getting_from_us(); });
    add(
        "ratio",
        _("Ratio"),
        90,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().upload_ratio().to_string(); },
        [](Torrent const& t) {
            auto r = t.get_shared().upload_ratio();
            return std::pair{ r.is_infinite(), r.to_double() };
        });
    add(
        "downloaded",
        _("Downloaded"),
        125,
        [](Torrent const& t) { return tr_strlsize(t.get_shared().downloaded_ever()); },
        [](Torrent const& t) { return t.get_shared().downloaded_ever(); });
    add(
        "uploaded",
        _("Uploaded"),
        120,
        [](Torrent const& t) { return tr_strlsize(t.get_shared().uploaded_ever()); },
        [](Torrent const& t) { return t.get_shared().uploaded_ever(); });
    add(
        "location",
        _("Location"),
        300,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().download_dir().c_str(); },
        [](Torrent const& t) { return t.get_shared().download_dir().sv(); });

    auto const path = Glib::build_filename(core.config_dir(), "torrent-columns.ini");
    auto const minimum = name->get_fixed_width();
    bool const has_layout = g_file_test(path.c_str(), G_FILE_TEST_EXISTS);
    restore_layout(view, columns, path);
    add_header_menu(view, columns);
    auto other_width = 0;
    for (auto const& column : columns) {
        if (column.widget != name && column.widget->get_visible()) {
            other_width += column.widget->get_fixed_width();
        }
    }

    // Fit Name to the viewport until the user sizes it. GTK's expand flag
    // would absorb every drag of a neighboring divider, moving its left edge.
    if (!has_layout) {
        auto const scroll = view.get_hadjustment();
        scroll->property_page_size().signal_changed().connect(
            [adjustment = scroll.get(), name, other_width, minimum, fitted = minimum]() mutable {
                if (name->get_fixed_width() == fitted) {
                    fitted = std::max(minimum, static_cast<int>(adjustment->get_page_size()) - other_width);
                    name->set_fixed_width(fitted);
                }
            });
    }
    return core.stopping.connect_scoped([&view, columns, path] { save_layout(view, columns, path); });
}
#endif
