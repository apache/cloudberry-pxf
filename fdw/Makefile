EXTENSION   = pxf_fdw
DATA        = pxf_fdw--2.0.sql pxf_fdw--1.0--2.0.sql pxf_fdw--2.0--1.0.sql pxf_fdw--1.0.sql
MODULE_big  = pxf_fdw
OBJS        = pxf_fdw.o pxf_bridge.o pxf_deparse.o pxf_filter.o pxf_header.o pxf_option.o libchurl.o
REGRESS     = pxf_fdw_wrapper pxf_fdw_server pxf_fdw_user_mapping pxf_fdw_foreign_table
SHLIB_LINK += -lcurl

PXF_API_VERSION := $(shell cat ../api_version)
PG_CPPFLAGS     := -DPXF_API_VERSION=\"$(PXF_API_VERSION)\"

PG_CONFIG ?= pg_config
PGXS := $(shell $(PG_CONFIG) --pgxs)
ifndef PGXS
    $(error Make sure the Cloudberry installation binaries are in your PATH. i.e. export PATH=<path to your Cloudberry installation>/bin:$$PATH)
endif
include $(PGXS)

# Cloudberry added disabled_nodes without changing the PostgreSQL major
# version. Check the installed headers so older 3.x builds still work.
has_disabled_nodes := $(shell \
    echo 'static inline void probe(void) { create_foreignscan_path(NULL, NULL, NULL, 0, 0, 0, 0, NIL, NULL, NULL, NIL); }' | \
    $(CC) $(CPPFLAGS) $(CFLAGS) -include postgres.h -include optimizer/pathnode.h \
        -x c -fsyntax-only - 2>/dev/null && echo yes)
ifeq ($(has_disabled_nodes),yes)
override CPPFLAGS += -DPXF_HAVE_FOREIGNSCAN_DISABLED_NODES
endif

.PHONY: stage
stage: pxf_fdw.so
	mkdir -p build/stage/fdw
	install -c -m 755 pxf_fdw.so build/stage/fdw/pxf_fdw.so
	install -c -m 644 pxf_fdw.control build/stage/fdw/
	install -c -m 644 $(DATA) build/stage/fdw/
	@echo "cloudberry.version=$(GP_VERSION)" > build/stage/fdw/metadata
	@echo "cloudberry.major-version=$(GP_MAJORVERSION)" >> build/stage/fdw/metadata

.PHONY: clean-all
clean-all: clean
	rm -rf build

.PHONY: test
test: install installcheck
