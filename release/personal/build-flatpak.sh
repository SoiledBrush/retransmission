#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
id=org.retransmission.retransmission
mkdir -p build/flatpak
stage=$(mktemp -d "$PWD/build/flatpak/input.XXXXXX")
trap 'rm -rf -- "$stage"' EXIT
mkdir "$stage/source"
# Include the checked-out submodules, without Git metadata or local build outputs.
git ls-files -z --recurse-submodules | tar --null -T - -cf - | tar -xf - -C "$stage/source"
git rev-parse HEAD > "$stage/source/REVISION"
cp release/personal/flatpak.yml "$stage/$id.yml"
cd build/flatpak
flatpak-builder --disable-rofiles-fuse --jobs="${JOBS:-3}" --force-clean --repo=repo app "$stage/$id.yml"
flatpak build --runtime app /app/bin/retransmission-gtk --version
flatpak build-bundle --runtime-repo=https://flathub.org/repo/flathub.flatpakrepo repo Retransmission-GTK-x86_64.flatpak "$id"
sha256sum Retransmission-GTK-x86_64.flatpak > Retransmission-GTK-x86_64.flatpak.sha256
