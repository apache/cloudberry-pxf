# PXF Foreign Data Wrapper for Cloudberry

This Cloudberry extension implements a Foreign Data Wrapper (FDW) for PXF.

PXF is a query federation engine that accesses data residing in external systems
such as Hadoop, Hive, HBase, relational databases, S3, Google Cloud Storage,
among other external systems.

### Development

## Compile

To compile the PXF foreign data wrapper, we need a Cloudberry installation and libcurl.

    export PATH=/usr/local/cloudberry-db/bin/:$PATH

    make

## Install

    make install

## Regression

    make installcheck

The extended commit isolation test requires a Cloudberry build with
`LIBPQ_HAS_EXT_METADATA_COMMIT_V1` and a running cluster from that build.
The test starts its own HTTP PXF mock on port 5889.

    make installcheck-metadata ISOLATION2_ROOT=/path/to/cloudberry/src/test/isolation2
