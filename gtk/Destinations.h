// SPDX-License-Identifier: MIT
#pragma once

#include "GtkCompat.h"
#if GTKMM_CHECK_VERSION(4, 0, 0)
#include <libtransmission-app/session.h>

#include <gtkmm/box.h>
#include <gtkmm/popover.h>

#include <glibmm/keyfile.h>

#include <map>
#include <string>
#include <vector>

class PathButton;

// One store per application. Switch sections when Change Session connects to another server.
class Destinations
{
public:
    using Paths = std::vector<std::string>;
    enum class Default { Last, Server, Sidebar };
    Destinations(tr::app::Session& core, tr::app::Prefs const& prefs);
    std::string initial(std::string const& sidebar) const;
    std::string suggestion(std::string const& path) const;
    void remember_labels(std::string const& path, std::string const& labels);
    void toggle(std::string const& path);
    bool favorite(std::string const& path) const;
    void popup(Gtk::Popover& popover, PathButton& field, std::vector<std::string> const& reported, bool adding);
    bool automatic() const
    {
        return automatic_;
    }
    sigc::signal<void()> preferences_changed;

private:
    void load();
    void save();
    void used(std::string const& path, tr::app::Session::DestinationUse use);
    tr::app::Session& core_;
    tr::app::Prefs const& prefs_;
    std::string filename_;
    Glib::RefPtr<Glib::KeyFile> file_ = Glib::KeyFile::create();
    std::string group_;
    Paths favorites_;
    Paths recent_;
    std::string last_;
    Default mode_ = Default::Last;
    bool automatic_ = false;
    std::map<std::string, std::string> associations_;
    sigslot::scoped_connection source_, used_;
};
#endif
