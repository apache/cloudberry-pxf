/*
 * Licensed to the Apache Software Foundation (ASF) under one
 * or more contributor license agreements.  See the NOTICE file
 * distributed with this work for additional information
 * regarding copyright ownership.  The ASF licenses this file
 * to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance
 * with the License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing,
 * software distributed under the License is distributed on an
 * "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
 * KIND, either express or implied.  See the License for the
 * specific language governing permissions and limitations
 * under the License.
 *
 */

#include "pxf_bridge.h"
#include "pxf_header.h"

#include "cdb/cdbtm.h"
#include "cdb/cdbvars.h"
#include "utils/guc.h"

/* helper function declarations */
static void BuildUriForRead(PxfFdwScanState *pxfsstate);
static void BuildUriForWrite(PxfFdwModifyState *pxfmstate);
#ifdef LIBPQ_HAS_EXT_METADATA_COMMIT_V1
static void BuildUriForCommit(PxfFdwModifyState *pxfmstate);
#endif
static size_t FillBuffer(CHURL_HANDLE churl_handle, char *start, int minlen, int maxlen);

/*
 * Clean up churl related data structures from the PXF FDW modify state.
 */
void
PxfBridgeCleanup(PxfFdwModifyState *pxfmstate)
{
	if (pxfmstate == NULL)
		return;

	churl_cleanup(pxfmstate->churl_handle, false);
	pxfmstate->churl_handle = NULL;

	churl_headers_cleanup(pxfmstate->churl_headers);
	pxfmstate->churl_headers = NULL;

	if (pxfmstate->uri.data)
	{
		pfree(pxfmstate->uri.data);
	}

	if (pxfmstate->options)
	{
		pfree(pxfmstate->options);
	}
}

/*
 * Sets up data before starting import
 */
void
PxfBridgeImportStart(PxfFdwScanState *pxfsstate)
{
	pxfsstate->churl_headers = churl_headers_init();

	BuildUriForRead(pxfsstate);
	BuildHttpHeaders(pxfsstate->churl_headers,
					 pxfsstate->options,
					 pxfsstate->relation,
					 pxfsstate->filter_str,
					 pxfsstate->retrieved_attrs,
					 pxfsstate->projectionInfo);

	pxfsstate->churl_handle = churl_init_download(pxfsstate->uri.data, pxfsstate->churl_headers);

	/* read some bytes to make sure the connection is established */
	churl_read_check_connectivity(pxfsstate->churl_handle);
}

/*
 * Sets up data before starting export
 */
void
PxfBridgeExportStart(PxfFdwModifyState *pxfmstate)
{
	BuildUriForWrite(pxfmstate);
	pxfmstate->churl_headers = churl_headers_init();
	BuildHttpHeaders(pxfmstate->churl_headers,
					 pxfmstate->options,
					 pxfmstate->relation,
					 NULL,
					 NULL,
					 NULL);
	pxfmstate->churl_handle = churl_init_upload(pxfmstate->uri.data, pxfmstate->churl_headers);
}

/*
 * Reads data from the PXF server into the given buffer of a given size
 */
int
PxfBridgeRead(void *outbuf, int minlen, int maxlen, void *extra)
{
	size_t		n = 0;
	PxfFdwScanState *pxfsstate = (PxfFdwScanState *) extra;

	n = FillBuffer(pxfsstate->churl_handle, outbuf, minlen, maxlen);

	if (n == 0)
	{
		/* check if the connection terminated with an error */
		churl_read_check_connectivity(pxfsstate->churl_handle);
	}

	elog(DEBUG5, "pxf PxfBridgeRead: segment %d read %zu bytes from %s",
		 PXF_SEGMENT_ID, n, pxfsstate->options->resource);

	return (int) n;
}

/*
 * Writes data from the given buffer of a given size to the PXF server
 */
int
PxfBridgeWrite(PxfFdwModifyState *pxfmstate, char *databuf, int datalen)
{
	size_t		n = 0;

	if (datalen > 0)
	{
		n = churl_write(pxfmstate->churl_handle, databuf, datalen);
		elog(DEBUG5, "pxf PxfBridgeWrite: segment %d wrote %zu bytes to %s", PXF_SEGMENT_ID, n, pxfmstate->options->resource);
	}

	return (int) n;
}

/* Receive metadata */
#ifdef LIBPQ_HAS_EXT_METADATA_COMMIT_V1
int
PxfBridgeReceiveMetadata(PxfFdwModifyState *pxfmstate, StringInfo out_buf)
{
	char chunk[1024];

	Assert(out_buf != NULL);

	while (true)
	{
		size_t		n = FillBuffer(pxfmstate->churl_handle, chunk, 4, sizeof(chunk));
		if (n == 0)
		{
			/* check if the connection terminated with an error */
			churl_read_check_connectivity(pxfmstate->churl_handle);
			break;
		}
		else
		{
			appendBinaryStringInfo(out_buf, chunk, n);
		}
	}
	elog(DEBUG2, "pxf PxfBridgeRead: segment %d read %d metadata bytes from %s",
		 PXF_SEGMENT_ID, out_buf->len, pxfmstate->options->resource);

	return out_buf->len;
}
#endif

/*
 * Format the URI for reading by adding PXF service endpoint details
 */
static void
BuildUriForRead(PxfFdwScanState *pxfsstate)
{
	PxfOptions *options = pxfsstate->options;

	resetStringInfo(&pxfsstate->uri);
	appendStringInfo(&pxfsstate->uri, "http://%s:%d/%s/read", options->pxf_host, options->pxf_port, PXF_SERVICE_PREFIX);
	elog(DEBUG2, "pxf_fdw: uri %s for read", pxfsstate->uri.data);
}

/*
 * Format the URI for writing by adding PXF service endpoint details
 */
static void
BuildUriForWrite(PxfFdwModifyState *pxfmstate)
{
	PxfOptions *options = pxfmstate->options;
	bool use_extprotocol = IsExtProtocol(options);

	resetStringInfo(&pxfmstate->uri);
	appendStringInfo(&pxfmstate->uri, "http://%s:%d/%s/%s%swrite",
		options->pxf_host, options->pxf_port,
		PXF_SERVICE_PREFIX,
		use_extprotocol ? options->ext_protocol_version : "",
		use_extprotocol ? "/" : ""
		);

	if (use_extprotocol && (LOG >= log_min_messages || LOG >= client_min_messages))
		appendStringInfo(&pxfmstate->uri, "?trace=true");

	elog(DEBUG2, "pxf_fdw: uri %s with file name for write: %s %s",
		pxfmstate->uri.data, options->resource,
		use_extprotocol ? "using extended commit v1" : ""
	);
}

#ifdef LIBPQ_HAS_EXT_METADATA_COMMIT_V1
static void
BuildUriForCommit(PxfFdwModifyState *pxfmstate)
{
	PxfOptions *options = pxfmstate->options;

	resetStringInfo(&pxfmstate->uri);
	appendStringInfo(&pxfmstate->uri, "http://%s:%d/%s/%s/commit",
		options->pxf_host, options->pxf_port, PXF_SERVICE_PREFIX, PXF_EXTPROTOCOL_VERSION_V1);

	if ((LOG >= log_min_messages) || (LOG >= client_min_messages))
	{
		appendStringInfo(&pxfmstate->uri, "?trace=true");
	}

	elog(DEBUG2, "pxf_fdw: uri %s for commit", pxfmstate->uri.data);
}
#endif

/*
 * Read data from churl until the buffer is full or there is no more data to be read
 */
static size_t
FillBuffer(CHURL_HANDLE churl_handle, char *start, int minlen, int maxlen)
{
	size_t		n = 0;
	char	   *ptr = start;
	char	   *minend = ptr + minlen;
	char	   *maxend = ptr + maxlen;

	while (ptr < minend)
	{
		n = churl_read(churl_handle, ptr, maxend - ptr);
		if (n == 0)
			break;

		ptr += n;
	}

	return ptr - start;
}

/*
 * Upload metadata to the master PXF server
 */
#ifdef LIBPQ_HAS_EXT_METADATA_COMMIT_V1
void
PxfBridgeCommitStart(PxfFdwModifyState *pxfmstate)
{
	Assert(Gp_role == GP_ROLE_DISPATCH);
	Assert(pxfmstate != NULL);
	Assert(pxfmstate->churl_headers == NULL);

	BuildUriForCommit(pxfmstate);
	pxfmstate->churl_headers = churl_headers_init();

	BuildHttpHeaders(pxfmstate->churl_headers,
					 pxfmstate->options,
					 NULL, /* Metadata is sent without a relation descriptor. */
					 NULL,
					 NULL,
					 NULL);

	pxfmstate->churl_handle = churl_init_upload(pxfmstate->uri.data,
											  pxfmstate->churl_headers);

	elog(DEBUG5, "pxf_fdw: PxfBridgeCommitStart done on segment: %d", PXF_SEGMENT_ID);
}
#endif
