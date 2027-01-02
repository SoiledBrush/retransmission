// This file Copyright © Retransmission authors and contributors.
// It may be used under the MIT (SPDX: MIT) license.
// License text can be found in the licenses/ folder.

#pragma once

#include <gtkmm/columnview.h>

#include <sigslot/signal.hpp>

namespace tr::app
{
class Session;
class Prefs;
class Torrent;
} // namespace tr::app

class TorrentListModel;

[[nodiscard]] Glib::ustring torrent_column_status(tr::app::Torrent const& row);

[[nodiscard]] sigslot::scoped_connection setup_torrent_columns(
    Gtk::ColumnView& view,
    TorrentListModel& model,
    tr::app::Session& core,
    tr::app::Prefs const& prefs);
