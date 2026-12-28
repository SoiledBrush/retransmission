// This file Copyright © Mnemosaic LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosaic LLC.
// License text can be found in the licenses/ folder.

#include <optional>
#include <string>
#include <string_view>

#include <fmt/format.h>

#include <libtransmission/file.h>
#include <libtransmission/string-utils.h> // tr_strv_sep()
#include <libtransmission/torrent-files.h> // tr_torrent_files::sanitize_subpath()

#include "libtransmission-app/open-path.h"
#include "libtransmission-app/session.h"
#include "libtransmission-app/torrent.h"

using namespace std::literals;

namespace tr::app
{
namespace
{

// false when `subpath` starts with a separator, holds a NUL, or has a `..` segment
[[nodiscard]] constexpr bool stays_inside(std::string_view subpath) noexcept
{
    if (subpath.starts_with('/') || subpath.starts_with('\\') || subpath.contains('\0')) {
        return false;
    }

    auto segment = std::string_view{};
    while (tr_strv_sep(&subpath, &segment, "/\\"sv)) {
        if (segment == ".."sv) {
            return false;
        }
    }

    return true;
}

[[nodiscard]] constexpr std::string_view parent_of(std::string_view const subpath) noexcept
{
    auto const slash = subpath.rfind('/');
    return slash == std::string_view::npos ? std::string_view{} : subpath.substr(0, slash);
}

[[nodiscard]] bool is_file(std::string_view const path)
{
    auto const info = tr_sys_path_get_info(path);
    return info && info->isFile();
}

[[nodiscard]] bool is_folder(std::string_view const path)
{
    auto const info = tr_sys_path_get_info(path);
    return info && info->isFolder();
}

// Match the torrent's top folder or only file to the local filesystem.
[[nodiscard]] std::string top_subpath(Torrent const& tor)
{
    return tr_torrent_files::sanitize_subpath(tor.name());
}

} // namespace

bool can_open_path(Session const& session, Torrent const& tor) noexcept
{
    return tor.has_metadata() &&
        (session.is_local_filesystem() || session.mounts().to_local(tor.current_dir().sv()).has_value());
}

std::optional<std::string> open_path(Session const& session, Torrent const& tor, std::string_view subpath, PathKind const kind)
{
    auto dir = tor.current_dir().sv();
    auto mapped = std::optional<std::string>{};
    auto root = std::string{};
    if (!session.is_local_filesystem()) {
        mapped = session.mounts().to_local(dir);
        if (!mapped) {
            return {};
        }
        root = tr_sys_path_resolve(session.mounts().for_remote(dir)->local);
        if (root.empty()) {
            return {};
        }
        dir = *mapped;
    }
    // Symlinks beneath a mount must not expose unrelated local files to a remote daemon.
    auto const allowed = [&root](std::string const& path) {
        if (root.empty()) {
            return true;
        }
        auto const resolved = tr_sys_path_resolve(path);
        return !resolved.empty() && (root == "/" || resolved == root || resolved.starts_with(root + "/"));
    };
    if (!tor.has_metadata() || std::empty(dir) || dir.contains('\0') || tr_sys_path_is_relative(dir)) {
        return {};
    }

    if (!stays_inside(subpath)) {
        subpath = {};
    }

    auto const path_of = [dir](std::string_view const sub) {
        if (std::empty(sub)) {
            return std::string{ dir };
        }

#ifdef _WIN32
        auto const has_sep = dir.ends_with('/') || dir.ends_with('\\');
#else
        auto const has_sep = dir.ends_with('/');
#endif
        return has_sep ? fmt::format("{:s}{:s}", dir, sub) : fmt::format("{:s}/{:s}", dir, sub);
    };

    if (kind == PathKind::CompleteFile && !std::empty(subpath)) {
        if (auto path = path_of(subpath); is_file(path) && allowed(path)) {
            return path;
        }
    }

    if (kind != PathKind::Folder) {
        subpath = parent_of(subpath);
    }

    for (;;) {
        if (auto path = path_of(subpath); is_folder(path) && allowed(path)) {
            return path;
        }

        if (std::empty(subpath)) {
            return {};
        }

        subpath = parent_of(subpath);
    }
}

std::optional<std::string> open_folder_path(Session const& session, Torrent const& tor)
{
    return open_path(session, tor, tor.is_folder() ? top_subpath(tor) : std::string{}, PathKind::Folder);
}

bool opens_file(Torrent const& tor) noexcept
{
    return !tor.is_folder() && tor.is_done() && tor.is_seed();
}

std::optional<std::string> open_torrent_path(Session const& session, Torrent const& tor)
{
    if (opens_file(tor)) {
        return open_path(session, tor, top_subpath(tor), PathKind::CompleteFile);
    }

    return open_folder_path(session, tor);
}

} // namespace tr::app
