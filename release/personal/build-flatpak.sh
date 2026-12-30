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
# AppStream must describe this fork's bundle, not the upstream release history.
version=${GITHUB_REF_NAME:-}
if [[ ${GITHUB_REF_TYPE:-} != tag ]]; then
    version=$(git describe --tags --exact-match --match 'v[0-9]*' 2>/dev/null || git show -s --format='%cs-g%h')
fi
version=${version#v}
[[ $version =~ ^[0-9][0-9a-zA-Z._+-]*$ ]] || { echo "Invalid Flatpak version: $version" >&2; exit 1; }
release_date=$(git show -s --format=%cs)
sed -i "/<releases>/,/<\/releases>/c\  <releases><release version='$version' date='$release_date'/></releases>" \
    "$stage/source/gtk/retransmission-gtk.metainfo.xml.in"
cp release/personal/flatpak.yml "$stage/$id.yml"
cd build/flatpak
flatpak-builder --disable-rofiles-fuse --jobs="${JOBS:-3}" --force-clean --repo=repo app "$stage/$id.yml"
# Fail before publishing if Flatpak Builder kept the old upstream version.
grep -Fq "version=\"$version\"" "app/files/share/metainfo/$id.metainfo.xml"
flatpak build --runtime app /app/bin/retransmission-gtk --version
flatpak build-bundle --runtime-repo=https://flathub.org/repo/flathub.flatpakrepo repo Retransmission-GTK-x86_64.flatpak "$id"
sha256sum Retransmission-GTK-x86_64.flatpak > Retransmission-GTK-x86_64.flatpak.sha256
