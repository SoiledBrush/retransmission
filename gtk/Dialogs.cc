// This file Copyright © Retransmission authors and contributors.
// It may be used under the MIT (SPDX: MIT) license.
// License text can be found in the licenses/ folder.

#include "Dialogs.h"

#include "GtkCompat.h"

#include <libtransmission-app/remove-prompt.h>
#include <libtransmission-app/session.h>
#include <libtransmission-app/torrent-list.h>

#include <libtransmission/string-utils.h>

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/scrolledwindow.h>

#include <glibmm/i18n.h>

#include <fmt/format.h>
#include <sigslot/signal.hpp>

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using tr::app::RemovePrompt;

[[nodiscard]] std::string question_text(RemovePrompt const& prompt)
{
    auto const count = prompt.count();

    switch (prompt.question) {
    case RemovePrompt::Question::RemoveOne:
        return _("Remove torrent?");

    case RemovePrompt::Question::RemoveMany:
        return fmt::format(
            fmt::runtime(ngettext("Remove {count:L} torrent?", "Remove {count:L} torrents?", count)),
            fmt::arg("count", count));

    case RemovePrompt::Question::DeleteOne:
        return _("Delete this torrent's downloaded files?");

    case RemovePrompt::Question::DeleteMany:
        return fmt::format(
            fmt::runtime(ngettext(
                "Delete this {count:L} torrent's downloaded files?",
                "Delete these {count:L} torrents' downloaded files?",
                count)),
            fmt::arg("count", count));
    }

    return {};
}

[[nodiscard]] char const* note_text(RemovePrompt::Note const note) noexcept
{
    switch (note) {
    case RemovePrompt::Note::AddAgainOne:
        return _("Once removed, you'll need the torrent file or magnet link to add it again.");
    case RemovePrompt::Note::AddAgainMany:
        return _("Once removed, you'll need the torrent files or magnet links to add them again.");
    case RemovePrompt::Note::IncompleteThis:
        return _("This torrent has not finished downloading.");
    case RemovePrompt::Note::IncompleteThese:
        return _("These torrents have not finished downloading.");
    case RemovePrompt::Note::IncompleteOneOfThese:
        return _("One of these torrents has not finished downloading.");
    case RemovePrompt::Note::IncompleteSomeOfThese:
        return _("Some of these torrents have not finished downloading.");
    case RemovePrompt::Note::ConnectedThis:
        return _("This torrent is connected to peers.");
    case RemovePrompt::Note::ConnectedThese:
        return _("These torrents are connected to peers.");
    case RemovePrompt::Note::ConnectedOneOfThese:
        return _("One of these torrents is connected to peers.");
    case RemovePrompt::Note::ConnectedSomeOfThese:
        return _("Some of these torrents are connected to peers.");
    }

    return "";
}

} // namespace

void gtr_confirm_remove(
    Gtk::Window& parent,
    tr::app::Session& core,
    std::vector<tr_torrent_id_t> const& torrent_ids,
    bool const delete_files)
{
    auto prompt = tr::app::remove_prompt(core.torrents(), torrent_ids, delete_files);
    if (!prompt) {
        return;
    }

    auto secondary_text = std::string{};
    for (auto const note : prompt->notes) {
        if (!secondary_text.empty()) {
            secondary_text += '\n';
        }

        secondary_text += note_text(note);
    }

    auto d = std::make_shared<Gtk::MessageDialog>(
        parent,
        question_text(*prompt),
        false /*use_markup*/,
        TR_GTK_MESSAGE_TYPE(WARNING),
        TR_GTK_BUTTONS_TYPE(NONE),
        true /*modal*/);

    d->set_secondary_text(secondary_text);

    d->add_button(_("_Cancel"), TR_GTK_RESPONSE_TYPE(CANCEL));
    d->add_button(delete_files ? _("_Delete") : _("_Remove"), TR_GTK_RESPONSE_TYPE(ACCEPT));
    d->set_default_response(TR_GTK_RESPONSE_TYPE(CANCEL));

    // The prompt asks about this session's torrents only. The response handler owns the connection,
    // so it lasts as long as the dialog.
    auto stopped_tag = std::make_shared<sigslot::scoped_connection>(
        core.stopped.connect_scoped([dialog = d.get()] { dialog->response(TR_GTK_RESPONSE_TYPE(CANCEL)); }));

    d->signal_response().connect(
        [d, &core, hashes = std::move(prompt->hashes), delete_files, stopped_tag](int response) mutable {
            if (response == TR_GTK_RESPONSE_TYPE(ACCEPT)) {
                core.remove_torrents(std::move(hashes), delete_files);
            }

            d.reset();
        });

    d->show();
}

#if GTKMM_CHECK_VERSION(4, 0, 0)
namespace
{
class LabelEditor final : public Gtk::Dialog
{
public:
    LabelEditor(Gtk::Window& parent, tr::app::Session& core, std::vector<tr_torrent_id_t> const& ids)
        : Gtk::Dialog(_("Edit Labels"), parent, true)
        , core_(core)
        , stopped_(core.stopped.connect_scoped([this] { response(Gtk::ResponseType::CANCEL); }))
    {
        std::set<std::string> known;
        for (auto const& torrent : core.torrents().torrents()) {
            bool const selected = std::ranges::binary_search(ids, torrent.id());
            if (selected) {
                targets_.emplace_back(torrent.id(), torrent.hash());
            }
            for (auto const& label : torrent.labels()) {
                known.emplace(label.sv());
                if (selected && ids.size() == 1) {
                    original_.emplace(label.sv());
                }
            }
        }

        auto* body = get_content_area();
        body->set_margin(10);
        body->set_spacing(6);
        auto* line = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
        for (auto const& name : known) {
            combo_.append(name);
        }
        combo_.set_hexpand(true);
        auto* entry = combo_.get_entry();
        entry->set_placeholder_text(_("New label…"));
        line->append(combo_);
        auto* add = Gtk::make_managed<Gtk::Button>(_("_Add"), true);
        add->set_size_request(100, -1);
        add->set_sensitive(false);
        entry->signal_changed().connect([entry, add] { add->set_sensitive(!tr_strv_strip(entry->get_text().raw()).empty()); });
        entry->signal_activate().connect([this] { add_pending(); });
        add->signal_clicked().connect([this] { add_pending(); });
        line->append(*add);
        body->append(*line);

        scroll_.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
        scroll_.set_propagate_natural_height(true);
        scroll_.set_max_content_height(230);
        scroll_.set_child(rows_);
        scroll_.set_visible(false);
        body->append(scroll_);
        for (auto const& label : original_) {
            add_row(label);
        }
        add_button(_("_Cancel"), Gtk::ResponseType::CANCEL);
        add_button(_("_OK"), Gtk::ResponseType::APPLY)->add_css_class("suggested-action");
        set_default_size(490, -1);
        entry->grab_focus();
    }

    void apply()
    {
        add_pending();
        // torrent-set replaces all labels. Merge only deliberate edits with each
        // torrent's current labels, batching identical results into a single RPC.
        using Labels = std::vector<std::string>;
        auto batches = std::map<Labels, std::vector<tr_torrent_id_t>>{};
        for (auto const& [id, hash] : targets_) {
            auto const* torrent = core_.torrents().find(id);
            if (!torrent || torrent->hash() != hash) {
                continue;
            }
            auto labels = Labels{};
            for (auto const& label : torrent->labels()) {
                labels.emplace_back(label.sv());
            }
            auto const before = labels;
            // Multi-selection starts empty, so removing a staged label can
            // only undo its addition, never remove a torrent's existing labels.
            for (auto const& name : original_) {
                if (!shown_.contains(name)) {
                    std::erase(labels, name);
                }
            }
            for (auto const& name : shown_) {
                if (!original_.contains(name) && std::ranges::find(labels, name) == labels.end()) {
                    labels.push_back(name);
                }
            }
            if (labels != before) {
                batches[labels].push_back(id);
            }
        }
        for (auto& [labels, ids] : batches) {
            std::ignore = core_.set_torrents(std::move(ids), TR_KEY_labels, labels);
        }
    }

private:
    void add_row(std::string const& name)
    {
        if (name.empty() || !shown_.insert(name).second) {
            return;
        }
        auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
        auto* label = Gtk::make_managed<Gtk::Label>(name);
        label->set_ellipsize(Pango::EllipsizeMode::END);
        label->set_tooltip_text(name);
        label->set_hexpand(true);
        label->set_xalign(0);
        row->append(*label);
        auto* remove = Gtk::make_managed<Gtk::Button>();
        remove->set_icon_name("window-close-symbolic");
        remove->set_has_frame(false);
        remove->set_tooltip_text(_("Remove label"));
        remove->signal_clicked().connect([this, row, name] {
            shown_.erase(name);
            scroll_.set_visible(!shown_.empty());
            rows_.remove(*row);
        });
        row->append(*remove);
        rows_.prepend(*row);
        scroll_.set_visible(true);
    }

    void add_pending()
    {
        auto input = std::istringstream{ combo_.get_entry()->get_text().raw() };
        for (std::string token; std::getline(input, token, ',');) {
            add_row(std::string{ tr_strv_strip(token) });
        }
        combo_.unset_active();
        combo_.get_entry()->set_text({});
        combo_.get_entry()->grab_focus();
    }

    tr::app::Session& core_;
    sigslot::scoped_connection stopped_;
    std::vector<std::pair<tr_torrent_id_t, tr_sha1_digest_t>> targets_;
    Gtk::ComboBoxText combo_{ true };
    Gtk::ScrolledWindow scroll_;
    Gtk::Box rows_{ Gtk::Orientation::VERTICAL, 4 };
    std::set<std::string> original_;
    std::set<std::string> shown_;
};
} // namespace

void gtr_edit_labels(Gtk::Window& parent, tr::app::Session& core, std::vector<tr_torrent_id_t> ids)
{
    if (ids.empty()) {
        return;
    }
    std::ranges::sort(ids);
    auto dialog = std::make_shared<LabelEditor>(parent, core, ids);
    dialog->signal_response().connect([dialog](int response) mutable {
        if (response == Gtk::ResponseType::APPLY) {
            dialog->apply();
        }
        dialog.reset();
    });
    dialog->present();
}
#endif
