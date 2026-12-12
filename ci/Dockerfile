# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
#
# The development container tools/docker-run.sh runs commands in: RadioFoundry's toolchain image (Ubuntu 24.04 with
# csky-elf-gcc, so tools/build-image.sh and tests/csky build without docker inside docker) plus what tools/ci.sh and
# tools/extended.sh need: the packages ci/build-tools.sh --apt lists, patch and procps. tools/docker-run.sh builds it
# on first use and again when this file, ci/build-tools.sh or the toolchain images change. ARM is RadioFoundry's Arm
# toolchain image (tools/build-image.sh --print-arm-image): its trimmed arm-none-eabi tree goes to /root/opt, where
# RadioFoundry's Makefile looks, for the RT3S (BOARD=mduv380)
ARG BASE
ARG ARM
FROM ${ARM} AS arm
FROM ${BASE}
COPY --from=arm /opt/ /root/opt/
COPY build-tools.sh /tmp/build-tools.sh
RUN apt-get update -qq \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends $(sh /tmp/build-tools.sh --apt) patch procps \
 && rm -rf /var/lib/apt/lists/* /tmp/build-tools.sh \
 && git config --system safe.directory '*'
WORKDIR /w
