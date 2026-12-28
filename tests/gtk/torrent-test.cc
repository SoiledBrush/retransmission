// SPDX-License-Identifier: MIT
#include "test-fixtures.h"
#include "Torrent.h"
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
