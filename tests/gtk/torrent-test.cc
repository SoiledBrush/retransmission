// SPDX-License-Identifier: MIT
#include "test-fixtures.h"
#include "Torrent.h"
#include "TorrentColumns.h"
#include "libtransmission-app/torrent-filter.h"
#include "libtransmission-app/prefs.h"
#include "../libtransmission-app/torrent-get-helpers.h"
#include <glibmm/init.h>
#include <gtest/gtest.h>
TEST_F(GtkTest, seedingKeepsDownloadCompletion)
{
    Glib::init();
    tr::app::Prefs prefs;
    tr::app::Torrent t{ prefs, 1 };
    t.update(make_row(
        1,
        kv(TR_KEY_status, int64_t{ TR_STATUS_DOWNLOAD }),
        kv(TR_KEY_size_when_done, 100),
        kv(TR_KEY_left_until_done, 25),
        kv(TR_KEY_metadata_percent_complete, 1.0)));
    auto row = Torrent::create(t);
    EXPECT_FLOAT_EQ(row->get_percent_done_fraction(), 0.75F);
    row->update(t.update(make_row(
        1,
        kv(TR_KEY_status, int64_t{ TR_STATUS_SEED }),
        kv(TR_KEY_left_until_done, 0),
        kv(TR_KEY_upload_ratio, 0.0),
        kv(TR_KEY_seed_ratio_mode, int64_t{ TR_RATIOLIMIT_SINGLE }),
        kv(TR_KEY_seed_ratio_limit, 2.0))));
    EXPECT_FLOAT_EQ(t.activity_percent_done().to_fraction(), 0.F);
    EXPECT_FLOAT_EQ(row->get_percent_done_fraction(), 1.F);
    EXPECT_EQ(row->get_percent_done_text().raw(), "100%");
}

TEST_F(GtkTest, statusReportsAllTrackerFailuresAndRecovers)
{
    using namespace std::literals;
    Glib::init();
    tr::app::Prefs prefs;
    tr::app::Torrent t{ prefs, 1 };
    auto tracker = [](bool success, std::string_view result, int time = 10) {
        return make_row(
            1,
            kv(TR_KEY_last_announce_time, time),
            kv(TR_KEY_last_announce_succeeded, success),
            kv(TR_KEY_last_announce_result, result));
    };
    auto update = [&](auto... stats) {
        return t.update(make_row(1, kv(TR_KEY_tracker_stats, make_list(std::move(stats)...))));
    };
    auto errored = [&] {
        return tr::app::should_show_torrent(t, tr::app::ShowMode::ShowError);
    };
    auto failed = [&] {
        return tracker(false, "Torrent not registered\n"sv);
    };
    t.update(make_row(1, kv(TR_KEY_status, int64_t{ TR_STATUS_STOPPED }), kv(TR_KEY_error, 0)));
    auto changed = update(failed(), tracker(false, "Unauthorized"sv));
    EXPECT_TRUE((changed & t.fields<TR_KEY_error>()).any());
    EXPECT_TRUE(errored());
    EXPECT_EQ(torrent_column_status(t).raw(), "Paused (Torrent not registered)");
    t.update(make_row(1, kv(TR_KEY_error, 3), kv(TR_KEY_error_string, "Disk full"sv)));
    EXPECT_EQ(torrent_column_status(t).raw(), "Paused (Disk full)");
    t.update(make_row(1, kv(TR_KEY_error, 0), kv(TR_KEY_error_string, ""sv)));
    EXPECT_EQ(torrent_column_status(t).raw(), "Paused (Torrent not registered)");
    changed = update(failed(), tracker(true, "Success"sv));
    EXPECT_TRUE((changed & t.fields<TR_KEY_error>()).any());
    EXPECT_FALSE(errored());
    EXPECT_EQ(torrent_column_status(t).raw(), "Paused");
    update(failed(), tracker(false, "Untried"sv, 0));
    EXPECT_FALSE(errored());
    update(failed(), tracker(false, ""sv));
    EXPECT_FALSE(errored());
    update(failed());
    EXPECT_TRUE(errored());
    update();
    EXPECT_FALSE(errored());
}
