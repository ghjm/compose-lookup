PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
APP_ID = org.compose_lookup.ComposeLookup
PKG_CONFIG ?= pkg-config
PACKAGES = 'gtk4 >= 4.18' 'xkbcommon >= 1.6' icu-uc

CFLAGS ?= -O2 -g
CFLAGS += -Wall -Wextra
CPPFLAGS += $(shell $(PKG_CONFIG) --cflags $(PACKAGES))
LDLIBS += $(shell $(PKG_CONFIG) --libs $(PACKAGES))

.DELETE_ON_ERROR:
.PHONY: all install clean srpm rpm

all: compose-lookup

compose-lookup: compose-lookup.c search-terms.h compose-lookup-resources.c Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< compose-lookup-resources.c $(LDLIBS)

compose-lookup-resources.c: data/icons.gresource.xml data/compose-lookup-256.png
	glib-compile-resources --sourcedir=data --generate-source --target=$@ $<

install: compose-lookup
	install -Dm755 compose-lookup "$(DESTDIR)$(BINDIR)/compose-lookup"
	install -Dm644 data/$(APP_ID).desktop "$(DESTDIR)$(DATADIR)/applications/$(APP_ID).desktop"
	install -Dm644 data/compose-lookup-48.png "$(DESTDIR)$(DATADIR)/icons/hicolor/48x48/apps/$(APP_ID).png"
	install -Dm644 data/compose-lookup-256.png "$(DESTDIR)$(DATADIR)/icons/hicolor/256x256/apps/$(APP_ID).png"

ifneq ($(filter srpm rpm,$(MAKECMDGOALS)),)
include .copr/sources.mk
RPM_TOPDIR := $(abspath build/rpm)
RPM_SPEC = compose-lookup.spec
SRPM_NAME := $(shell rpmspec --srpm -q --qf '%{name}-%{version}-%{release}.src.rpm' $(RPM_SPEC))
ifeq ($(SRPM_NAME),)
$(error Could not determine the source RPM filename from $(RPM_SPEC))
endif
SRPM := $(RPM_TOPDIR)/SRPMS/$(SRPM_NAME)

srpm: $(SRPM)

$(SRPM): $(RPM_SPEC) $(RPM_SOURCES) .copr/Makefile .copr/sources.mk
	$(MAKE) -f .copr/Makefile srpm spec=$(RPM_SPEC) outdir="$(@D)"

ifneq ($(filter rpm,$(MAKECMDGOALS)),)
RPM_PATH := $(shell rpmspec --rpms -q --qf '%{arch}/%{name}-%{version}-%{release}.%{arch}.rpm' $(RPM_SPEC))
ifeq ($(RPM_PATH),)
$(error Could not determine the binary RPM filename from $(RPM_SPEC))
endif

rpm: $(RPM_TOPDIR)/RPMS/$(RPM_PATH)

$(RPM_TOPDIR)/RPMS/$(RPM_PATH): $(SRPM)
	rpmbuild --rebuild --define "_topdir $(RPM_TOPDIR)" --define "_tmppath $(RPM_TOPDIR)" "$<"
endif
endif

clean:
	$(RM) compose-lookup compose-lookup-resources.c
	$(RM) -r -- build/rpm
