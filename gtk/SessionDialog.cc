// This file Copyright © Mnemosaic LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosaic LLC.
// License text can be found in the licenses/ folder.

#include "SessionDialog.h"

#include "GtkCompat.h"
#include "Utils.h"

#include <libtransmission-app/option-ranges.h>
#include <libtransmission-app/prefs.h>
#include <libtransmission-app/session-source.h>
#include <libtransmission-app/session.h>

#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/entry.h>
#include <gtkmm/grid.h>
#include <gtkmm/spinbutton.h>
#include <gtkmm/widget.h>

#include <glibmm/base64.h>
#include <glibmm/fileutils.h>
#include <glibmm/i18n.h>
#include <glibmm/keyfile.h>
#include <glibmm/miscutils.h>

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
using Mounts = tr::app::MountedDirectories;

std::string mount_group(tr::app::SessionSource const& source)
{
    auto const s = source.normalized();
    return Glib::Base64::encode(fmt::format("{}://[{}]:{}{}", s.https ? "https" : "http", s.host, s.port, s.url_base_path));
}

class MountSettings
{
public:
    explicit MountSettings(tr::app::Session const& core)
        : path_(Glib::build_filename(core.config_dir(), "mounted-directories.ini"))
    {
        if (g_file_test(path_.c_str(), G_FILE_TEST_EXISTS)) {
            file_->load_from_file(path_);
        }
    }

    Mounts read(std::string const& group) const
    {
        Mounts result;
        if (file_->has_group(group)) {
            auto const paths = file_->get_string_list(group, "paths");
            for (size_t i = 1; i < paths.size(); i += 2) {
                result.add(paths[i - 1].raw(), paths[i].raw());
            }
        }
        return result;
    }

    void save(std::string const& group, Mounts const& mounts)
    {
        if (mounts == read(group)) {
            return;
        }
        if (mounts.empty()) {
            file_->remove_group(group);
        } else {
            auto paths = std::vector<Glib::ustring>{};
            for (auto const& mount : mounts.entries()) {
                paths.emplace_back(mount.local);
                paths.emplace_back(mount.remote);
            }
            file_->set_string_list(group, "paths", paths);
        }
        file_->save_to_file(path_);
    }

private:
    std::string path_;
#if GTKMM_CHECK_VERSION(4, 0, 0)
    Glib::RefPtr<Glib::KeyFile> file_ = Glib::KeyFile::create();
#else
    std::unique_ptr<Glib::KeyFile> file_ = std::make_unique<Glib::KeyFile>();
#endif
};
} // namespace

void SessionDialog::load_mounts(tr::app::Session& core, tr::app::Prefs const& prefs)
{
    auto const source = tr::app::SessionSource::from_prefs(prefs);
    try {
        core.set_mounts(source.remote ? MountSettings{ core }.read(mount_group(source)) : Mounts{});
    } catch (Glib::Error const& error) {
        core.set_mounts({});
        g_warning("Cannot read mounted directories: %s", std::string{ error.what() }.c_str());
    }
}

class SessionDialog::Impl
{
public:
    Impl(SessionDialog& dialog, Glib::RefPtr<Gtk::Builder> const& builder, tr::app::Session& core, tr::app::Prefs const& prefs);
    Impl(Impl&&) = delete;
    Impl(Impl const&) = delete;
    Impl& operator=(Impl&&) = delete;
    Impl& operator=(Impl const&) = delete;
    ~Impl() = default;

    void show_config_dir_busy() const;

private:
    [[nodiscard]] tr::app::SessionSource source() const;
    void resensitize() const;
    void on_response(int response);

    void add_mount(std::string const& local, std::string const& remote);
    void switch_mounts();
    struct Row {
        Gtk::Entry* local;
        Gtk::Entry* remote;
    };
    Gtk::Grid* grid_;
    Gtk::Widget* mount_frame_;
    std::vector<Row> rows_;
    std::string group_;
    std::map<std::string, std::vector<Mounts::Mount>> drafts_;
    SessionDialog& dialog_;
    tr::app::Session& core_;

    Gtk::CheckButton* const remote_radio_;
    Gtk::Entry* const host_entry_;
    Gtk::SpinButton* const port_spin_;
    Gtk::CheckButton* const https_check_;
    Gtk::CheckButton* const auth_check_;
    Gtk::Entry* const username_entry_;
    Gtk::Entry* const password_entry_;
    Gtk::Entry* const path_entry_;

    std::vector<Gtk::Widget*> const remote_widgets_;
    std::vector<Gtk::Widget*> const auth_widgets_;
};

tr::app::SessionSource SessionDialog::Impl::source() const
{
    return tr::app::SessionSource{
        .remote = remote_radio_->get_active(),
        .host = host_entry_->get_text(),
        .port = port_spin_->get_value_as_int(),
        .https = https_check_->get_active(),
        .url_base_path = path_entry_->get_text(),
        .requires_authentication = auth_check_->get_active(),
        .username = username_entry_->get_text(),
        .password = password_entry_->get_text(),
    };
}

void SessionDialog::Impl::resensitize() const
{
    auto const source = this->source();

    for (auto* const widget : remote_widgets_) {
        widget->set_sensitive(source.has_remote_fields());
    }

    for (auto* const widget : auth_widgets_) {
        widget->set_sensitive(source.has_credentials());
    }

    mount_frame_->set_visible(source.remote);
    dialog_.set_response_sensitive(TR_GTK_RESPONSE_TYPE(OK), !source.problem());
}

void SessionDialog::Impl::add_mount(std::string const& local, std::string const& remote)
{
    auto* left = Gtk::make_managed<Gtk::Entry>();
    auto* right = Gtk::make_managed<Gtk::Entry>();
    auto* remove = Gtk::make_managed<Gtk::Button>(_("Remove"));
    left->set_text(local);
    right->set_text(remote);
    left->set_placeholder_text(_("/mnt/downloads"));
    right->set_placeholder_text(_("/data"));
    left->set_hexpand(true);
    right->set_hexpand(true);
    rows_.push_back({ left, right });
    auto const row = static_cast<int>(rows_.size());
    grid_->attach(*left, 0, row);
    grid_->attach(*right, 1, row);
    grid_->attach(*remove, 2, row);
    left->show();
    right->show();
    remove->show();
    remove->signal_clicked().connect([this, left] {
        auto const it = std::ranges::find(rows_, left, &Row::local);
        auto const index = static_cast<int>(it - rows_.begin());
        rows_.erase(it);
        grid_->remove_row(index + 1);
    });
}

void SessionDialog::Impl::switch_mounts()
{
    auto const group = mount_group(source());
    if (group == group_) {
        return;
    }
    auto& draft = drafts_[group_];
    draft.clear();
    for (auto const& row : rows_) {
        draft.push_back({ row.local->get_text().raw(), row.remote->get_text().raw() });
    }
    while (!rows_.empty()) {
        grid_->remove_row(static_cast<int>(rows_.size()));
        rows_.pop_back();
    }
    group_ = group;
    if (!drafts_.contains(group_)) {
        try {
            drafts_[group_] = MountSettings{ core_ }.read(group_).entries();
        } catch (Glib::Error const& error) {
            gtr_show_error(dialog_, _("Couldn't read mounted directories"), error.what());
        }
    }
    for (auto const& mount : drafts_[group_]) {
        add_mount(mount.local, mount.remote);
    }
}

void SessionDialog::Impl::on_response(int const response)
{
    using SourceChange = tr::app::Session::SourceChange;

    if (response == TR_GTK_RESPONSE_TYPE(OK)) {
        port_spin_->update(); // a typed port counts before the spin button commits it
        auto const next = source();
        if (next.problem()) {
            return;
        }
        Mounts mounts;
        if (next.remote) {
            switch_mounts();
            for (auto const& row : rows_) {
                if (!mounts.add(row.local->get_text().raw(), row.remote->get_text().raw())) {
                    gtr_show_error(
                        dialog_,
                        _("Invalid mounted directory"),
                        _("Enter unique absolute paths on both sides, without . or .. components."));
                    return;
                }
            }
            try {
                MountSettings{ core_ }.save(group_, mounts);
            } catch (Glib::Error const& error) {
                gtr_show_error(dialog_, _("Couldn't save mounted directories"), error.what());
                return;
            }
        }
        switch (core_.change_source(next)) {
        case SourceChange::Applied:
            core_.set_mounts(std::move(mounts));
            break;

        case SourceChange::Invalid:
        case SourceChange::ConfigDirTaken: // already said on this dialog
            return;

        case SourceChange::ConfigDirBusy:
            show_config_dir_busy();
            return;
        }
    }

    dialog_.close();
}

void SessionDialog::Impl::show_config_dir_busy() const
{
    gtr_show_error(
        dialog_,
        _("Couldn't start the local session"),
        fmt::format(
            fmt::runtime(
                _("Another program is already using '{path}'. Quit that program, or connect to it as a remote session.")),
            fmt::arg("path", core_.config_dir())));
}

SessionDialog::Impl::Impl(
    SessionDialog& dialog,
    Glib::RefPtr<Gtk::Builder> const& builder,
    tr::app::Session& core,
    tr::app::Prefs const& prefs)
    : grid_(gtr_get_widget<Gtk::Grid>(builder, "mount_grid"))
    , mount_frame_(gtr_get_widget<Gtk::Widget>(builder, "mount_frame"))
    , dialog_{ dialog }
    , core_{ core }
    , remote_radio_{ gtr_get_widget<Gtk::CheckButton>(builder, "remote_session_radio") }
    , host_entry_{ gtr_get_widget<Gtk::Entry>(builder, "host_entry") }
    , port_spin_{ gtr_get_widget<Gtk::SpinButton>(builder, "port_spin") }
    , https_check_{ gtr_get_widget<Gtk::CheckButton>(builder, "https_check") }
    , auth_check_{ gtr_get_widget<Gtk::CheckButton>(builder, "auth_check") }
    , username_entry_{ gtr_get_widget<Gtk::Entry>(builder, "username_entry") }
    , password_entry_{ gtr_get_widget<Gtk::Entry>(builder, "password_entry") }
    , path_entry_{ gtr_get_widget<Gtk::Entry>(builder, "path_entry") }
    , remote_widgets_{
        gtr_get_widget<Gtk::Widget>(builder, "host_label"),
        host_entry_,
        gtr_get_widget<Gtk::Widget>(builder, "port_label"),
        port_spin_,
        https_check_,
        auth_check_,
        gtr_get_widget<Gtk::Widget>(builder, "path_label"),
        path_entry_,
    }
    , auth_widgets_{
        gtr_get_widget<Gtk::Widget>(builder, "username_label"),
        username_entry_,
        gtr_get_widget<Gtk::Widget>(builder, "password_label"),
        password_entry_,
    }
{
    auto const source = tr::app::SessionSource::from_prefs(prefs);

    (source.remote ? remote_radio_ : gtr_get_widget<Gtk::CheckButton>(builder, "local_session_radio"))->set_active(true);
    host_entry_->set_text(source.host);
    port_spin_->set_range(tr::app::RemoteSessionPortRange.min, tr::app::RemoteSessionPortRange.max);
    port_spin_->set_increments(1, 100);
    port_spin_->set_value(source.port);
    gtr_spin_on_input(*port_spin_);
#if GTK_CHECK_VERSION(4, 14, 0)
    // in code, since GtkBuilder rejects the property before GTK 4.14
    gtk_spin_button_set_activates_default(port_spin_->gobj(), TRUE);
#endif
    https_check_->set_active(source.https);
    auth_check_->set_active(source.requires_authentication);
    username_entry_->set_text(source.username);
    password_entry_->set_text(source.password);
    path_entry_->set_text(source.url_base_path);

    switch_mounts();
    gtr_get_widget<Gtk::Button>(builder, "add_mount")->signal_clicked().connect([this] {
        add_mount({}, {});
        rows_.back().local->grab_focus();
    });
    host_entry_->signal_changed().connect([this] { switch_mounts(); });
    port_spin_->signal_value_changed().connect([this] { switch_mounts(); });
    path_entry_->signal_changed().connect([this] { switch_mounts(); });
    https_check_->signal_toggled().connect([this] { switch_mounts(); });
    remote_radio_->signal_toggled().connect([this] { resensitize(); });
    auth_check_->signal_toggled().connect([this] { resensitize(); });
    host_entry_->signal_changed().connect([this] { resensitize(); });
    username_entry_->signal_changed().connect([this] { resensitize(); });

    dialog_.set_default_response(TR_GTK_RESPONSE_TYPE(OK));
    dialog_.signal_response().connect([this](int const response) { on_response(response); });

    resensitize();
}

SessionDialog::SessionDialog(
    BaseObjectType* cast_item,
    Glib::RefPtr<Gtk::Builder> const& builder,
    Gtk::Window& parent,
    tr::app::Session& core,
    tr::app::Prefs const& prefs)
    : Gtk::Dialog{ cast_item }
    , impl_{ std::make_unique<Impl>(*this, builder, core, prefs) }
{
    set_transient_for(parent);
}

SessionDialog::~SessionDialog() = default;

void SessionDialog::show_config_dir_busy() const
{
    impl_->show_config_dir_busy();
}

std::unique_ptr<SessionDialog> SessionDialog::create(Gtk::Window& parent, tr::app::Session& core, tr::app::Prefs const& prefs)
{
    auto const builder = Gtk::Builder::create_from_resource(gtr_get_full_resource_path("SessionDialog.ui"));
    return std::unique_ptr<SessionDialog>(gtr_get_widget_derived<SessionDialog>(builder, "SessionDialog", parent, core, prefs));
}
