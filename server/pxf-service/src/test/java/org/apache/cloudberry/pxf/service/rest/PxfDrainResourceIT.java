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

package org.apache.cloudberry.pxf.service.rest;

import org.apache.cloudberry.pxf.api.model.RequestContext;
import org.apache.cloudberry.pxf.service.HttpHeaderDecoder;
import org.apache.cloudberry.pxf.service.RequestParser;
import org.apache.cloudberry.pxf.service.activity.ActiveRequestRegistry;
import org.apache.cloudberry.pxf.service.controller.ReadService;
import org.apache.cloudberry.pxf.service.controller.WriteService;
import org.apache.cloudberry.pxf.service.spring.PxfDrain;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.autoconfigure.availability.ApplicationAvailabilityAutoConfiguration;
import org.springframework.boot.availability.ApplicationAvailability;
import org.springframework.boot.availability.ReadinessState;
import org.springframework.boot.test.autoconfigure.web.servlet.WebMvcTest;
import org.springframework.boot.test.mock.mockito.MockBean;
import org.springframework.context.annotation.Import;
import org.springframework.http.MediaType;
import org.springframework.test.annotation.DirtiesContext;
import org.springframework.test.web.servlet.MockMvc;
import org.springframework.test.web.servlet.MvcResult;
import org.springframework.util.MultiValueMap;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.asyncDispatch;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.get;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.post;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.content;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.header;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.request;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.status;

@WebMvcTest(controllers = {PxfDrainResource.class, PxfReadResource.class, PxfWriteResource.class,
        PxfBackendControlResource.class, PxfStatActivityResource.class}, properties = "pxf.drain.timeout=2s")
@Import({PxfDrain.class, ApplicationAvailabilityAutoConfiguration.class})
@DirtiesContext(classMode = DirtiesContext.ClassMode.AFTER_EACH_TEST_METHOD)
class PxfDrainResourceIT {
    @Autowired private MockMvc mvc;
    @Autowired private ApplicationAvailability availability;
    @MockBean private ReadService read;
    @MockBean private WriteService write;
    @MockBean private RequestParser<MultiValueMap<String, String>> parser;
    @MockBean private HttpHeaderDecoder decoder;
    @MockBean private ActiveRequestRegistry registry;

    @Test
    void waitsForAdmittedStreamAndKeepsControlEndpointsAvailable() throws Exception {
        CountDownLatch release = new CountDownLatch(1);
        when(parser.parseRequest(any(), any())).thenReturn(new RequestContext());
        doAnswer(invocation -> {
            assertTrue(release.await(10, TimeUnit.SECONDS));
            return null;
        }).when(read).readData(any(), any());
        MvcResult stream = mvc.perform(get("/pxf/read")).andExpect(request().asyncStarted()).andReturn();
        ExecutorService caller = Executors.newSingleThreadExecutor();
        try {
            // A timed-out caller leaves admission closed while the request finishes.
            mvc.perform(post("/pxf/drain")).andExpect(status().isServiceUnavailable())
                    .andExpect(header().doesNotExist("X-PXF-Error-Code"))
                    .andExpect(content().string("{\"activeRequests\":1}"));
            assertEquals(ReadinessState.REFUSING_TRAFFIC, availability.getReadinessState());
            Future<MvcResult> waiting = caller.submit(() -> mvc.perform(post("/pxf/drain")).andReturn());
            mvc.perform(get("/pxf/read")).andExpect(status().isServiceUnavailable())
                    .andExpect(header().string("X-PXF-Error-Code", "DRAINING"));
            mvc.perform(post("/pxf/write").contentType(MediaType.APPLICATION_OCTET_STREAM).content("data"))
                    .andExpect(status().isServiceUnavailable())
                    .andExpect(header().string("X-PXF-Error-Code", "DRAINING"));
            verifyNoInteractions(write);
            verify(parser).parseRequest(any(), any());
            mvc.perform(get("/pxf/stat_activity")).andExpect(status().isOk());
            for (String endpoint : new String[]{"cancel_backend", "interrupt_backend"}) {
                mvc.perform(get("/pxf/" + endpoint).header("X-GP-SESSION-ID", "11"))
                        .andExpect(status().isOk());
            }
            assertFalse(waiting.isDone());
            release.countDown();
            mvc.perform(asyncDispatch(stream)).andExpect(status().isOk());
            assertEquals(204, waiting.get(5, TimeUnit.SECONDS).getResponse().getStatus());
            mvc.perform(post("/pxf/drain")).andExpect(status().isNoContent());
        } finally {
            release.countDown();
            caller.shutdownNow();
        }
    }

    @Test
    void remoteCallerCannotStartDrain() throws Exception {
        mvc.perform(post("/pxf/drain").with(r -> { r.setRemoteAddr("192.0.2.1"); return r; }))
                .andExpect(status().isForbidden());
        mvc.perform(post("/pxf/write").contentType(MediaType.APPLICATION_OCTET_STREAM))
                .andExpect(status().isOk());
    }
}
