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

/* A streaming POST can be retried when the connect was refused before sending any request bytes. */
static inline bool
wait_for_connect_retry(CURL *handle, CURLcode result, int retries)
{
	const int	max_retries = 6;
	long		os_errno;
	long		request_size;
	long		delay_ms;

	if (result != CURLE_COULDNT_CONNECT || retries >= max_retries ||
		curl_easy_getinfo(handle, CURLINFO_OS_ERRNO, &os_errno) != CURLE_OK ||
		os_errno != ECONNREFUSED ||
		curl_easy_getinfo(handle, CURLINFO_REQUEST_SIZE, &request_size) != CURLE_OK ||
		request_size != 0)
		return false;

	delay_ms = 100L << retries;
	delay_ms += random() % (delay_ms + 1);
	elog(DEBUG1, "PXF connection refused, retry %d of %d in %ld ms",
		 retries + 1, max_retries, delay_ms);
	CHECK_FOR_INTERRUPTS();
	pg_usleep(delay_ms * 1000L);
	CHECK_FOR_INTERRUPTS();
	return true;
}

#endif
