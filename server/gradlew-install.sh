#!/usr/bin/env bash
#
# Copyright (C) 2024 Dremio
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

# Download the gradle-wrapper.jar if necessary and verify its integrity.
# This script is invoked by server/Makefile

set -eo pipefail

if [[ -z "${APP_HOME:-}" ]]; then
  # set APP_HOME as parent directory of the current script
  APP_HOME="$(cd -- "$(dirname -- "$0")" && pwd)"
fi

download() {
  curl --fail --location --silent --show-error \
    --retry 3 --connect-timeout 15 --max-time 60 \
    --write-out "$1: HTTP %{http_code}, %{size_download} bytes\n" \
    --output "$2" "$1"
}

# Extract the Gradle version from gradle-wrapper.properties.
GRADLE_DIST_VERSION="$(grep distributionUrl= "$APP_HOME/gradle/wrapper/gradle-wrapper.properties" | sed 's/^.*gradle-\([0-9.]*\)-[a-z]*.zip$/\1/')"
GRADLE_WRAPPER_SHA256="$APP_HOME/gradle/wrapper/gradle-${GRADLE_DIST_VERSION}-wrapper.jar.sha256"
GRADLE_WRAPPER_JAR="$APP_HOME/gradle/wrapper/gradle-wrapper.jar"

if command -v sha256sum >/dev/null; then
  SHASUM=(sha256sum)
elif command -v shasum >/dev/null; then
  SHASUM=(shasum -a 256)
else
  echo "Neither sha256sum nor shasum are available, install either." >&2
  exit 1
fi

checksum() {
  "${SHASUM[@]}" "$1" | cut -d' ' -f1
}

# Keep the checked-in checksum even when the cached JAR is corrupt.
if [[ -f "$GRADLE_WRAPPER_JAR" ]]; then
  JAR_CHECKSUM="$(checksum "$GRADLE_WRAPPER_JAR")"
  if [[ -f "$GRADLE_WRAPPER_SHA256" && "$JAR_CHECKSUM" == "$(cat "$GRADLE_WRAPPER_SHA256")" ]]; then
    exit 0
  fi
  rm -f "$GRADLE_WRAPPER_JAR"
fi

# Stage downloads beside the wrapper so only verified files reach the cache.
tmpdir="$(mktemp -d "$APP_HOME/gradle/wrapper/.gradlew.XXXXXX")"
trap 'rm -rf "$tmpdir"' EXIT

checksum_file="$GRADLE_WRAPPER_SHA256"
if [[ ! -f "$checksum_file" ]]; then
  checksum_file="$tmpdir/gradle-wrapper.jar.sha256"
  download "https://services.gradle.org/distributions/gradle-${GRADLE_DIST_VERSION}-wrapper.jar.sha256" "$checksum_file"
fi
EXPECTED="$(cat "$checksum_file")"

# Gradle tags include the patch version even when distributionUrl omits it.
GRADLE_VERSION="$(echo "$GRADLE_DIST_VERSION" | sed 's/^\([0-9]*[.][0-9]*\)$/\1.0/')"
jar_url="https://raw.githubusercontent.com/gradle/gradle/v${GRADLE_VERSION}/gradle/wrapper/gradle-wrapper.jar"

# curl cannot detect an HTTP 200 response with the wrong content. Retry it once.
for attempt in 1 2; do
  download "$jar_url" "$tmpdir/gradle-wrapper.jar"
  JAR_CHECKSUM="$(checksum "$tmpdir/gradle-wrapper.jar")"
  if [[ "$JAR_CHECKSUM" == "$EXPECTED" ]]; then
    if [[ "$checksum_file" != "$GRADLE_WRAPPER_SHA256" ]]; then
      mv "$checksum_file" "$GRADLE_WRAPPER_SHA256"
    fi
    mv "$tmpdir/gradle-wrapper.jar" "$GRADLE_WRAPPER_JAR"
    exit 0
  fi
  echo "SHA-256 mismatch for gradle-wrapper.jar (attempt $attempt/2)" >&2
done
exit 1
