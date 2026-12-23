# openSUSE Open Build Service packaging

These files are the OBS package `home:theusualsuspects/TheUsualSuspects`:
`_service`, `_constraints`, `TheUsualSuspects.spec` and `.changes` for the RPM
distributions, `TheUsualSuspects.dsc` plus `debian.*` for Debian and Ubuntu, and `PKGBUILD` for
Arch. OBS picks the recipe per target from the same package.

One build per target produces one package per product, holding that product's
VST2, VST3, CLAP and LV2 plugins: `theusualsuspects-osirus`, `-ostirus`,
`-vavra`, `-goldfinger`, `-xenia`, `-nodalred2x`, `-je8086`, `-bluegiant`, `-jade`, `-soniqvx`,
`-candyverb`, `-digispace`, `-ol3s`, `-triplexd330`, `-triplexr330` and `-triplexx330`.
`theusualsuspects-88emu` is the exception, holding the `88emuPlayer` and
`88EmuCli` programs, which is why the build turns standalones on; the plugins'
standalones are built with them but not installed.

Adding a product means a subpackage in the spec, a `Package:` stanza in
`debian.control`, a `debian.<package>.install` file, an entry in the dsc's
`Binary:` list and a package function in the `PKGBUILD`. All five, every time:
Debian and Arch pick files by name and silently drop whatever no package claims,
while rpm fails the build on an unpackaged file, so a forgotten product shows up
as an openSUSE/Fedora failure and as a quietly missing plugin everywhere else.

## Targets

| Distribution | x86_64 | aarch64 |
|---|---|---|
| openSUSE Tumbleweed | `openSUSE_Tumbleweed` | `openSUSE_Factory_ARM` |
| openSUSE Leap 16.0 | `16.0` | `16.0` |
| Fedora 43, 44 | `Fedora_43`, `Fedora_44` | same repositories |
| Debian 13 | `Debian_13` | same repository |
| Debian 12 | `Debian_12` | not enabled |
| Ubuntu 22.04, 24.04, 26.04 | `xUbuntu_22.04`, `xUbuntu_24.04`, `xUbuntu_26.04` | not enabled |
| Arch Linux | `Arch` | not enabled |

The names are the repository directories under
https://download.opensuse.org/repositories/home:/theusualsuspects/, and
Tumbleweed's aarch64 port lives in a separate project, hence its own repository.

The web interface only offers x86_64 when adding a Debian, Ubuntu or Arch
repository, but that is the wizard, not the truth: `Debian:13/standard` and the
Ubuntu projects are download-on-demand repositories that carry aarch64 (and
armv7l, i586, ppc64le, s390x) as well. Adding `<arch>aarch64</arch>` to a
repository in `osc meta prj home:theusualsuspects` is all it takes, and the
builds then run on OBS aarch64 workers. The others are left off to keep the
rebuild time down, not because they cannot build.

## Which repository for which distribution

Most well-known distributions are rebuilds of one of the targets above and install our
packages from that base's repository. Match the base release exactly: from Ubuntu 24.04 and
Debian 13 on, the packages depend on `libasound2t64`, which older bases do not have.

| Distribution | Repository |
|---|---|
| Kubuntu, Xubuntu, Lubuntu, Ubuntu Studio | the `xUbuntu_` repository with the same release number |
| Linux Mint | the Ubuntu LTS it is built on: Mint 21 → `xUbuntu_22.04`, Mint 22 → `xUbuntu_24.04` |
| Pop!_OS, elementary OS, Zorin OS, KDE neon | the Ubuntu LTS it is built on, e.g. Pop!_OS 22.04 → `xUbuntu_22.04` |
| LMDE, MX Linux, AV Linux | the Debian release it is built on, e.g. LMDE 6 → `Debian_12` |
| Nobara, Ultramarine | the Fedora release with the same number |
| EndeavourOS, CachyOS, Garuda, Manjaro | `Arch` (Manjaro holds updates back for weeks, so a fresh build can occasionally need a newer library than it has) |
| openSUSE Slowroll | not built; the Tumbleweed repository usually installs |

Not covered:

- **arm64 Debian and Ubuntu**: only `Debian_13` is built for aarch64, which covers Raspberry Pi
  OS 13 and anything else on trixie. Raspberry Pi OS 12, Zynthian and arm64 Ubuntu need their
  repository's aarch64 switched on first, or the portable Linux aarch64 builds.
- **Immutable distributions and Flatpak DAWs** (Fedora Silverblue, Bazzite, SteamOS, openSUSE
  Aeon): a sandboxed DAW only loads plugins shipped as Flatpak extensions.

## Source

`_service` runs `tar_scm` on the release tag in its `revision` parameter, with
submodules, then `recompress` to xz, both server-side. Builds are therefore
reproducible and only change when the tag does: to pick up new work, tag it and
bump `revision`. Point `revision` at `main` to build the branch head instead,
which is what testing wants and releases do not. `obs_scm` with
`tar` does not work here: `tar` exists neither on the OBS source host nor in the
Debian/Ubuntu build chroots, and `dpkg-source` rejects an uncompressed orig
tarball. The build itself is offline and fetches nothing.

## Working with it

`osc` does not run on Windows (it imports `fcntl`); use it from WSL:

    osc checkout home:theusualsuspects TheUsualSuspects
    osc service remoterun home:theusualsuspects TheUsualSuspects   # re-fetch the sources, rebuild all
    osc results home:theusualsuspects TheUsualSuspects

## Bumping the version

The release tag is the source of truth, and `project(gearmulator VERSION x.y.z)`
in the top-level `CMakeLists.txt` is named after it -- but only at the tag: the
version is bumped on `main` right after a release, so a build from `main` is a
build of the released version plus fixes and the packages keep the released
number. Taking the bumped one would spend a version that has not shipped, and
the next real release of it would then look like no update at all.

Mirror the version in `_service` (`revision` and `version`), the spec
(`Version:`), the dsc (`Version:` and
`DEBTRANSFORM-TAR:`), `PKGBUILD` (`pkgver`) and a new `debian.changelog` entry,
then `osc commit` the package: a version that does not move leaves apt and
pacman seeing no update, however new the binaries are.

## Notes

- `_constraints` asks for workers with 30 GB of disk and 8 GB of RAM; a full
  x86_64 build used 20 to 24 GB and 4 to 5 GB.
- Debian's `dh` configures with `CMAKE_BUILD_TYPE=None`, which is why
  `base.cmake` defines NDEBUG for every non-Debug build.
- VST2 builds against the bundled GPL-3.0 FST headers.
- Automatic dbgsym packages are off in `debian.rules`; one synth alone produced
  378 MB of them. Fedora does build debuginfo packages, and its `find-debuginfo`
  only touches files carrying an execute bit, so `%install` chmods the VST3 and
  LV2 binaries that CMake's `install(DIRECTORY)` leaves at 0644 — without that
  they ship unstripped and five times too large.
- Build times depend on the worker: 25 to 95 minutes per target on x86_64.
- Vendored libraries are statically linked. That is fine for `home:` projects and
  `multimedia:proaudio`, and only a hurdle for openSUSE:Factory.
- `theusualsuspects-88emu` ships programs but no `.desktop` file, icon or
  AppStream metadata yet, so they start from a terminal, not from a menu.
- Fedora needs `jack-audio-connection-kit-devel`, not the pipewire one: pipewire's
  devel package keeps `libjack.so` in `%{_libdir}/pipewire-0.3/jack` and only its
  `jack.pc` points there, so the plain `-ljack` that portaudio emits does not resolve.
- No firmware is included.
