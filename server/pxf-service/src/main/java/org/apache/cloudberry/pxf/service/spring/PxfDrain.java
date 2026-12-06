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

package org.apache.cloudberry.pxf.service.spring;

import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.boot.availability.AvailabilityChangeEvent;
import org.springframework.boot.availability.ReadinessState;
import org.springframework.context.ApplicationEventPublisher;
import org.springframework.stereotype.Component;
import org.springframework.web.context.request.NativeWebRequest;
import org.springframework.web.context.request.async.CallableProcessingInterceptor;
import org.springframework.web.context.request.async.WebAsyncUtils;
import org.springframework.web.servlet.HandlerInterceptor;
import org.springframework.web.servlet.config.annotation.InterceptorRegistry;
import org.springframework.web.servlet.config.annotation.WebMvcConfigurer;

import java.time.Duration;
import java.util.concurrent.Callable;
import java.util.concurrent.CancellationException;
import java.util.concurrent.TimeUnit;

/** Controls admission to the data endpoints and waits for admitted requests to finish. */
@Component
public class PxfDrain implements HandlerInterceptor, WebMvcConfigurer {
    private static final String ADMISSION = PxfDrain.class.getName();
    private final ApplicationEventPublisher events;
    private boolean draining;
    private int active;

    public PxfDrain(ApplicationEventPublisher events) {
        this.events = events;
    }

    @Override
    public void addInterceptors(InterceptorRegistry registry) {
        registry.addInterceptor(this).addPathPatterns("/pxf/read", "/pxf/write");
    }

    @Override
    public synchronized boolean preHandle(HttpServletRequest request, HttpServletResponse response, Object handler) {
        if (request.getAttribute(ADMISSION) != null) {
            return true; // Final MVC dispatch of an already admitted async read.
        }
        if (draining) {
            response.setStatus(HttpServletResponse.SC_SERVICE_UNAVAILABLE);
            response.setHeader("X-PXF-Error-Code", "DRAINING");
            response.setContentLength(0);
            return false;
        }
        Admission admission = new Admission();
        WebAsyncUtils.getAsyncManager(request).registerCallableInterceptor(ADMISSION, admission);
        request.setAttribute(ADMISSION, admission);
        active++;
        return true;
    }

    @Override
    public void afterCompletion(HttpServletRequest request, HttpServletResponse response, Object handler, Exception ex) {
        ((Admission) request.getAttribute(ADMISSION)).finishRequest();
    }

    public synchronized int drain(Duration timeout) throws InterruptedException {
        if (!draining) {
            draining = true;
            AvailabilityChangeEvent.publish(events, this, ReadinessState.REFUSING_TRAFFIC);
        }
        long deadline = System.nanoTime() + timeout.toNanos();
        long remaining;
        while (active > 0 && (remaining = deadline - System.nanoTime()) > 0) {
            TimeUnit.NANOSECONDS.timedWait(this, remaining);
        }
        return active;
    }

    private synchronized void release() {
        if (--active == 0) {
            notifyAll();
        }
    }

    // An HTTP timeout or disconnect can complete the request while its read worker
    // is still inside an accessor. Keep counting it until both lifetimes have ended.
    private final class Admission implements CallableProcessingInterceptor {
        private boolean requestFinished;
        private boolean workerRunning;

        @Override
        public synchronized <T> void preProcess(NativeWebRequest request, Callable<T> task) {
            if (requestFinished) {
                throw new CancellationException("PXF request already completed");
            }
            workerRunning = true;
        }

        @Override
        public synchronized <T> void postProcess(NativeWebRequest request, Callable<T> task, Object result) {
            if (workerRunning && requestFinished) {
                release();
            }
            workerRunning = false;
        }

        @Override
        public <T> void afterCompletion(NativeWebRequest request, Callable<T> task) {
            finishRequest();
        }

        synchronized void finishRequest() {
            if (!requestFinished) {
                requestFinished = true;
                if (!workerRunning) {
                    release();
                }
            }
        }
    }
}
