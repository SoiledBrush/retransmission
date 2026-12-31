// This file Copyright © Retransmission authors and contributors.
// It may be used under the MIT (SPDX: MIT) license.
// License text can be found in the licenses/ folder.

#pragma once

#include "GtkCompat.h"

#include <libtransmission/types.h>

#include <gtkmm/window.h>

#include <glibmm/refptr.h>

#include <vector>

namespace tr::app
{
class Session;
} // namespace tr::app

void gtr_confirm_remove(
    Gtk::Window& parent,
    tr::app::Session& core,
    std::vector<tr_torrent_id_t> const& torrent_ids,
    bool delete_files);

#if GTKMM_CHECK_VERSION(4, 0, 0)
void gtr_edit_labels(Gtk::Window& parent, tr::app::Session& core, std::vector<tr_torrent_id_t> ids);
#endif
