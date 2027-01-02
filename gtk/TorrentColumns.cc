// This file Copyright © Retransmission authors and contributors.
// It may be used under the MIT (SPDX: MIT) license.
// License text can be found in the licenses/ folder.

#include "GtkCompat.h"

#if GTKMM_CHECK_VERSION(4, 0, 0)
#include "Actions.h"
#include "Prefs.h"
#include "SorterBase.hh"
#include "TorrentColumns.h"
#include "TorrentListModel.h"
#include "Utils.h"

#include <libtransmission-app/session.h>
#include <libtransmission-app/torrent-status.h>

#include <gtkmm/adjustment.h>
#include <gtkmm/box.h>
#include <gtkmm/columnviewcolumn.h>
#include <gtkmm/columnviewsorter.h>
#include <gtkmm/gesturedrag.h>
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
#include <tuple>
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
    enum class Kind : uint8_t { Name, Progress, Text, Status };
    Cell(Kind kind, FormatCell text, Torrent::Fields fields)
        : Gtk::Box(
              kind == Kind::Progress ? Gtk::Orientation::VERTICAL : Gtk::Orientation::HORIZONTAL,
              kind == Kind::Name ? 6 : 0)
        , fields_(fields)
        , text_(text)
        , is_status_(kind == Kind::Status)
    {
        set_valign(Gtk::Align::CENTER);
        if (kind == Kind::Name) {
            fields_ |= tr::app::StatusLineFields | tr::app::RowToneFields | tr::app::RowErrorFields;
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
                icon_->set_from_icon_name(row.has_error() ? "dialog-error-symbolic" : status(row).icon);
                icon_->set_css_classes(torrent.get_css_classes());
                set_tooltip_text(torrent.get_long_status_text());
            }
            if (is_status_) {
                set_tooltip_text(row.has_error() ? text : Glib::ustring{});
            }
            if (bar_ != nullptr) {
                bar_->set_fraction(torrent.get_percent_done_fraction());
            }
        };
        changed_ = torrent.signal_row_changed().connect(
            sigc::track_object(
                [this, refresh](Torrent::Fields const& changed) {
                    if ((fields_ & changed).any()) {
                        refresh();
                    }
                },
                *this));
        refresh();
    }

    void unbind()
    {
        changed_.disconnect();
    }

private:
    Torrent::Fields fields_;
    FormatCell text_;
    bool is_status_;
    Gtk::Label label_;
    Gtk::Image* icon_ = nullptr;
    Gtk::ProgressBar* bar_ = nullptr;
    sigc::connection changed_;
};

class ColumnSorter final : public SorterBase<Torrent>
{
public:
    using Compare = int (*)(Torrent const&, Torrent const&);
    ColumnSorter(Torrent::Fields fields, Compare compare_rows)
        : Glib::ObjectBase(typeid(ColumnSorter))
        , fields_{ fields }
        , compare_(compare_rows)
    {
    }
    int compare(Torrent const& a, Torrent const& b) const override
    {
        return compare_(a, b);
    }
    [[nodiscard]] bool affected_by(Torrent::Fields const& fields) const
    {
        return (fields_ & fields).any();
    }

private:
    Torrent::Fields fields_;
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
    bool show_properties = false;
    gtr_get_action("toggle-properties")->get_state(show_properties);
    file->set_boolean("table", "properties", show_properties);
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
    bool show_properties = true;
    auto sort = std::vector<Glib::ustring>{};
    if (g_file_test(path.c_str(), G_FILE_TEST_EXISTS)) {
        try {
            file->load_from_file(path);
            if (file->has_key("table", "properties")) {
                show_properties = file->get_boolean("table", "properties");
            }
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
    gtr_action_set_toggled("toggle-properties", show_properties);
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

void setup_sorting(Gtk::ColumnView& view, Columns const& columns, TorrentListModel& model, tr::app::Prefs const& prefs)
{
    using Direction = Gtk::SortType;
    auto const sorter = std::dynamic_pointer_cast<Gtk::ColumnViewSorter>(view.get_sorter());
    if (!sorter->get_primary_sort_column()) {
        // Migrate the old preference only when there is no saved column sort.
        auto const descending = prefs.get<bool>(TR_KEY_sort_reversed);
        auto id = prefs.get<std::string>(TR_KEY_sort_mode);
        if (id.starts_with("sort_by_")) {
            id.erase(0, 8);
        }
        if (id == "age") {
            id = "added";
        } else if (id == "state") {
            id = "status";
        }
        auto const it = std::ranges::find(columns, Glib::ustring{ id }, &Column::id);
        view.sort_by_column(
            (it == columns.end() ? columns.front() : *it).widget,
            descending ? Direction::DESCENDING : Direction::ASCENDING);
    }

    // A batch can change several sort keys at once. Invalidate the combined
    // ordering once, and only if an active key (including tie breakers) changed.
    model.signal_torrents_changed().connect(
        sigc::track_object(
            [sorter](Torrent::Fields const& fields) {
                for (guint i = 0; i < sorter->get_n_sort_columns(); ++i) {
                    auto const column = sorter->get_nth_sort_column(i).first;
                    auto const key = std::dynamic_pointer_cast<ColumnSorter>(column->get_sorter());
                    if (key && key->affected_by(fields)) {
                        gtk_sorter_changed(GTK_SORTER(sorter->gobj()), GTK_SORTER_CHANGE_DIFFERENT);
                        break;
                    }
                }
            },
            view));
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

Glib::ustring torrent_column_status(tr::app::Torrent const& row)
{
    auto const activity = Glib::ustring{ status(row).label };
    if (!row.has_error()) {
        return activity;
    }
    auto const error = tr::app::error_status(row);
    auto reason = error ? std::string{ error->message } : std::string{ row.error_string().sv() };
    std::ranges::replace(reason, '\n', ' ');
    std::ranges::replace(reason, '\r', ' ');
    if (reason.empty()) {
        reason = _("Error");
    }
    return Glib::ustring::compose(_("%1 (%2)"), activity, reason);
}

sigslot::scoped_connection setup_torrent_columns(
    Gtk::ColumnView& view,
    TorrentListModel& model,
    tr::app::Session& core,
    tr::app::Prefs const& prefs)
{
    using Kind = Cell::Kind;
    view.add_css_class("torrent-table");
    view.set_reorderable(false);
    auto columns = Columns{};
    auto add = [&columns](
                   char const* id,
                   char const* title,
                   int width,
                   Torrent::Fields fields,
                   FormatCell text,
                   auto key,
                   Kind kind = Kind::Text) {
        auto factory = Gtk::SignalListItemFactory::create();
        factory->signal_setup().connect([kind, text, fields](auto const& item) {
            auto* cell = Gtk::make_managed<Cell>(kind, text, fields);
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
        auto sorter = Glib::make_refptr_for_instance(new ColumnSorter(fields, [](Torrent const& a, Torrent const& b) {
            auto const lhs = decltype(key){}(a);
            auto const rhs = decltype(key){}(b);
            return int(rhs < lhs) - int(lhs < rhs);
        }));
        column->set_sorter(sorter);
        columns.push_back({ id, column });
        return column;
    };
    auto const name = add(
        "name",
        _("Name"),
        285,
        Row::fields<TR_KEY_name>(),
        [](Torrent const& t) { return t.get_name(); },
        [](Torrent const& t) { return std::string_view{ t.get_name_collate_key() }; },
        Kind::Name);
    add(
        "size",
        _("Total Size"),
        108,
        Row::fields<TR_KEY_total_size>(),
        [](Torrent const& t) { return tr_strlsize(t.get_shared().total_size()); },
        [](Torrent const& t) { return t.get_shared().total_size(); });
    add(
        "progress",
        _("Progress"),
        110,
        Row::fields<TR_KEY_status>() | Row::percent_done_fields(),
        [](Torrent const& t) { return t.get_percent_done_text(); },
        [](Torrent const& t) { return t.get_percent_done_fraction(); },
        Kind::Progress);
    add(
        "status",
        _("Status"),
        285,
        Row::fields<TR_KEY_status, TR_KEY_error, TR_KEY_error_string>(),
        [](Torrent const& t) { return torrent_column_status(t.get_shared()); },
        [](Torrent const& t) {
            auto const& row = t.get_shared();
            return std::tuple{ row.has_error(),
                               row.activity(),
                               row.has_error() ? row.error_string().sv() : std::string_view{} };
        },
        Kind::Status);
    add(
        "added",
        _("Added on"),
        135,
        Row::fields<TR_KEY_added_date>(),
        [](Torrent const& t) {
            auto const date = t.get_shared().added_date();
            return date ? Glib::DateTime::create_now_local(date).format("%x %H:%M") : Glib::ustring{};
        },
        [](Torrent const& t) { return t.get_shared().added_date(); });
    add(
        "eta",
        _("ETA"),
        100,
        Row::fields<TR_KEY_eta>(),
        [](Torrent const& t) -> Glib::ustring {
            auto const eta = t.get_shared().eta();
            return eta ? tr_format_time_left(*eta) : "∞";
        },
        [](Torrent const& t) { return t.get_shared().eta().value_or(std::numeric_limits<time_t>::max()); });
    add(
        "down-speed",
        _("Down Speed"),
        125,
        Row::fields<TR_KEY_rate_download>(),
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().download_speed().to_string(); },
        [](Torrent const& t) { return t.get_shared().download_speed(); });
    add(
        "up-speed",
        _("Up Speed"),
        115,
        Row::fields<TR_KEY_rate_upload>(),
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().upload_speed().to_string(); },
        [](Torrent const& t) { return t.get_shared().upload_speed(); });
    add(
        "down-peers",
        _("Down Peers"),
        115,
        Row::fields<TR_KEY_peers_sending_to_us>(),
        [](Torrent const& t) -> Glib::ustring { return std::to_string(t.get_shared().peers_sending_to_us()); },
        [](Torrent const& t) { return t.get_shared().peers_sending_to_us(); });
    add(
        "up-peers",
        _("Up Peers"),
        100,
        Row::fields<TR_KEY_peers_getting_from_us>(),
        [](Torrent const& t) -> Glib::ustring { return std::to_string(t.get_shared().peers_getting_from_us()); },
        [](Torrent const& t) { return t.get_shared().peers_getting_from_us(); });
    add(
        "ratio",
        _("Ratio"),
        90,
        Row::fields<TR_KEY_upload_ratio>(),
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().upload_ratio().to_string(); },
        [](Torrent const& t) {
            auto r = t.get_shared().upload_ratio();
            return std::pair{ r.is_infinite(), r.to_double() };
        });
    add(
        "downloaded",
        _("Downloaded"),
        125,
        Row::fields<TR_KEY_downloaded_ever>(),
        [](Torrent const& t) { return tr_strlsize(t.get_shared().downloaded_ever()); },
        [](Torrent const& t) { return t.get_shared().downloaded_ever(); });
    add(
        "uploaded",
        _("Uploaded"),
        120,
        Row::fields<TR_KEY_uploaded_ever>(),
        [](Torrent const& t) { return tr_strlsize(t.get_shared().uploaded_ever()); },
        [](Torrent const& t) { return t.get_shared().uploaded_ever(); });
    add(
        "location",
        _("Location"),
        300,
        Row::fields<TR_KEY_download_dir>(),
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().download_dir().c_str(); },
        [](Torrent const& t) { return t.get_shared().download_dir().sv(); });

    add(
        "activity",
        _("Activity"),
        125,
        Row::fields<TR_KEY_rate_download, TR_KEY_rate_upload>(),
        [](Torrent const& t) -> Glib::ustring {
            return (t.get_shared().download_speed() + t.get_shared().upload_speed()).to_string();
        },
        [](Torrent const& t) { return t.get_shared().download_speed() + t.get_shared().upload_speed(); })
        ->set_visible(false);
    add(
        "queue",
        _("Queue"),
        90,
        Row::fields<TR_KEY_queue_position>(),
        [](Torrent const& t) -> Glib::ustring { return std::to_string(t.get_shared().queue_position() + 1); },
        [](Torrent const& t) { return t.get_shared().queue_position(); })
        ->set_visible(false);

    auto const path = Glib::build_filename(core.config_dir(), "torrent-columns.ini");
    auto const minimum = name->get_fixed_width();
    bool const has_layout = g_file_test(path.c_str(), G_FILE_TEST_EXISTS);
    restore_layout(view, columns, path);
    setup_sorting(view, columns, model, prefs);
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
    auto* header = gtk_widget_get_first_child(GTK_WIDGET(view.gobj()));
    auto* overlay = GTK_OVERLAY(gtk_widget_get_ancestor(header, GTK_TYPE_OVERLAY));
    auto* preview = gtk_label_new(nullptr);
    gtk_widget_set_can_target(preview, false);
    gtk_widget_set_visible(preview, false);
    gtk_widget_set_halign(preview, GTK_ALIGN_START);
    gtk_widget_set_valign(preview, GTK_ALIGN_START);
    gtk_widget_add_css_class(preview, "column-drag-preview");
    gtk_overlay_add_overlay(overlay, preview);

    // GTK keeps header children in creation order even after a visual move.
    auto const sorter = std::dynamic_pointer_cast<Gtk::ColumnViewSorter>(view.get_sorter());
    auto refresh = [header, &view, ordering = sorter.get()] {
        auto const primary = ordering->get_primary_sort_column();
        for (auto* button = gtk_widget_get_first_child(header); button; button = gtk_widget_get_next_sibling(button)) {
            auto* box = gtk_widget_get_first_child(button);
            if (!box)
                continue;
            GtkWidget* indicator = nullptr;
            GtkWidget* label = nullptr;
            for (auto* child = gtk_widget_get_first_child(box); child; child = gtk_widget_get_next_sibling(child)) {
                if (GTK_IS_LABEL(child))
                    label = child;
                if (std::string_view{ gtk_widget_get_css_name(child) } == "sort-indicator")
                    indicator = child;
            }
            if (!label)
                continue;
            gtk_widget_set_hexpand(label, true);
            gtk_label_set_xalign(GTK_LABEL(label), 0.F);
            auto const title = std::string_view{ gtk_label_get_text(GTK_LABEL(label)) };
            auto const list = view.get_columns();
            for (guint i = 0; i < list->get_n_items(); ++i) {
                auto const column = std::dynamic_pointer_cast<Gtk::ColumnViewColumn>(list->get_object(i));
                if (column->get_title().raw() == title) {
                    g_object_set_data(G_OBJECT(button), "torrent-column", column->gobj());
                    if (indicator)
                        gtk_widget_set_visible(indicator, column == primary);
                    break;
                }
            }
        }
    };
    view.signal_map().connect(refresh);
    sorter->property_primary_sort_column().signal_changed().connect(sigc::track_object(refresh, view));
    for (auto const& column : columns) {
        column.widget->property_visible().signal_changed().connect(sigc::track_object(refresh, view));
    }

    struct Drag {
        Glib::RefPtr<Gtk::ColumnViewColumn> column;
        double x = 0;
        double y = 0;
        int width = 0;
        bool moved = false;
        double last_x = 0;
    };
    auto state = std::make_shared<Drag>();
    auto drag = Gtk::GestureDrag::create();
    drag->set_button(1);
    drag->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    auto const column_of = [](GtkWidget* button) {
        return static_cast<GtkColumnViewColumn*>(g_object_get_data(G_OBJECT(button), "torrent-column"));
    };
    drag->signal_drag_begin().connect([header, state, column_of, gesture = drag.get()](double x, double y) {
        *state = {};
        // Use the full allocation including padding. Only the divider's left
        // column owns its grip, regardless of which side the pointer hits.
        for (auto* button = gtk_widget_get_first_child(header); button; button = gtk_widget_get_next_sibling(button)) {
            auto* col = column_of(button);
            graphene_rect_t bounds{};
            if (!col || !gtk_widget_get_mapped(button) || !gtk_widget_compute_bounds(button, header, &bounds))
                continue;
            auto const right = bounds.origin.x + bounds.size.width;
            if (std::abs(x - right) <= 5) {
                state->column = Glib::wrap(col, true);
                state->width = gtk_column_view_column_get_fixed_width(col);
                gtk_widget_set_cursor_from_name(header, "col-resize");
                break;
            }
            if (x >= bounds.origin.x && x < right)
                state->column = Glib::wrap(col, true);
        }
        state->x = x;
        state->y = y;
        gesture->set_state(state->column ? Gtk::EventSequenceState::CLAIMED : Gtk::EventSequenceState::DENIED);
    });
    auto update = [&view, header, state, preview, overlay, column_of](double x, double y) {
        if (!state->column)
            return;
        state->last_x = x;
        if (state->width) {
            state->column->set_fixed_width(std::max(40, state->width + static_cast<int>(x)));
            return;
        }
        if (!state->moved) {
            if (std::abs(x) < 4 && std::abs(y) < 4)
                return;
            state->moved = true;
            gtk_widget_set_cursor_from_name(header, "grabbing");
            gtk_label_set_text(GTK_LABEL(preview), state->column->get_title().c_str());
            gtk_widget_set_visible(preview, true);
        }
        auto const pointer = state->x + x;
        graphene_point_t at{ static_cast<float>(pointer), static_cast<float>(state->y + y) }, pos{};
        if (gtk_widget_compute_point(header, GTK_WIDGET(overlay), &at, &pos)) {
            gtk_widget_set_margin_start(
                preview,
                std::clamp(
                    static_cast<int>(pos.x) + 10,
                    0,
                    std::max(0, gtk_widget_get_width(GTK_WIDGET(overlay)) - gtk_widget_get_width(preview))));
            gtk_widget_set_margin_top(preview, std::max(0, static_cast<int>(pos.y) + 12));
        }
        auto const list = view.get_columns();
        // Find the furthest crossed midpoint using the current allocations.
        GtkColumnViewColumn* destination = nullptr;
        double distance = 0;
        double left = 0;
        double right = 0;
        for (auto* button = gtk_widget_get_first_child(header); button; button = gtk_widget_get_next_sibling(button)) {
            if (column_of(button) != state->column->gobj())
                continue;
            graphene_rect_t bounds{};
            if (!gtk_widget_compute_bounds(button, header, &bounds))
                return;
            left = bounds.origin.x;
            right = left + bounds.size.width;
            gtk_widget_add_css_class(button, "moving-column");
            gtk_widget_add_css_class(button, "column-drop-target");
            break;
        }
        if (pointer >= left && pointer <= right)
            return;
        for (auto* button = gtk_widget_get_first_child(header); button; button = gtk_widget_get_next_sibling(button)) {
            auto* col = column_of(button);
            graphene_rect_t bounds{};
            if (!col || col == state->column->gobj() || !gtk_widget_get_mapped(button) ||
                !gtk_widget_compute_bounds(button, header, &bounds))
                continue;
            auto const middle = bounds.origin.x + bounds.size.width / 2.;
            auto const crossed = pointer < left ? left - middle : middle - right;
            if (crossed > distance && (pointer < left ? pointer <= middle : pointer >= middle)) {
                destination = col;
                distance = crossed;
            }
        }
        if (destination) {
            auto const target = Glib::wrap(destination, true);
            for (guint i = 0; i < list->get_n_items(); ++i) {
                if (list->get_object(i) == target) {
                    view.insert_column(i, state->column);
                    break;
                }
            }
        }
    };
    drag->signal_drag_update().connect(update);
    auto clear = [header, state, preview] {
        *state = {};
        gtk_widget_set_visible(preview, false);
        gtk_widget_set_cursor_from_name(header, nullptr);
        for (auto* button = gtk_widget_get_first_child(header); button; button = gtk_widget_get_next_sibling(button)) {
            gtk_widget_remove_css_class(button, "moving-column");
            gtk_widget_remove_css_class(button, "column-drop-target");
        }
    };
    drag->signal_cancel().connect([clear](auto*) { clear(); });
    drag->signal_drag_end().connect([&view, state, clear, update, sorter](double x, double y) {
        if (!state->column)
            return;
        // A quick flick may deliver the final motion only with the release.
        if (!state->moved || state->last_x != x) {
            update(x, y);
        }
        if (!state->width && !state->moved) {
            auto const direction = sorter->get_primary_sort_column() == state->column &&
                    sorter->get_primary_sort_order() == Gtk::SortType::ASCENDING ?
                Gtk::SortType::DESCENDING :
                Gtk::SortType::ASCENDING;
            view.sort_by_column(state->column, direction);
        }
        clear();
    });
    gtk_widget_add_controller(header, GTK_EVENT_CONTROLLER(g_object_ref(drag->gobj())));
    return core.stopping.connect_scoped([&view, columns, path] { save_layout(view, columns, path); });
}
#endif
