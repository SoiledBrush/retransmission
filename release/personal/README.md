# Personal LinuxServer and GTK releases

The [LinuxServer and GTK Flatpak workflow](../../.github/workflows/personal-release.yml)
builds both packages from the same commit in SoiledBrush/retransmission.
The daemon includes the web interface. The GTK table, sidebar and properties
panel are desktop features.

## Test a build

Enable Actions on the fork, then select **Actions → LinuxServer and GTK Flatpak
→ Run workflow** on main. The workflow tests the daemon on native AMD64 and
ARM64 runners and uploads the x86-64 Flatpak and its checksum as the
`gtk-flatpak` artifact. A manual run does not push container images.

## Publish

1. On GitHub, open **Releases → Draft a new release**. Create a unique tag
   such as `v1.0.0-sb.1` on the tested commit. Use letters, digits, periods,
   underscores and hyphens. Start with a letter or digit and avoid `latest`.
2. Publish the release. A prerelease gets its own image tag without moving
   `latest`. A regular release updates both. Publishing an older regular
   release again also moves `latest`.
3. Wait for the workflow to finish. The release gets the Flatpak and SHA-256
   checksum. The container package gets a multi-architecture manifest.
   Numeric architecture tags are staging images and can remain after a failed run.

The built-in GitHub token needs package write access for the image and
contents write access for the release assets. No personal token is needed
in the workflow. If the package is private, authenticate the pulling host
to GHCR with package read access or make the package public.

## Use the container

Back up the existing `/config` directory with the old daemon stopped. Change
only the image in your LinuxServer Compose service, keeping its environment,
ports and volume mappings. For example, for the tag above use

```yaml
image: ghcr.io/soiledbrush/retransmission-linuxserver:v1.0.0-sb.1
```

Keep the same container paths for existing downloads. Never run both
daemons against the same config. To roll back, stop the new daemon and
restore the backup and previous image. The release uses LinuxServer init
with Transmission 4 settings keys, the usual port 9091 and /transmission/rpc.

## Install on CachyOS

Download the Flatpak and its checksum into the same directory. Quit the
app before upgrading. For a first install or a per-user update, run

```sh
sha256sum -c Retransmission-GTK-x86_64.flatpak.sha256
flatpak install --user --or-update ./Retransmission-GTK-x86_64.flatpak
flatpak run org.retransmission.retransmission
```

For an existing system-wide installation, use the same scope for updates.
Check the Installation line in `flatpak info org.retransmission.retransmission`.
If it says `system`, use these commands instead.

```sh
sha256sum -c Retransmission-GTK-x86_64.flatpak.sha256
flatpak install --system --or-update ./Retransmission-GTK-x86_64.flatpak
```

Repeat with each new bundle. No uninstall is needed. Using the wrong scope
can create a second installation. Older bundles report 4.0.5 in Flatpak.
New releases use the fork's tag without the leading `v`. The upstream
engine version shown in the application can differ from the package version.

The checksum detects corrupt downloads.
The local bundle does not set up an application update repository.
The app has its own profile under `~/.var/app/org.retransmission.retransmission`.
It can use Downloads by default. For a remote session with a local mount,
grant access only to the local path you mapped. For example, to open files
under /data without allowing the desktop client to modify them, run

```sh
flatpak override --user --filesystem=/data:ro org.retransmission.retransmission
```

Restart the client after changing permissions. For local downloads outside
Downloads, grant write access to the destination by omitting `:ro`.

## Build locally

Use a recursive checkout. With Flatpak, flatpak-builder, Flathub and the
GNOME 51 Platform and SDK installed, run `release/personal/build-flatpak.sh`
from the repository root. The bundle is in `build/flatpak/`.

With Docker installed, test the native container architecture with

```sh
docker build -f release/personal/Dockerfile --build-arg SOURCE_REVISION="$(git rev-parse HEAD)" -t retransmission-test .
release/personal/test-image.sh retransmission-test
```

The smoke test uses temporary container storage and localhost port 19091.
