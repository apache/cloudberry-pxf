ISOLATIONCHECKS = pxf_fdw_metadata
PG_CONFIG ?= pg_config

.PHONY: isolationcheck
isolationcheck:
	@test -n "$(ISOLATION2_ROOT)" && test -x "$(ISOLATION2_ROOT)/pg_isolation2_regress" || { \
		echo "Set ISOLATION2_ROOT to the Cloudberry build's src/test/isolation2 directory" >&2; exit 1; }
	@includedir=$$($(PG_CONFIG) --includedir) && \
		$(CC) -I"$$includedir" -dM -E -x c -include libpq-fe.h /dev/null | \
		grep -q '^#define LIBPQ_HAS_EXT_METADATA_COMMIT_V1\([[:space:]]\|$$\)' || { \
		echo "The Cloudberry build must provide the metadata queue API" >&2; exit 1; }
	"$(ISOLATION2_ROOT)/pg_isolation2_regress" $(EXTRA_REGRESS_OPTS) \
		--inputdir="$(CURDIR)" \
		--outputdir="$(CURDIR)" \
		$(ISOLATIONCHECKS)
