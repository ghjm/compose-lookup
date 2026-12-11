.PHONY: srpm

include .copr/sources.mk

srpm:
	@set -eu; \
	version=$$(rpmspec --srpm -q --qf '%{version}' "$(spec)"); \
	topdir=$$(mktemp -d); \
	source="$$topdir/compose-lookup-$$version.tar.gz"; \
	trap 'rm -f "$$source"; rmdir "$$topdir"' EXIT; \
	mkdir -p "$(outdir)"; \
	tar -czf "$$source" $(RPM_SOURCES); \
	rpmbuild -bs \
	    --define "_topdir $$topdir" --define "_sourcedir $$topdir" \
	    --define "_builddir $$topdir" --define "_rpmdir $$topdir" \
	    --define "_srcrpmdir $(abspath $(outdir))" "$(spec)"
