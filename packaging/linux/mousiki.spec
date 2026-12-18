# Mousiki RPM -- built by packaging/linux/build-rpm.sh, which stages the
# binary + bundled yt-dlp into a directory and points the _stagedir macro
# at it. Nothing is compiled inside rpmbuild itself (the cmake/make build
# happens first, in the same script) -- this spec only packages.

Name:           mousiki
Version:        %{?version}%{?!version:0.1.0}
Release:        1%{?dist}
Summary:        Terminal music player with streaming, synced lyrics and visualizers

License:        Apache-2.0
URL:            https://github.com/Basheer-io/mousiki
# Runtime deps: ffmpeg decodes streamed audio (yt-dlp hands it raw streams).
# libcurl/zlib/pthread are pulled in automatically from the binary's ELF
# needs. yt-dlp is bundled inside the package, not required from a repo.
Requires:       ffmpeg

%description
Mousiki is a fast, keyboard-driven terminal music player: local library
browsing, online search + streaming via yt-dlp, synced lyrics, and real-time
spectrum/waveform visualizers. No mouse required, no Electron in sight.

%prep
# nothing to unpack -- everything comes from %{_stagedir}

%build
# already built by build-rpm.sh before rpmbuild runs

%install
rm -rf %{buildroot}
install -Dm755 "%{_stagedir}/usr/bin/mousiki"        "%{buildroot}/usr/bin/mousiki"
install -Dm755 "%{_stagedir}/usr/lib/mousiki/bin/yt-dlp" "%{buildroot}/usr/lib/mousiki/bin/yt-dlp"
install -Dm644 "%{_stagedir}/usr/share/applications/mousiki.desktop" "%{buildroot}/usr/share/applications/mousiki.desktop"
install -Dm644 "%{_stagedir}/usr/share/pixmaps/mousiki.png" "%{buildroot}/usr/share/pixmaps/mousiki.png"
for sz in 64 128 256 512; do
    install -Dm644 "%{_stagedir}/usr/share/icons/hicolor/${sz}x${sz}/apps/mousiki.png" \
        "%{buildroot}/usr/share/icons/hicolor/${sz}x${sz}/apps/mousiki.png"
done

%post
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || :
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q /usr/share/icons/hicolor || :

%postun
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || :

%files
/usr/bin/mousiki
/usr/lib/mousiki/bin/yt-dlp
/usr/share/applications/mousiki.desktop
/usr/share/pixmaps/mousiki.png
/usr/share/icons/hicolor/64x64/apps/mousiki.png
/usr/share/icons/hicolor/128x128/apps/mousiki.png
/usr/share/icons/hicolor/256x256/apps/mousiki.png
/usr/share/icons/hicolor/512x512/apps/mousiki.png

%changelog
* %{?changelogdate}%{?!changelogdate:Unknown date} Mousiki <basheer.io@users.noreply.github.com> - %{?version}%{?!version:0.1.0}-1
- Initial packaged release: binary, bundled yt-dlp, desktop launcher, icons
