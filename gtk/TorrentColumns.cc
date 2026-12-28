// This file Copyright © Retransmission authors and contributors.
// It may be used under the MIT (SPDX: MIT) license.
// License text can be found in the licenses/ folder.

#include "GtkCompat.h"

#if GTKMM_CHECK_VERSION(4, 0, 0)
#include "SorterBase.hh"
#include "TorrentColumns.h"
#include "TorrentListModel.h"
#include "Utils.h"

#include <gtkmm/adjustment.h>
#include <gtkmm/box.h>
#include <gtkmm/columnviewcolumn.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/listitem.h>
#include <gtkmm/progressbar.h>
#include <gtkmm/signallistitemfactory.h>

#include <glibmm/datetime.h>
#include <glibmm/i18n.h>

#include <algorithm>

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
} // namespace

void setup_torrent_columns(Gtk::ColumnView& view, TorrentListModel& model)
{
    using Kind = Cell::Kind;
    view.add_css_class("torrent-table");
    view.set_reorderable(true);
    auto other_width = 0;
    auto add = [&view, &model, &other_width](char const* title, int width, FormatCell text, auto key, Kind kind = Kind::Text) {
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
        if (kind != Kind::Name) {
            other_width += width;
        }
        column->set_resizable(true);
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
        auto sorter = Glib::make_refptr_for_instance(new ColumnSorter([](Torrent const& a, Torrent const& b) {
            auto const lhs = decltype(key){}(a);
            auto const rhs = decltype(key){}(b);
            return int(rhs < lhs) - int(lhs < rhs);
        }));
        model.signal_torrents_changed().connect(sigc::hide(sigc::mem_fun(*sorter, &ColumnSorter::refresh)));
        column->set_sorter(sorter);
        view.append_column(column);
        return column;
    };
    auto const name = add(
        _("Name"),
        285,
        [](Torrent const& t) { return t.get_name(); },
        [](Torrent const& t) { return std::string_view{ t.get_name_collate_key() }; },
        Kind::Name);
    add(
        _("Total Size"),
        108,
        [](Torrent const& t) { return tr_strlsize(t.get_shared().total_size()); },
        [](Torrent const& t) { return t.get_shared().total_size(); });
    add(
        _("Progress"),
        110,
        [](Torrent const& t) { return t.get_percent_done_text(); },
        [](Torrent const& t) { return t.get_percent_done_fraction(); },
        Kind::Progress);
    add(
        _("Status"),
        125,
        [](Torrent const& t) -> Glib::ustring { return status(t.get_shared()).label; },
        [](Torrent const& t) { return std::pair{ t.get_shared().has_error(), t.get_shared().activity() }; });
    add(
        _("Added on"),
        135,
        [](Torrent const& t) {
            auto const date = t.get_shared().added_date();
            return date ? Glib::DateTime::create_now_local(date).format("%x %H:%M") : Glib::ustring{};
        },
        [](Torrent const& t) { return t.get_shared().added_date(); });
    add(
        _("ETA"),
        100,
        [](Torrent const& t) -> Glib::ustring {
            auto const eta = t.get_shared().eta();
            return eta ? tr_format_time_left(*eta) : "∞";
        },
        [](Torrent const& t) { return t.get_shared().eta().value_or(std::numeric_limits<time_t>::max()); });
    add(
        _("Down Speed"),
        125,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().download_speed().to_string(); },
        [](Torrent const& t) { return t.get_shared().download_speed(); });
    add(
        _("Up Speed"),
        115,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().upload_speed().to_string(); },
        [](Torrent const& t) { return t.get_shared().upload_speed(); });
    add(
        _("Down Peers"),
        115,
        [](Torrent const& t) -> Glib::ustring { return std::to_string(t.get_shared().peers_sending_to_us()); },
        [](Torrent const& t) { return t.get_shared().peers_sending_to_us(); });
    add(
        _("Up Peers"),
        100,
        [](Torrent const& t) -> Glib::ustring { return std::to_string(t.get_shared().peers_getting_from_us()); },
        [](Torrent const& t) { return t.get_shared().peers_getting_from_us(); });
    add(
        _("Ratio"),
        90,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().upload_ratio().to_string(); },
        [](Torrent const& t) {
            auto r = t.get_shared().upload_ratio();
            return std::pair{ r.is_infinite(), r.to_double() };
        });
    add(
        _("Downloaded"),
        125,
        [](Torrent const& t) { return tr_strlsize(t.get_shared().downloaded_ever()); },
        [](Torrent const& t) { return t.get_shared().downloaded_ever(); });
    add(
        _("Uploaded"),
        120,
        [](Torrent const& t) { return tr_strlsize(t.get_shared().uploaded_ever()); },
        [](Torrent const& t) { return t.get_shared().uploaded_ever(); });
    add(
        _("Location"),
        300,
        [](Torrent const& t) -> Glib::ustring { return t.get_shared().download_dir().c_str(); },
        [](Torrent const& t) { return t.get_shared().download_dir().sv(); });

    // Fit Name to the viewport until the user sizes it. GTK's expand flag
    // would absorb every drag of a neighboring divider, moving its left edge.
    auto const scroll = view.get_hadjustment();
    auto const minimum = name->get_fixed_width();
    scroll->property_page_size().signal_changed().connect(
        [adjustment = scroll.get(), name, other_width, minimum, fitted = minimum]() mutable {
            if (name->get_fixed_width() == fitted) {
                fitted = std::max(minimum, static_cast<int>(adjustment->get_page_size()) - other_width);
                name->set_fixed_width(fitted);
            }
        });
}
#endif
