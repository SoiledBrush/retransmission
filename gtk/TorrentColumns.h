// This file Copyright © Retransmission authors and contributors.
// It may be used under the MIT (SPDX: MIT) license.
// License text can be found in the licenses/ folder.

#pragma once

#include <gtkmm/columnview.h>

class TorrentListModel;

void setup_torrent_columns(Gtk::ColumnView& view, TorrentListModel& model);
