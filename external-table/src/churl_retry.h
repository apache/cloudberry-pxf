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
 */

#ifndef CHURL_RETRY_H
#define CHURL_RETRY_H

#include "postgres.h"
#include "miscadmin.h"
#include <curl/curl.h>

/* Only a marker in the final 503 header block authorizes replay.
 * Ignore informational headers and trailers, which libcurl also delivers here. */
typedef enum
{
	CHURL_OTHER_RESPONSE,
	CHURL_503_HEADERS,
	CHURL_DRAINING_HEADERS,
	CHURL_DRAINING_RESPONSE
} churl_response_state;

static inline churl_response_state
churl_response_header(churl_response_state state, const char *line, size_t len)
{
	static const char field[] = "X-PXF-Error-Code:";

	while (len && (line[len - 1] == '\r' || line[len - 1] == '\n' ||
				   line[len - 1] == ' ' || line[len - 1] == '\t'))
		len--;
	if (len >= 5 && memcmp(line, "HTTP/", 5) == 0)
	{
		const char *code = memchr(line, ' ', len);

		if (code && line + len - code >= 4 && memcmp(code, " 503", 4) == 0 &&
			(code + 4 == line + len || code[4] == ' '))
			return CHURL_503_HEADERS;
		return CHURL_OTHER_RESPONSE;
	}
	if (len == 0 && (state == CHURL_503_HEADERS || state == CHURL_DRAINING_HEADERS))
		return state == CHURL_DRAINING_HEADERS ? CHURL_DRAINING_RESPONSE : CHURL_OTHER_RESPONSE;
	if (state == CHURL_503_HEADERS && len >= sizeof(field) - 1 &&
		pg_strncasecmp(line, field, sizeof(field) - 1) == 0)
	{
		line += sizeof(field) - 1;
		len -= sizeof(field) - 1;
		while (len && (*line == ' ' || *line == '\t'))
		{
			line++;
			len--;
		}
		if (len == sizeof("DRAINING") - 1 && memcmp(line, "DRAINING", len) == 0)
			return CHURL_DRAINING_HEADERS;
	}
	return state;
}

static inline bool
churl_connect_refused(CURL *handle, CURLcode result)
{
	long		os_errno;
	long		request_size;

	return result == CURLE_COULDNT_CONNECT &&
		curl_easy_getinfo(handle, CURLINFO_OS_ERRNO, &os_errno) == CURLE_OK &&
		os_errno == ECONNREFUSED &&
		curl_easy_getinfo(handle, CURLINFO_REQUEST_SIZE, &request_size) == CURLE_OK &&
		request_size == 0;
}

static inline bool
wait_for_pxf_retry(CURL *handle, CURLcode result, bool draining, int retries)
{
	const int	max_retries = 6;
	long		delay_ms;

	if (retries >= max_retries || !(draining || churl_connect_refused(handle, result)))
		return false;

	delay_ms = 100L << retries;
	delay_ms += random() % (delay_ms + 1);
	elog(DEBUG1, "PXF %s, retry %d of %d in %ld ms",
		 draining ? "server draining" : "connection refused", retries + 1, max_retries, delay_ms);
	CHECK_FOR_INTERRUPTS();
	pg_usleep(delay_ms * 1000L);
	CHECK_FOR_INTERRUPTS();
	return true;
}

#endif
