#!/usr/bin/env bash
set -euo pipefail
id=org.retransmission.retransmission
key=6C86AD854FD6E7C6DD9903313C25562DFB18A1D0
url=https://soiledbrush.github.io/retransmission/repo/
bundle=Retransmission-GTK-x86_64.flatpak
runtime=https://flathub.org/repo/flathub.flatpakrepo

sha256sum -c "$bundle.sha256"
export GNUPGHOME
GNUPGHOME=$(mktemp -d)
trap 'gpgconf --kill gpg-agent; rm -rf -- "$GNUPGHOME"' EXIT
printf '%s' "${FLATPAK_SIGNING_KEY:?Missing signing key}" | gpg --batch --import
unset FLATPAK_SIGNING_KEY
gpg --batch --list-secret-keys "$key" >/dev/null
mkdir site
gpg --batch --export "$key" > site/retransmission.gpg
public=$(base64 -w0 site/retransmission.gpg)

ostree init --mode=archive-z2 --repo=site/repo
flatpak build-import-bundle --gpg-sign="$key" site/repo "$bundle"
flatpak build-update-repo --title=ReTransmission --default-branch=master \
    --gpg-sign="$key" --generate-static-deltas site/repo
cat >site/retransmission.flatpakrepo <<REPO
[Flatpak Repo]
Title=ReTransmission
Url=$url
GPGKey=$public
REPO
cat >site/retransmission.flatpakref <<REF
[Flatpak Ref]
Title=ReTransmission
Name=$id
Branch=master
Url=$url
SuggestRemoteName=retransmission
IsRuntime=false
RuntimeRepo=$runtime
GPGKey=$public
REF
cat >site/index.html <<HTML
<!doctype html><meta charset="utf-8"><title>ReTransmission GTK</title>
<h1>ReTransmission GTK</h1>
<p><a href="retransmission.flatpakref">Install for Linux with Flatpak</a> (x86-64)</p>
<p><a href="retransmission.flatpakrepo">Signed repository</a> · <a href="https://github.com/SoiledBrush/retransmission/releases/latest">Release notes and standalone bundle</a></p>
<p>Signing key <code>$key</code></p>
HTML

# Older bundle origins can retain gpg-verify=false when a URL is added.
# Keep offline installs separate and use the flatpakref for online updates.
flatpak build-bundle --gpg-keys=site/retransmission.gpg \
    --runtime-repo="$runtime" site/repo "$bundle" "$id" master
sha256sum "$bundle" > "$bundle.sha256"
# Check both summary and commit signatures from a fresh installation.
export FLATPAK_USER_DIR="$GNUPGHOME/test"
flatpak remote-add --user --gpg-import=site/retransmission.gpg verify "file://$PWD/site/repo"
flatpak install --user --noninteractive --no-deps --no-related verify "$id"
