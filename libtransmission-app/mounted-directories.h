// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tr::app
{
class MountedDirectories
{
public:
    struct Mount {
        std::string local;
        std::string remote;
        bool operator==(Mount const&) const = default;
    };

    bool operator==(MountedDirectories const&) const = default;
    [[nodiscard]] auto const& entries() const noexcept
    {
        return mounts_;
    }
    [[nodiscard]] bool empty() const noexcept
    {
        return mounts_.empty();
    }

    bool add(std::string_view local, std::string_view remote)
    {
        if (!valid(local) || !valid(remote)) {
            return false;
        }
        local = trim(local);
        remote = trim(remote);
        if (std::ranges::any_of(mounts_, [=](auto const& m) { return m.local == local || m.remote == remote; })) {
            return false;
        }
        mounts_.push_back({ std::string{ local }, std::string{ remote } });
        return true;
    }

    [[nodiscard]] Mount const* for_remote(std::string_view path) const noexcept
    {
        return find(path, &Mount::remote);
    }

    [[nodiscard]] std::optional<std::string> to_local(std::string_view path) const
    {
        return translate(path, &Mount::remote, &Mount::local);
    }

    [[nodiscard]] std::optional<std::string> to_remote(std::string_view path) const
    {
        return translate(path, &Mount::local, &Mount::remote);
    }

private:
    using Root = std::string Mount::*;
    static std::string_view trim(std::string_view path) noexcept
    {
        while (path.size() > 1 && path.ends_with('/')) {
            path.remove_suffix(1);
        }
        return path;
    }

    static bool valid(std::string_view path) noexcept
    {
        return path.starts_with('/') && !path.contains('\0') && !path.contains('\\') && !path.contains("//") &&
            !path.contains("/../") && !path.ends_with("/..") && !path.contains("/./") && !path.ends_with("/.");
    }

    [[nodiscard]] Mount const* find(std::string_view path, Root from) const noexcept
    {
        if (!valid(path)) {
            return nullptr;
        }
        Mount const* best = nullptr;
        for (auto const& mount : mounts_) {
            auto const& root = mount.*from;
            if (path.starts_with(root) && (root == "/" || path.size() == root.size() || path[root.size()] == '/') &&
                (best == nullptr || root.size() > (best->*from).size())) {
                best = &mount;
            }
        }
        return best;
    }

    [[nodiscard]] std::optional<std::string> translate(std::string_view path, Root from, Root to) const
    {
        auto const* mount = find(path, from);
        if (mount == nullptr) {
            return {};
        }
        auto suffix = trim(path).substr((mount->*from).size());
        if (suffix.starts_with('/')) {
            suffix.remove_prefix(1);
        }
        auto mapped = mount->*to;
        if (!suffix.empty() && mapped != "/") {
            mapped += '/';
        }
        mapped += suffix;
        // A nested mount may shadow this result in the opposite direction.
        if (find(mapped, to) != mount) {
            return {};
        }
        return mapped;
    }

    std::vector<Mount> mounts_;
};
} // namespace tr::app
