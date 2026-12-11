Name:           compose-lookup
Version:        0.1.0
Release:        1%{?dist}
Summary:        Search and copy characters from your Compose table
License:        MIT AND Unicode-3.0
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  gcc
BuildRequires:  glib2-devel
BuildRequires:  make
BuildRequires:  pkgconfig(gtk4) >= 4.18
BuildRequires:  pkgconfig(icu-uc)
BuildRequires:  pkgconfig(xkbcommon) >= 1.6
Requires:       libX11-common
Requires:       wl-clipboard

%description
Compose Lookup displays the characters, key sequences, and Unicode names
from your Compose table in a searchable window and copies selected
characters to the Wayland clipboard.

%prep
%autosetup -c

%build
%set_build_flags
%make_build

%install
%make_install BINDIR=%{_bindir} DATADIR=%{_datadir}

%files
%license LICENSE LICENSE-Unicode
%doc README.md
%{_bindir}/compose-lookup
%{_datadir}/applications/org.compose_lookup.ComposeLookup.desktop
%{_datadir}/icons/hicolor/*/apps/org.compose_lookup.ComposeLookup.png

%changelog
* Thu Dec 10 2026 Graham Mainwaring - 0.1.0-1
- Initial package
